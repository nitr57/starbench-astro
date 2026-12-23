// SPDX-License-Identifier: GPL-3.0-or-later

// The plate solver of starbench/plate_solver.h. The steps:
//
// 1. Image stars. measure_stars finds and fits them, brightest first. The brightest
//    PlateSolveOptions::pattern_stars form the triangles; up to twice reference_stars verify and
//    fit a solution.
// 2. Scales. The hint's scale, then its other readings (scale_factors), each from scale / (1 +
//    tolerance) to scale * (1 + tolerance); without a scale, a ladder from unknown_scale_low to
//    unknown_scale_high in steps of 1.4 with a tolerance of 0.2, so that neighbouring ranges
//    overlap, and a last one whose range ends at unknown_scale_high.
// 3. Trial fields. For each scale, the field's cone has the radius of the image's half diagonal
//    at the largest scale of the range. The first trial centre is the hint's; when it gives no
//    match, centres follow on rings around the hint, 0.8 cone radii from ring to ring and at
//    most as far apart along a ring, so that every point within the search radius lies within
//    about half a cone radius of a trial centre, where most of the image still overlaps the cone.
//    All scales are tried on one ring before the next ring.
// 4. Catalogue. The stars come from one query per scale and ring: the cone around the hint that
//    holds all trial fields up to that ring. Its magnitude limit is chosen so that a field holds
//    twice the reference stars even where the sky is sparse (a third of the mean density of
//    catalogue/sky_density.h); it is deepened by 1.5 magnitudes, up to twice, when the field at
//    the hint holds fewer than a quarter of them, and brought brighter for the rings once the
//    field at the hint has shown that the sky is denser there.
//    Without a magnitude limit given, a catalogue that does not reach the limit chosen (offline,
//    stored to a brighter magnitude) gives the stars it holds (query_as_deep_as_stored), with a
//    message, and the search goes on with those.
// 5. Matching a field. Its catalogue stars, brightest first, are projected onto the tangent plane
//    at the trial centre; the triangles of the brightest 2 * pattern_stars and those of the image
//    propose similarities (triangle_match.h). Each is verified on all stars of the field: a
//    catalogue star taken into the image by the similarity counts when an image star not counted
//    yet lies within the match radius (0.4 % of the half diagonal, from 3 to 8 pixels). Chance
//    alone pairs on average E = n_catalogue n_image pi r^2 / area of them (the catalogue stars
//    that fall into the image, the image stars, the radius r); the best similarity must pair at
//    least 2 + E + max(6 sqrt(E), 4), 2 more than chance reaches with a probability of 1e-6
//    (E is the mean of a Poisson count) and least_plate_stars: the test of the star matching of
//    the registration (frames/star_matching.cpp).
//    Where no similarity passes, the field is matched a second way, for images whose brightest
//    stars are not the catalogue's brightest: a strongly stretched image, in which the
//    brightest stars are too large to be found as stars, or one with knots of a nebula among
//    its stars. Up to 1500 image stars and as many catalogue stars per area form triangles with
//    their nearest neighbours only (triangle_match.h), which need the same stars near each
//    other and not at the top of both lists. Spots much more elongated than the median star
//    are left out of both ways.
// 6. Refinement. The similarity gives a first solution with the reference pixel at the image's
//    centre. The catalogue stars around its field are paired with the image stars (each once,
//    the nearest pairs first) and the solution fitted (plate_fit.h): three rounds of the linear
//    solution at the match radius, then with the distortion of the order asked for and a radius
//    of five times the RMS of the residuals (at least 2 pixels, at most the match radius), until
//    the pairs no longer change. The final pairs must pass the test against chance again, and the
//    scale must lie in the range tried.
// 7. Last fit. The brightest few hundred pairs leave the corners loose; the solution that stands
//    is fitted once more to every star of the image (the 20000 brightest round ones at most) and
//    of the catalogue that it brings together. The search's answer is only as deep as the search
//    needed, so the field is asked for again, down to where it holds about as many catalogue
//    stars as the image has stars: the count the search's answer puts into the image, scaled by
//    the counts of the whole sky by magnitude (catalogue/sky_density.h). That query asks the
//    stored sky tiles alone (ConeQuery::stored_only: the local catalogue and the cache, never the
//    services), which answer as deep as they go; their answer replaces the search's where it goes
//    deeper. Up to four rounds pair (nearest pairs first, at five times the RMS, 2 pixels to the
//    match radius) and fit, until the pairs no longer change; it is taken when it holds more pairs
//    than the search's, passes the test against chance among all stars at the radius of its last
//    pairing, and keeps the scale in range. The pairs are not weighted by the signal to noise of
//    their image stars: on synthetic fields with realistic noise the faint stars' positions were
//    only slightly worse, the rejection beyond 3.5 robust standard deviations leaves out those
//    that are much worse, and weights from the Cramer-Rao bound of a Gaussian profile's position
//    in white noise (sqrt(2 / pi) pixels per axis over the peak's signal to noise, from its
//    Fisher information) did not bring the corners closer. Cancelling ends the solve here too;
//    when the time budget runs out, the last fit stops before its next round, and the search's
//    solution stands unless a finished round gave a fit to take. A round that fails ends the last
//    fit too, with the fit of the round before it, if there was one.

// 8. Blind solving (PlateSolveLimits::blind). The blind solver (starbench/blind_solver.h) gets
//    the stars already measured and gives a rough centre and scale, or nothing. With it, the run
//    above is repeated with that centre and scale as its hint (5 % of tolerance on the scale) and
//    a search radius of 0: the blind solver's centre is good to a small part of the field, so the
//    field there is the only trial field, and every check of the search (the test against chance
//    above all) decides as for any other hint. The blind solver's field width, from the hint's
//    scale, narrows its search to a factor of 1.5 either way. The time budget covers the whole
//    run: the blind solver gets what is left of it, at most PlateSolveLimits::blind_deadline,
//    and the field around its position what is left after it.

#include <starbench/plate_solver.h>

#include "astrometry/plate_fit.h"
#include "astrometry/triangle_match.h"
#include "catalogue/sky_density.h"

#include <starbench/process.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <locale>
#include <numbers>
#include <span>
#include <sstream>
#include <tuple>
#include <utility>

namespace starbench {

namespace {

using Clock = std::chrono::steady_clock;
using detail::MatchPoint;
using detail::Similarity;

constexpr double degree = std::numbers::pi / 180.0;

/// The ladder of scales without a hint's scale.
constexpr double ladder_step = 1.4;
constexpr double ladder_tolerance = 0.2;
/// Rings of trial centres lie this many cone radii apart.
constexpr double ring_step = 0.8;
/// The match radius of the verification as a share of the half diagonal, and its bounds.
constexpr double match_radius_share = 0.004;
constexpr double least_match_radius = 3.0;
constexpr double largest_match_radius = 8.0;
/// The refinement's radius: this many RMS of the residuals, at least least_fit_radius pixels.
constexpr double fit_radius_rms = 5.0;
constexpr double least_fit_radius = 2.0;
constexpr int linear_rounds = 3;
constexpr int refinement_rounds = 12;
/// Triangles with a side shorter than this share of the half diagonal (and than 5 pixels) are
/// left out: their invariants carry the errors of position most.
constexpr double shortest_side_share = 0.02;
constexpr double shortest_side = 5.0;
/// The most similarities verified per field.
constexpr std::size_t most_hypotheses = 200;
/// The magnitude limits the solver chooses from, and the share of the mean density of the sky
/// that a sparse field has.
constexpr double brightest_limit = 8.0;
constexpr double faintest_limit = 20.0;
constexpr double sparse_share = 1.0 / 3.0;
constexpr double deepening = 1.5;
constexpr int deepenings = 2;
/// The refined scale may leave the range tried by this factor at most.
constexpr double scale_slack = 1.05;
/// Spots this many times as elongated as the median star are not stars to match: knots and
/// filaments of nebulae, trails, blends.
constexpr double most_elongation = 1.5;
/// The second way to match a field: the most image stars whose neighbour triangles are compared,
/// the neighbours each star forms triangles with, and the shortest side of such a triangle in
/// pixels.
constexpr std::size_t dense_stars = 1500;
constexpr std::size_t dense_neighbours = 8;
constexpr double dense_shortest_side = 8.0;
/// The fewest stars on each side for it.
constexpr std::size_t least_dense_stars = 20;
/// The most image stars the accepted solution is fitted to at the end, and the rounds of it. On
/// synthetic wide fields twice as many stars brought the corners closer by a few per cent only:
/// beyond this, the model and not the number of pairs limits them.
constexpr std::size_t most_fit_stars = 20000;
constexpr int final_rounds = 4;

/// The least number of pairs that passes the test against chance (step 5 above) when chance
/// makes expected of them on average.
std::size_t clear_of_chance(double expected) {
    const double deviations = expected + std::max(6.0 * std::sqrt(expected), 4.0);
    return static_cast<std::size_t>(std::ceil(
        2.0 + std::max(deviations, static_cast<double>(detail::pairs_beyond_chance(expected)))));
}

constexpr const char* no_hint_message =
    "no centre to search around was given: the solver needs the approximate right ascension and "
    "declination of the image's centre";

std::string too_few_stars_message(std::size_t count) {
    return std::to_string(count) + (count == 1 ? " star was" : " stars were") +
           " found in the image; the solver needs at least " + std::to_string(least_plate_stars);
}

/// The tolerance of the scale around the blind solver's, and the factor by which the field the
/// blind solver considers may differ from the one the hint's scale gives.
constexpr double blind_scale_tolerance = 0.05;
constexpr double blind_field_factor = 1.5;

struct UnitVector {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

UnitVector unit_of(const SkyPosition& position) {
    const double ra = position.ra * degree;
    const double dec = position.dec * degree;
    return {std::cos(dec) * std::cos(ra), std::cos(dec) * std::sin(ra), std::sin(dec)};
}

double dot(const UnitVector& a, const UnitVector& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/// A number with a fixed count of decimals, independently of the locale.
std::string fixed(double value, int decimals) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream.setf(std::ios::fixed);
    stream.precision(decimals);
    stream << value;
    return stream.str();
}

/// The area of a cone of the radius (degrees) in square degrees.
double cone_area(double radius) {
    return 2.0 * std::numbers::pi * (1.0 - std::cos(radius * degree)) / (degree * degree);
}

/// The magnitude down to which a cone of the area (square degrees) holds the count of stars
/// where the sky is sparse.
double limit_for(double area, double count) {
    for (int tenth = 0;; ++tenth) {
        const double limit = brightest_limit + 0.1 * tenth;
        if (limit >= faintest_limit) {
            return faintest_limit;
        }
        const double density =
            detail::estimated_sky_sources(limit) / detail::sky_area_square_degrees * sparse_share;
        if (density * area >= count) {
            return limit;
        }
    }
}

/// The magnitude, in tenths below depth, down to which a field that holds count stars down to
/// depth holds wanted ones, when its counts grow with the magnitude as those of the whole sky do;
/// faintest_limit at most.
double deeper_limit(double depth, double count, double wanted) {
    const double base = detail::estimated_sky_sources(depth);
    for (int tenth = 1;; ++tenth) {
        const double limit = depth + 0.1 * tenth;
        if (limit >= faintest_limit) {
            return faintest_limit;
        }
        if (count * detail::estimated_sky_sources(limit) / base >= wanted) {
            return limit;
        }
    }
}

/// One reading of the scale and what was queried for it.
struct ScaleTrial {
    double scale = 0.0;
    double low = 0.0;
    double high = 0.0;
    /// The cone of a trial field and the distance between rings, degrees.
    double cone_radius = 0.0;
    double ring_distance = 0.0;
    std::size_t rings = 1;
    /// The magnitude limit of its queries.
    double limit = 0.0;
    /// The stars of the last query (around the hint, out to the ring queried), brightest first,
    /// the magnitude its answer is complete through, and where its sky tiles came from.
    std::vector<CatalogueStar> stars;
    std::vector<UnitVector> units;
    double depth = 0.0;
    std::size_t local_tiles = 0;
    std::size_t cached_tiles = 0;
    std::size_t fetched_tiles = 0;
    std::size_t queried_ring = 0;
    bool queried = false;
    /// A query failed: no rings further out.
    bool exhausted = false;
};

/// The image stars in the cells of a grid, for the nearest star within a radius.
class StarGrid {
  public:
    StarGrid(std::span<const MatchPoint> points, double width, double height, double cell)
        : points_(points), cell_(cell),
          columns_(static_cast<std::size_t>(std::max(1.0, std::ceil(width / cell)))),
          rows_(static_cast<std::size_t>(std::max(1.0, std::ceil(height / cell)))),
          starts_(columns_ * rows_ + 1, 0) {
        std::vector<std::size_t> cell_of(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            cell_of[i] = cell_index(points[i].x, points[i].y);
            ++starts_[cell_of[i] + 1];
        }
        for (std::size_t c = 1; c < starts_.size(); ++c) {
            starts_[c] += starts_[c - 1];
        }
        members_.resize(points.size());
        std::vector<std::size_t> fill(starts_.begin(), starts_.end() - 1);
        for (std::size_t i = 0; i < points.size(); ++i) {
            members_[fill[cell_of[i]]++] = static_cast<std::uint32_t>(i);
        }
    }

    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();

    /// The nearest point within the radius (the first in the list among equally near ones), or
    /// none.
    [[nodiscard]] std::size_t nearest(double x, double y, double radius) const {
        const auto reach = static_cast<long long>(std::ceil(radius / cell_));
        const long long cx = static_cast<long long>(std::floor(x / cell_));
        const long long cy = static_cast<long long>(std::floor(y / cell_));
        std::size_t best = none;
        double best_distance = radius * radius;
        for (long long j = cy - reach; j <= cy + reach; ++j) {
            if (j < 0 || j >= static_cast<long long>(rows_)) {
                continue;
            }
            for (long long i = cx - reach; i <= cx + reach; ++i) {
                if (i < 0 || i >= static_cast<long long>(columns_)) {
                    continue;
                }
                const std::size_t c =
                    static_cast<std::size_t>(j) * columns_ + static_cast<std::size_t>(i);
                for (std::size_t k = starts_[c]; k < starts_[c + 1]; ++k) {
                    const std::size_t index = members_[k];
                    const double dx = points_[index].x - x;
                    const double dy = points_[index].y - y;
                    const double distance = dx * dx + dy * dy;
                    if (distance < best_distance ||
                        (distance == best_distance && best != none && index < best)) {
                        best_distance = distance;
                        best = index;
                    }
                }
            }
        }
        return best;
    }

  private:
    [[nodiscard]] std::size_t cell_index(double x, double y) const {
        const auto clamp_to = [](double value, std::size_t count) {
            const double floored = std::floor(value);
            if (!(floored >= 0.0)) {
                return std::size_t{0};
            }
            return std::min(static_cast<std::size_t>(floored), count - 1);
        };
        return clamp_to(y / cell_, rows_) * columns_ + clamp_to(x / cell_, columns_);
    }

    std::span<const MatchPoint> points_;
    double cell_;
    std::size_t columns_;
    std::size_t rows_;
    std::vector<std::size_t> starts_;
    std::vector<std::uint32_t> members_;
};

/// Thrown inside the search to end it with a result.
struct SearchEnd {
    PlateSolveStatus status;
    std::string message;
};

class Solver {
  public:
    Solver(const StarMeasurement& stars, const PlateSolveHint& hint, const StarCatalogue& catalogue,
           const PlateSolveLimits& limits, const PlateSolveOptions& options,
           Clock::time_point start)
        : stars_(stars), hint_(hint), catalogue_(catalogue), limits_(limits), options_(options),
          width_(static_cast<double>(stars.width)), height_(static_cast<double>(stars.height)),
          half_diagonal_(0.5 * std::hypot(width_, height_)),
          match_radius_(std::clamp(match_radius_share * half_diagonal_, least_match_radius,
                                   largest_match_radius)),
          shortest_(std::max(shortest_side, shortest_side_share * half_diagonal_)), start_(start) {}

    PlateSolveResult run();
    const std::string& recentring_problem() const { return recentring_problem_; }

  private:
    [[nodiscard]] Clock::time_point now() const {
        return limits_.clock ? limits_.clock() : Clock::now();
    }
    void say(const std::string& message) const {
        if (limits_.progress) {
            limits_.progress(message);
        }
    }
    void tell() const {
        if (limits_.figures) {
            limits_.figures(figures_);
        }
    }
    void check_stop() const;
    [[nodiscard]] std::vector<ScaleTrial> make_trials() const;
    /// Queries the cone of a trial out to a ring; false if the catalogue could not answer.
    bool query(ScaleTrial& trial, std::size_t ring);
    [[nodiscard]] std::optional<PlateSolution> try_field(const SkyPosition& centre,
                                                         const ScaleTrial& trial);
    [[nodiscard]] std::size_t needed_pairs(std::size_t catalogue_inside, double radius) const;
    /// What the refinement accepts: the solution, the order of its distortion, the radius of its
    /// last pairing, and its pairs (an index in the trial's stars, an index in stars_.stars).
    struct Accepted {
        WorldCoordinates coordinates;
        int order = 0;
        double radius = 0.0;
        std::vector<std::pair<std::size_t, std::size_t>> matched;
    };
    [[nodiscard]] std::optional<Accepted>
    refine(const Similarity& similarity, const SkyPosition& centre, const ScaleTrial& trial);
    /// The last fit of an accepted solution, and the solution that results.
    [[nodiscard]] PlateSolution conclude(const Accepted& accepted, const ScaleTrial& trial);
    /// The answer of the stored sky tiles alone for the field of a solution down to a magnitude;
    /// nothing when they cannot give one.
    [[nodiscard]] std::optional<ConeResult> stored_stars(const WorldCoordinates& coordinates,
                                                         double limit);
    [[nodiscard]] bool past_budget() const {
        return limits_.time_budget > Clock::duration::zero() &&
               now() - start_ >= limits_.time_budget;
    }

    const StarMeasurement& stars_;
    const PlateSolveHint& hint_;
    const StarCatalogue& catalogue_;
    const PlateSolveLimits& limits_;
    const PlateSolveOptions& options_;
    double width_;
    double height_;
    double half_diagonal_;
    double match_radius_;
    double shortest_;
    Clock::time_point start_;

    /// The best of the similarities on the catalogue stars of a field: how many of them it
    /// pairs with image stars, and how many it takes into the image.
    struct Verified {
        std::size_t best = 0;
        std::size_t count = 0;
        std::size_t inside = 0;
    };
    [[nodiscard]] Verified verify(std::span<const Similarity> similarities,
                                  std::span<const MatchPoint> points);
    /// The similarities the neighbour triangles of many stars propose for a field.
    [[nodiscard]] std::vector<Similarity>
    propose_dense(const UnitVector& axis, const SkyPosition& centre, const ScaleTrial& trial) const;

    std::vector<MatchPoint> image_points_;
    /// The index in stars_.stars of each image point.
    std::vector<std::size_t> image_index_;
    /// The image stars of the second way to match, brightest first; image_points_ are the
    /// first of them.
    std::vector<MatchPoint> dense_points_;
    /// All image stars for the last fit of an accepted solution, with their indices in
    /// stars_.stars.
    std::vector<MatchPoint> all_points_;
    std::vector<std::size_t> all_index_;
    std::optional<StarGrid> all_grid_;
    std::size_t pattern_count_ = 0;
    detail::TriangleSet image_triangles_;
    std::optional<StarGrid> grid_;
    mutable std::vector<std::uint32_t> stamps_;
    mutable std::uint32_t stamp_ = 0;

    std::size_t fields_tried_ = 0;
    std::size_t queries_ = 0;
    PlateSolveProgress figures_;
    bool any_answer_ = false;
    std::string catalogue_problem_;
    std::string recentring_problem_;
};

void Solver::check_stop() const {
    if (limits_.cancel != nullptr && limits_.cancel->load(std::memory_order_relaxed)) {
        throw SearchEnd{PlateSolveStatus::cancelled, "the plate solving was cancelled"};
    }
    if (limits_.time_budget > Clock::duration::zero() && now() - start_ >= limits_.time_budget) {
        const double seconds = std::chrono::duration<double>(limits_.time_budget).count();
        throw SearchEnd{PlateSolveStatus::out_of_time,
                        "the time budget of " + fixed(seconds, 0) + " seconds was used up after " +
                            std::to_string(fields_tried_) + " trial fields without a match"};
    }
}

std::vector<ScaleTrial> Solver::make_trials() const {
    std::vector<double> scales;
    double tolerance = hint_.scale_tolerance;
    if (hint_.pixel_scale) {
        scales.push_back(*hint_.pixel_scale);
        for (const double factor : hint_.scale_factors) {
            const double scale = *hint_.pixel_scale * factor;
            const bool known = std::any_of(scales.begin(), scales.end(), [&](double s) {
                return std::abs(s - scale) <= 1e-9 * scale;
            });
            if (!known) {
                scales.push_back(scale);
            }
        }
    } else {
        tolerance = ladder_tolerance;
        for (double scale = unknown_scale_low; scale <= unknown_scale_high * 1.0001;
             scale *= ladder_step) {
            scales.push_back(scale);
        }
        // The last step can end below the top of the range.
        if (const double last = unknown_scale_high / (1.0 + tolerance); scales.back() < last) {
            scales.push_back(last);
        }
    }
    const double wanted = 2.0 * static_cast<double>(options_.reference_stars);
    std::vector<ScaleTrial> trials;
    for (const double scale : scales) {
        ScaleTrial trial;
        trial.scale = scale;
        trial.low = scale / (1.0 + tolerance);
        trial.high = scale * (1.0 + tolerance);
        trial.cone_radius = std::min(90.0, half_diagonal_ * trial.high / 3600.0);
        trial.ring_distance = ring_step * trial.cone_radius;
        trial.rings = limits_.search_radius > 0.0
                          ? 1 + static_cast<std::size_t>(
                                    std::floor(limits_.search_radius / trial.ring_distance + 0.5))
                          : 1;
        trial.limit =
            options_.magnitude_limit.value_or(limit_for(cone_area(trial.cone_radius), wanted));
        trials.push_back(std::move(trial));
    }
    return trials;
}

bool Solver::query(ScaleTrial& trial, std::size_t ring) {
    ConeQuery cone;
    cone.centre = *hint_.centre;
    cone.radius =
        std::min(90.0, static_cast<double>(ring) * trial.ring_distance + trial.cone_radius * 1.02);
    cone.epoch = options_.epoch;
    QueryControl control;
    control.cancel = limits_.cancel;
    if (limits_.progress) {
        control.progress = limits_.progress;
    }
    if (limits_.figures) {
        control.figures = [this](const CatalogueProgress& catalogue) {
            figures_.catalogue = catalogue;
            tell();
        };
    }
    const double wanted = 2.0 * static_cast<double>(options_.reference_stars);
    ConeResult answer;
    double previous_limit = trial.limit;
    for (int deepened = 0;; ++deepened) {
        cone.magnitude_limit = trial.limit;
        say("Asking the catalogue for the stars within " + fixed(cone.radius, 2) +
            " degrees of the hint down to G " + fixed(trial.limit, 1));
        figures_.stage = PlateSolveProgress::Stage::catalogue;
        figures_.catalogue = {};
        figures_.catalogue.magnitude_limit = trial.limit;
        ++figures_.queries;
        tell();
        try {
            ++queries_;
            if (options_.magnitude_limit) {
                answer = catalogue_.query(cone, control);
            } else {
                // The automatic limit: a catalogue that does not reach it gives the stars it
                // holds.
                StoredDepthAnswer stored = query_as_deep_as_stored(catalogue_, cone, control);
                answer = std::move(stored.result);
                if (!stored.shortfall.empty()) {
                    say("The catalogue holds these stars only down to G " +
                        fixed(answer.complete_through, 1) + ", so the search uses those");
                }
            }
        } catch (const CatalogueCancelled&) {
            throw SearchEnd{PlateSolveStatus::cancelled, "the plate solving was cancelled"};
        } catch (const CatalogueError& error) {
            if (deepened > 0) {
                // The shallower answer stands.
                trial.limit = previous_limit;
                break;
            }
            if (catalogue_problem_.empty()) {
                catalogue_problem_ = error.what();
            }
            trial.exhausted = true;
            return false;
        }
        trial.stars = std::move(answer.stars);
        trial.depth = std::min(trial.limit, answer.complete_through);
        trial.local_tiles = answer.local_tiles;
        trial.cached_tiles = answer.cached_tiles;
        trial.fetched_tiles = answer.fetched_tiles;
        const bool sparse = static_cast<double>(trial.stars.size()) < wanted / 4.0;
        if (ring > 0 || options_.magnitude_limit || !sparse || deepened == deepenings ||
            trial.limit >= faintest_limit || answer.complete_through < trial.limit - 1e-9) {
            break;
        }
        previous_limit = trial.limit;
        trial.limit = std::min(faintest_limit, trial.limit + deepening);
    }
    any_answer_ = true;
    trial.queried = true;
    trial.queried_ring = ring;
    if (ring == 0 && !options_.magnitude_limit &&
        static_cast<double>(trial.stars.size()) > 2.0 * wanted) {
        // Dense sky: the rings need no fainter stars than the field at the hint showed.
        const auto& last = trial.stars[static_cast<std::size_t>(2.0 * wanted) - 1].source;
        if (std::isfinite(last.g)) {
            trial.limit =
                std::min(trial.limit, std::ceil(static_cast<double>(last.g) * 10.0) / 10.0);
        }
    }
    trial.units.clear();
    trial.units.reserve(trial.stars.size());
    for (const CatalogueStar& star : trial.stars) {
        trial.units.push_back(unit_of(star.position));
    }
    return true;
}

std::size_t Solver::needed_pairs(std::size_t catalogue_inside, double radius) const {
    const double expected = static_cast<double>(catalogue_inside) *
                            static_cast<double>(image_points_.size()) * std::numbers::pi * radius *
                            radius / (width_ * height_);
    return std::max(least_plate_stars, clear_of_chance(expected));
}

std::optional<PlateSolution> Solver::try_field(const SkyPosition& centre, const ScaleTrial& trial) {
    const UnitVector axis = unit_of(centre);
    const double cos_radius = std::cos(trial.cone_radius * degree);
    const std::size_t most = 2 * options_.reference_stars;
    std::vector<MatchPoint> points;
    for (std::size_t i = 0; i < trial.stars.size() && points.size() < most; ++i) {
        if (dot(trial.units[i], axis) < cos_radius) {
            continue;
        }
        const auto plane = detail::tangent_coordinates(centre, trial.stars[i].position);
        if (plane) {
            points.push_back({(*plane)[0] * 3600.0, (*plane)[1] * 3600.0});
        }
    }
    if (points.size() < least_plate_stars) {
        return std::nullopt;
    }
    const std::span<const MatchPoint> pattern(points.data(),
                                              std::min(points.size(), 2 * pattern_count_));
    const detail::TriangleSet triangles = detail::triangles_of(pattern, shortest_ * trial.low);
    const std::vector<Similarity> similarities = detail::propose_similarities(
        image_triangles_, std::span<const MatchPoint>(image_points_.data(), pattern_count_),
        triangles, pattern, trial.low, trial.high, shortest_);

    Verified found = verify(similarities, points);
    std::span<const Similarity> proposed(similarities);
    std::vector<Similarity> dense;
    if (found.count == 0 || found.count < needed_pairs(found.inside, match_radius_)) {
        // The brightest stars of the image are not always the brightest of the catalogue: in a
        // stretched image the brightest are too large to be found as stars, and spots of a
        // nebula stand among the rest.
        dense = propose_dense(axis, centre, trial);
        proposed = dense;
        found = verify(proposed, points);
    }
    if (found.count == 0 || found.count < needed_pairs(found.inside, match_radius_)) {
        return std::nullopt;
    }
    say("Found a match with " + std::to_string(found.count) + " stars; fitting the solution");
    figures_.stage = PlateSolveProgress::Stage::fitting;
    figures_.matched = found.count;
    tell();
    const std::optional<Accepted> accepted = refine(proposed[found.best], centre, trial);
    if (!accepted) {
        return std::nullopt;
    }
    return conclude(*accepted, trial);
}

Solver::Verified Solver::verify(std::span<const Similarity> similarities,
                                std::span<const MatchPoint> points) {
    Verified verified;
    for (std::size_t h = 0; h < std::min(similarities.size(), most_hypotheses); ++h) {
        ++stamp_;
        std::size_t inside = 0;
        std::size_t count = 0;
        for (const MatchPoint& point : points) {
            const MatchPoint pixel = similarities[h].inverse(point);
            if (!(pixel.x >= 0.0 && pixel.x < width_ && pixel.y >= 0.0 && pixel.y < height_)) {
                continue;
            }
            ++inside;
            const std::size_t found = grid_->nearest(pixel.x, pixel.y, match_radius_);
            if (found != StarGrid::none && stamps_[found] != stamp_) {
                stamps_[found] = stamp_;
                ++count;
            }
        }
        if (count > verified.count) {
            verified.best = h;
            verified.count = count;
            verified.inside = inside;
        }
    }
    return verified;
}

std::vector<Similarity> Solver::propose_dense(const UnitVector& axis, const SkyPosition& centre,
                                              const ScaleTrial& trial) const {
    // Both lists about as dense: as many catalogue stars per image star as the cone is larger
    // than the image, or fewer image stars where the catalogue's answer is not that deep.
    const double cone_pixels = trial.cone_radius * 3600.0 / trial.scale;
    const double share =
        std::max(1.0, std::numbers::pi * cone_pixels * cone_pixels / (width_ * height_));
    const double cos_radius = std::cos(trial.cone_radius * degree);
    const auto most = static_cast<std::size_t>(
        std::min(65535.0, std::ceil(share * static_cast<double>(dense_points_.size()))));
    std::vector<MatchPoint> reference;
    for (std::size_t i = 0; i < trial.stars.size() && reference.size() < most; ++i) {
        if (dot(trial.units[i], axis) < cos_radius) {
            continue;
        }
        if (const auto plane = detail::tangent_coordinates(centre, trial.stars[i].position)) {
            reference.push_back({(*plane)[0] * 3600.0, (*plane)[1] * 3600.0});
        }
    }
    const std::size_t count = std::min(
        dense_points_.size(),
        static_cast<std::size_t>(std::ceil(static_cast<double>(reference.size()) / share)));
    if (count < least_dense_stars || reference.size() < least_dense_stars) {
        return {};
    }
    const std::span<const MatchPoint> image(dense_points_.data(), count);
    const detail::TriangleSet image_triangles =
        detail::neighbour_triangles_of(image, dense_neighbours, dense_shortest_side);
    const detail::TriangleSet triangles = detail::neighbour_triangles_of(
        reference, dense_neighbours, dense_shortest_side * trial.low);
    return detail::propose_similarities(image_triangles, image, triangles, reference, trial.low,
                                        trial.high, shortest_);
}

std::optional<Solver::Accepted> Solver::refine(const Similarity& similarity,
                                               const SkyPosition& centre, const ScaleTrial& trial) {
    // The first solution: the similarity around the image's centre.
    const PixelPosition reference_pixel{width_ / 2.0, height_ / 2.0};
    const auto sky_of = [&](double x, double y) {
        const MatchPoint plane = similarity.apply({x, y});
        return detail::from_tangent_coordinates(centre, plane.x / 3600.0, plane.y / 3600.0);
    };
    WorldCoordinates coordinates;
    coordinates.reference = sky_of(reference_pixel.x, reference_pixel.y);
    coordinates.reference_pixel = reference_pixel;
    const double step = std::max(16.0, std::min(width_, height_) / 4.0);
    const auto along_x = detail::tangent_coordinates(
        coordinates.reference, sky_of(reference_pixel.x + step, reference_pixel.y));
    const auto along_y = detail::tangent_coordinates(
        coordinates.reference, sky_of(reference_pixel.x, reference_pixel.y + step));
    if (!along_x || !along_y) {
        return std::nullopt;
    }
    coordinates.matrix = {(*along_x)[0] / step, (*along_y)[0] / step, (*along_x)[1] / step,
                          (*along_y)[1] / step};
    if (!coordinates.valid()) {
        return std::nullopt;
    }

    // The catalogue stars around the field of the first solution.
    const UnitVector axis = unit_of(coordinates.pixel_to_sky(reference_pixel));
    const double field = half_diagonal_ * coordinates.pixel_scale() / 3600.0 * 1.05;
    const double cos_field = std::cos(std::min(field, 90.0) * degree);
    std::vector<std::size_t> candidates;
    for (std::size_t i = 0;
         i < trial.stars.size() && candidates.size() < 2 * options_.reference_stars; ++i) {
        if (dot(trial.units[i], axis) >= cos_field) {
            candidates.push_back(i);
        }
    }

    const int final_order = options_.distortion_order <= 1 ? 0 : options_.distortion_order;
    double radius = match_radius_;
    std::vector<std::pair<std::size_t, std::size_t>> previous;
    std::vector<std::pair<std::size_t, std::size_t>> kept;
    std::optional<detail::PlateFit> fit;
    std::size_t inside = 0;
    for (int round = 0; round < refinement_rounds; ++round) {
        const int order = round < linear_rounds ? 0 : final_order;
        // Pairs: each catalogue star with its nearest image star, the nearest pairs first.
        struct Candidate {
            double distance;
            std::size_t catalogue;
            std::size_t image;
        };
        std::vector<Candidate> found;
        inside = 0;
        for (const std::size_t index : candidates) {
            const auto pixel = coordinates.sky_to_pixel(trial.stars[index].position);
            if (!pixel ||
                !(pixel->x >= 0.0 && pixel->x < width_ && pixel->y >= 0.0 && pixel->y < height_)) {
                continue;
            }
            ++inside;
            const std::size_t image = grid_->nearest(pixel->x, pixel->y, radius);
            if (image != StarGrid::none) {
                found.push_back({std::hypot(image_points_[image].x - pixel->x,
                                            image_points_[image].y - pixel->y),
                                 index, image});
            }
        }
        std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
            return std::tie(a.distance, a.catalogue, a.image) <
                   std::tie(b.distance, b.catalogue, b.image);
        });
        std::vector<bool> image_used(image_points_.size(), false);
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        for (const Candidate& candidate : found) {
            if (!image_used[candidate.image]) {
                image_used[candidate.image] = true;
                pairs.emplace_back(candidate.catalogue, candidate.image);
            }
        }
        std::sort(pairs.begin(), pairs.end());
        if (pairs.size() < least_plate_stars) {
            return std::nullopt;
        }
        std::vector<detail::FitPair> fit_pairs;
        fit_pairs.reserve(pairs.size());
        for (const auto& [catalogue, image] : pairs) {
            fit_pairs.push_back({{image_points_[image].x, image_points_[image].y},
                                 trial.stars[catalogue].position});
        }
        fit = detail::fit_plate(fit_pairs, reference_pixel, coordinates.reference, order,
                                stars_.width, stars_.height, &recentring_problem_);
        if (!fit) {
            return std::nullopt;
        }
        coordinates = fit->coordinates;
        kept.clear();
        double sum = 0.0;
        for (const std::size_t k : fit->kept) {
            const auto pixel = coordinates.sky_to_pixel(trial.stars[pairs[k].first].position);
            if (pixel) {
                kept.push_back(pairs[k]);
                const MatchPoint& star = image_points_[pairs[k].second];
                sum += (pixel->x - star.x) * (pixel->x - star.x) +
                       (pixel->y - star.y) * (pixel->y - star.y);
            }
        }
        const double rms =
            std::sqrt(sum / static_cast<double>(std::max<std::size_t>(kept.size(), 1)));
        if (round + 1 >= linear_rounds) {
            const double next = std::clamp(fit_radius_rms * rms, least_fit_radius, match_radius_);
            if (round >= linear_rounds && kept == previous) {
                break;
            }
            radius = next;
        }
        previous = kept;
    }
    if (!fit || kept.size() < needed_pairs(inside, radius)) {
        return std::nullopt;
    }
    if (const double first_scale = coordinates.pixel_scale();
        !(first_scale >= trial.low / scale_slack && first_scale <= trial.high * scale_slack)) {
        return std::nullopt;
    }

    // The pairs in indices of stars_.stars.
    Accepted accepted;
    accepted.coordinates = coordinates;
    accepted.order = fit->order;
    accepted.radius = radius;
    accepted.matched.reserve(kept.size());
    for (const auto& [catalogue, image] : kept) {
        accepted.matched.emplace_back(catalogue, image_index_[image]);
    }
    return accepted;
}

std::optional<ConeResult> Solver::stored_stars(const WorldCoordinates& coordinates, double limit) {
    ConeQuery cone;
    cone.centre = coordinates.field_centre(stars_.width, stars_.height);
    cone.radius = std::min(90.0, coordinates.field_radius(stars_.width, stars_.height) * 1.02);
    cone.magnitude_limit = limit;
    cone.epoch = options_.epoch;
    cone.stored_only = true;
    QueryControl control;
    control.cancel = limits_.cancel;
    if (limits_.progress) {
        control.progress = limits_.progress;
    }
    if (limits_.figures) {
        control.figures = [this](const CatalogueProgress& catalogue) {
            figures_.catalogue = catalogue;
            tell();
        };
    }
    say("Asking the stored catalogue, without the network, for the stars of the field down to G " +
        fixed(limit, 1) + " for the last fit");
    figures_.stage = PlateSolveProgress::Stage::catalogue;
    figures_.catalogue = {};
    figures_.catalogue.magnitude_limit = limit;
    ++figures_.queries;
    ++queries_;
    tell();
    try {
        return catalogue_.query(cone, control);
    } catch (const CatalogueCancelled&) {
        throw SearchEnd{PlateSolveStatus::cancelled, "the plate solving was cancelled"};
    } catch (const CatalogueError& error) {
        say(std::string("The stored catalogue gave no stars for the last fit: ") + error.what());
    }
    return std::nullopt;
}

PlateSolution Solver::conclude(const Accepted& accepted, const ScaleTrial& trial) {
    WorldCoordinates coordinates = accepted.coordinates;
    int fitted_order = accepted.order;
    // The pairs: the catalogue star and the index in stars_.stars.
    std::vector<std::pair<const CatalogueStar*, std::size_t>> matched;
    matched.reserve(accepted.matched.size());
    for (const auto& [catalogue, image] : accepted.matched) {
        matched.emplace_back(&trial.stars[catalogue], image);
    }
    PlateFitStars fit_stars;
    fit_stars.depth = trial.depth;
    fit_stars.search_depth = trial.depth;
    fit_stars.local_tiles = trial.local_tiles;
    fit_stars.cached_tiles = trial.cached_tiles;
    fit_stars.fetched_tiles = trial.fetched_tiles;

    const auto inside_image = [&](const WorldCoordinates& solution, const SkyPosition& position) {
        const auto pixel = solution.sky_to_pixel(position);
        return pixel && pixel->x >= 0.0 && pixel->x < width_ && pixel->y >= 0.0 &&
               pixel->y < height_;
    };
    // The catalogue stars around the field: those of the search's answer, or of a deeper one.
    const UnitVector axis = unit_of(coordinates.field_centre(stars_.width, stars_.height));
    const double cos_field = std::cos(
        std::min(90.0, coordinates.field_radius(stars_.width, stars_.height) * 1.05) * degree);
    std::vector<const CatalogueStar*> offered;
    for (std::size_t i = 0; i < trial.stars.size(); ++i) {
        if (dot(trial.units[i], axis) >= cos_field) {
            offered.push_back(&trial.stars[i]);
        }
    }
    // Kept alive while matched points into it.
    std::optional<ConeResult> deeper;
    if (all_grid_ && !past_budget()) {
        // The last fit wants about as many catalogue stars in the field as it has image stars:
        // the image stars beyond the catalogue's depth then find their counterparts, and few
        // catalogue stars are left without one to pair by chance. From the count the search's
        // answer gives the field down to its depth, the counts of the whole sky by magnitude
        // (catalogue/sky_density.h) say how much deeper that is.
        std::size_t inside = 0;
        for (const CatalogueStar* star : offered) {
            if (inside_image(coordinates, star->position)) {
                ++inside;
            }
        }
        const auto wanted = static_cast<double>(all_points_.size());
        double limit = trial.depth;
        if (inside > 0 && static_cast<double>(inside) < wanted) {
            limit = deeper_limit(trial.depth, static_cast<double>(inside), wanted);
            if (options_.magnitude_limit) {
                limit = std::min(limit, *options_.magnitude_limit);
            }
        }
        if (limit > trial.depth + 0.05) {
            deeper = stored_stars(coordinates, limit);
            if (deeper && deeper->complete_through > trial.depth + 1e-6 && !deeper->stars.empty()) {
                offered.clear();
                for (const CatalogueStar& star : deeper->stars) {
                    if (dot(unit_of(star.position), axis) >= cos_field) {
                        offered.push_back(&star);
                    }
                }
                fit_stars.depth = deeper->complete_through;
                fit_stars.deepened = true;
                fit_stars.local_tiles = deeper->local_tiles;
                fit_stars.cached_tiles = deeper->cached_tiles;
                fit_stars.fetched_tiles = deeper->fetched_tiles;
                say("The last fit takes the catalogue stars down to G " +
                    fixed(fit_stars.depth, 1) + " from " + plate_fit_source_text(fit_stars));
            } else {
                say("The stored catalogue holds no stars deeper than the search's, down to G " +
                    fixed(trial.depth, 1) + "; the last fit takes those");
            }
        }
    }

    // The solution stands. A last fit takes every star of the image and of the catalogue that it
    // brings together: many more pairs hold the distortion out to the corners.
    if (all_grid_) {
        const int final_order = options_.distortion_order <= 1 ? 0 : options_.distortion_order;
        const PixelPosition reference_pixel = coordinates.reference_pixel;
        WorldCoordinates wide = coordinates;
        std::vector<std::pair<std::size_t, std::size_t>> wide_pairs;
        std::vector<std::pair<std::size_t, std::size_t>> previous_pairs;
        int wide_order = fitted_order;
        std::size_t wide_inside = 0;
        double wide_radius = accepted.radius;
        double paired_radius = wide_radius;
        bool fitted = false;
        figures_.stage = PlateSolveProgress::Stage::fitting;
        for (int round = 0; round < final_rounds; ++round) {
            if (limits_.cancel != nullptr && limits_.cancel->load(std::memory_order_relaxed)) {
                throw SearchEnd{PlateSolveStatus::cancelled, "the plate solving was cancelled"};
            }
            if (past_budget()) {
                // The search found its solution in time; the last fit ends with what it has.
                say("The time budget is used up; the last fit ends after " + std::to_string(round) +
                    (round == 1 ? " round" : " rounds"));
                break;
            }
            struct Candidate {
                double distance;
                std::size_t catalogue;
                std::size_t image;
            };
            std::vector<Candidate> found;
            std::size_t inside = 0;
            for (std::size_t index = 0; index < offered.size(); ++index) {
                const auto pixel = wide.sky_to_pixel(offered[index]->position);
                if (!pixel || !(pixel->x >= 0.0 && pixel->x < width_ && pixel->y >= 0.0 &&
                                pixel->y < height_)) {
                    continue;
                }
                ++inside;
                const std::size_t image = all_grid_->nearest(pixel->x, pixel->y, wide_radius);
                if (image != StarGrid::none) {
                    found.push_back({std::hypot(all_points_[image].x - pixel->x,
                                                all_points_[image].y - pixel->y),
                                     index, image});
                }
            }
            std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
                return std::tie(a.distance, a.catalogue, a.image) <
                       std::tie(b.distance, b.catalogue, b.image);
            });
            std::vector<bool> image_used(all_points_.size(), false);
            std::vector<std::pair<std::size_t, std::size_t>> pairs;
            for (const Candidate& candidate : found) {
                if (!image_used[candidate.image]) {
                    image_used[candidate.image] = true;
                    pairs.emplace_back(candidate.catalogue, candidate.image);
                }
            }
            std::sort(pairs.begin(), pairs.end());
            std::vector<detail::FitPair> fit_pairs;
            fit_pairs.reserve(pairs.size());
            for (const auto& [catalogue, image] : pairs) {
                fit_pairs.push_back(
                    {{all_points_[image].x, all_points_[image].y}, offered[catalogue]->position});
            }
            figures_.matched = pairs.size();
            tell();
            std::string problem;
            const auto wide_fit =
                pairs.size() < least_plate_stars
                    ? std::nullopt
                    : detail::fit_plate(fit_pairs, reference_pixel, wide.reference, final_order,
                                        stars_.width, stars_.height, &problem);
            if (!wide_fit) {
                if (!problem.empty()) {
                    say(problem);
                }
                // The fit of the round before stands.
                break;
            }
            fitted = true;
            wide_inside = inside;
            paired_radius = wide_radius;
            wide = wide_fit->coordinates;
            wide_order = wide_fit->order;
            wide_pairs.clear();
            double sum = 0.0;
            for (const std::size_t k : wide_fit->kept) {
                if (const auto pixel = wide.sky_to_pixel(offered[pairs[k].first]->position)) {
                    wide_pairs.push_back(pairs[k]);
                    const MatchPoint& star = all_points_[pairs[k].second];
                    sum += (pixel->x - star.x) * (pixel->x - star.x) +
                           (pixel->y - star.y) * (pixel->y - star.y);
                }
            }
            const double rms =
                std::sqrt(sum / static_cast<double>(std::max<std::size_t>(wide_pairs.size(), 1)));
            wide_radius = std::clamp(fit_radius_rms * rms, least_fit_radius, match_radius_);
            // The same pairs again give the same fit.
            if (round > 0 && wide_pairs == previous_pairs) {
                break;
            }
            previous_pairs = wide_pairs;
        }
        // Taken only when it holds more stars and passes the test against chance among all of
        // them, at the radius its pairs were found within.
        const double expected = static_cast<double>(wide_inside) *
                                static_cast<double>(all_points_.size()) * std::numbers::pi *
                                paired_radius * paired_radius / (width_ * height_);
        const double wide_scale = wide.pixel_scale();
        if (fitted && wide_pairs.size() > matched.size() &&
            wide_pairs.size() >= clear_of_chance(expected) &&
            wide_scale >= trial.low / scale_slack && wide_scale <= trial.high * scale_slack) {
            coordinates = wide;
            fitted_order = wide_order;
            matched.clear();
            for (const auto& [catalogue, image] : wide_pairs) {
                matched.emplace_back(offered[catalogue], all_index_[image]);
            }
        } else if (fit_stars.deepened) {
            // The deeper stars did not make the solution: it rests on the search's.
            fit_stars.depth = fit_stars.search_depth;
            fit_stars.deepened = false;
            fit_stars.local_tiles = trial.local_tiles;
            fit_stars.cached_tiles = trial.cached_tiles;
            fit_stars.fetched_tiles = trial.fetched_tiles;
        }
    }
    // Brightest catalogue star first, as the search's pairs come.
    std::sort(matched.begin(), matched.end(), [](const auto& a, const auto& b) {
        return std::tie(a.first->source.g, a.first->source.source_id, a.second) <
               std::tie(b.first->source.g, b.first->source.source_id, b.second);
    });
    const double scale = coordinates.pixel_scale();

    PlateSolution solution;
    solution.coordinates = coordinates;
    solution.distortion_order = fitted_order;
    solution.fit_stars = fit_stars;
    double sum_pixels = 0.0;
    double sum_arcsec = 0.0;
    std::size_t projected = 0;
    for (const auto& [catalogue, image] : matched) {
        PlateMatch match;
        match.image_star = stars_.stars[image];
        match.catalogue_star = *catalogue;
        const PixelPosition at{match.image_star.x, match.image_star.y};
        // Both fits keep only pairs that project back through the fitted solution.
        const auto pixel = coordinates.sky_to_pixel(match.catalogue_star.position);
        match.residual_pixels = pixel ? std::hypot(pixel->x - at.x, pixel->y - at.y)
                                      : std::numeric_limits<double>::quiet_NaN();
        match.residual_arcsec =
            angular_distance(coordinates.pixel_to_sky(at), match.catalogue_star.position) * 3600.0;
        if (pixel) {
            sum_pixels += match.residual_pixels * match.residual_pixels;
            sum_arcsec += match.residual_arcsec * match.residual_arcsec;
            ++projected;
        }
        solution.matches.push_back(std::move(match));
    }
    if (projected == 0) {
        throw SearchEnd{PlateSolveStatus::no_match, "no matched star projects back into pixels"};
    }
    const auto count = static_cast<double>(projected);
    solution.rms_pixels = std::sqrt(sum_pixels / count);
    solution.rms_arcsec = std::sqrt(sum_arcsec / count);
    say("The solution is fitted to " + std::to_string(solution.matches.size()) +
        " stars down to G " + fixed(fit_stars.depth, 1) + " from " +
        plate_fit_source_text(fit_stars) + ", RMS " + fixed(solution.rms_pixels, 2) + " pixels");
    solution.pixel_scale = scale;
    solution.rotation = coordinates.rotation();
    solution.mirrored = coordinates.mirrored();
    solution.centre = coordinates.field_centre(stars_.width, stars_.height);
    solution.field_width = width_ * scale / 3600.0;
    solution.field_height = height_ * scale / 3600.0;
    solution.field_radius = coordinates.field_radius(stars_.width, stars_.height);
    solution.hint_offset = angular_distance(*hint_.centre, solution.centre);
    solution.hint_scale_ratio =
        hint_.pixel_scale ? scale / *hint_.pixel_scale : std::numeric_limits<double>::quiet_NaN();
    solution.epoch = options_.epoch.value_or(gaia_dr3_epoch);
    return solution;
}

PlateSolveResult Solver::run() {
    recentring_problem_.clear();
    PlateSolveResult result;
    result.detected_stars = stars_.stars.size();
    if (!hint_.centre) {
        result.status = PlateSolveStatus::no_hint;
        result.message = no_hint_message;
        return result;
    }
    if (stars_.stars.size() < least_plate_stars) {
        result.status = PlateSolveStatus::too_few_stars;
        result.message = too_few_stars_message(stars_.stars.size());
        return result;
    }
    const std::size_t fit_count = std::min(stars_.stars.size(), 2 * options_.reference_stars);
    image_points_.reserve(fit_count);
    const double elongated =
        most_elongation *
        (std::isfinite(stars_.median_elongation) ? std::max(1.0, stars_.median_elongation) : 1.0);
    for (std::size_t i = 0; i < stars_.stars.size() && dense_points_.size() < dense_stars; ++i) {
        const MeasuredStar& star = stars_.stars[i];
        if (star.elongation > elongated) {
            continue;
        }
        dense_points_.push_back({star.x, star.y});
        if (image_points_.size() < fit_count) {
            image_points_.push_back({star.x, star.y});
            image_index_.push_back(i);
        }
    }
    if (image_points_.size() < least_plate_stars) {
        // Too few round stars: all spots, as they come.
        image_points_.clear();
        image_index_.clear();
        dense_points_.clear();
        for (std::size_t i = 0; i < stars_.stars.size() && i < dense_stars; ++i) {
            dense_points_.push_back({stars_.stars[i].x, stars_.stars[i].y});
            if (i < fit_count) {
                image_points_.push_back({stars_.stars[i].x, stars_.stars[i].y});
                image_index_.push_back(i);
            }
        }
    }
    pattern_count_ = std::min(image_points_.size(), options_.pattern_stars);
    image_triangles_ = detail::triangles_of(
        std::span<const MatchPoint>(image_points_.data(), pattern_count_), shortest_);
    grid_.emplace(image_points_, width_, height_, largest_match_radius);
    if (stars_.stars.size() > image_points_.size()) {
        for (std::size_t i = 0; i < stars_.stars.size() && all_points_.size() < most_fit_stars;
             ++i) {
            if (stars_.stars[i].elongation <= elongated) {
                all_points_.push_back({stars_.stars[i].x, stars_.stars[i].y});
                all_index_.push_back(i);
            }
        }
        all_grid_.emplace(all_points_, width_, height_, largest_match_radius);
    }
    stamps_.assign(image_points_.size(), 0);

    std::vector<ScaleTrial> trials = make_trials();
    std::size_t rings = 0;
    std::size_t total = 0;
    for (const ScaleTrial& trial : trials) {
        rings = std::max(rings, trial.rings);
        for (std::size_t k = 0; k < trial.rings; ++k) {
            total += k == 0 ? 1
                            : static_cast<std::size_t>(
                                  std::ceil(2.0 * std::numbers::pi * static_cast<double>(k)));
        }
    }
    say("Matching the brightest of " + std::to_string(stars_.stars.size()) +
        " stars found in the image");
    figures_.stage = PlateSolveProgress::Stage::matching;
    figures_.image_stars = stars_.stars.size();
    figures_.fields_total = total;
    tell();

    const auto finish = [&](PlateSolveStatus status, std::string message) {
        result.status = status;
        result.message = std::move(message);
        result.fields_tried = fields_tried_;
        result.catalogue_queries = queries_;
        return result;
    };
    try {
        for (std::size_t ring = 0; ring < rings; ++ring) {
            for (std::size_t t = 0; t < trials.size(); ++t) {
                ScaleTrial& trial = trials[t];
                if (ring >= trial.rings || trial.exhausted) {
                    continue;
                }
                check_stop();
                if (!query(trial, ring)) {
                    if (!any_answer_) {
                        return finish(PlateSolveStatus::no_catalogue,
                                      "the catalogue has no stars for the field: " +
                                          catalogue_problem_);
                    }
                    continue;
                }
                const std::size_t count =
                    ring == 0 ? 1
                              : static_cast<std::size_t>(
                                    std::ceil(2.0 * std::numbers::pi * static_cast<double>(ring)));
                const double distance = static_cast<double>(ring) * trial.ring_distance;
                say(ring == 0 ? "Trying the field at the hint at " + fixed(trial.scale, 3) +
                                    " arcsec/pixel"
                              : "Trying " + std::to_string(count) + " fields at " +
                                    fixed(distance, 2) + " degrees from the hint at " +
                                    fixed(trial.scale, 3) + " arcsec/pixel");
                for (std::size_t i = 0; i < count; ++i) {
                    check_stop();
                    // Odd rings turn by half a step, so that centres of neighbouring rings
                    // do not line up.
                    const double angle = 360.0 *
                                         (static_cast<double>(i) + (ring % 2 == 1 ? 0.5 : 0.0)) /
                                         static_cast<double>(count);
                    const SkyPosition centre =
                        ring == 0 ? *hint_.centre : offset_position(*hint_.centre, angle, distance);
                    figures_.stage = PlateSolveProgress::Stage::matching;
                    figures_.fields_tried = fields_tried_;
                    figures_.field_distance = distance;
                    figures_.field_scale = trial.scale;
                    tell();
                    ++fields_tried_;
                    if (auto solution = try_field(centre, trial)) {
                        std::string message =
                            "solved with " + std::to_string(solution->matches.size()) +
                            " stars, RMS " + fixed(solution->rms_arcsec, 2) + " arcsec";
                        result.solution = std::move(solution);
                        return finish(PlateSolveStatus::solved, std::move(message));
                    }
                }
            }
        }
    } catch (const SearchEnd& end) {
        if (end.status != PlateSolveStatus::cancelled && !any_answer_ &&
            !catalogue_problem_.empty()) {
            return finish(PlateSolveStatus::no_catalogue,
                          "the catalogue has no stars for the field: " + catalogue_problem_);
        }
        return finish(end.status, end.message);
    }
    std::string message;
    if (hint_.pixel_scale) {
        message = "no match within " + fixed(limits_.search_radius, 2) +
                  " degrees of the hint at " + fixed(*hint_.pixel_scale, 3) + " arcsec/pixel";
        for (const ScaleTrial& trial : trials) {
            if (trial.scale != *hint_.pixel_scale) {
                message += " or " + fixed(trial.scale, 3);
            }
        }
        message += " (within " + fixed(hint_.scale_tolerance * 100.0, 0) + " %)";
    } else {
        message = "no match within " + fixed(limits_.search_radius, 2) +
                  " degrees of the hint at scales from " + fixed(unknown_scale_low, 1) + " to " +
                  fixed(unknown_scale_high, 1) + " arcsec/pixel";
    }
    message += " in " + std::to_string(fields_tried_) + " trial fields";
    if (!recentring_problem_.empty()) {
        message += "; " + recentring_problem_;
    }
    if (!catalogue_problem_.empty()) {
        message += "; the catalogue could not give stars further out: " + catalogue_problem_;
    }
    return finish(PlateSolveStatus::no_match, std::move(message));
}

void check_ranges(const PlateSolveHint& hint, const PlateSolveLimits& limits,
                  const PlateSolveOptions& options) {
    const auto out_of_range = [](std::string_view name, double value, std::string_view range) {
        return ParameterError(name, fixed(value, 6) + " is outside the allowed range " +
                                        std::string(range));
    };
    if (hint.centre && !(std::isfinite(hint.centre->ra) && std::abs(hint.centre->dec) <= 90.0)) {
        throw ParameterError("centre", "the declination must lie from -90 to 90 degrees");
    }
    if (hint.pixel_scale && !(*hint.pixel_scale >= 0.01 && *hint.pixel_scale <= 3600.0)) {
        throw out_of_range("pixel_scale", *hint.pixel_scale, "0.01 to 3600");
    }
    if (!(hint.scale_tolerance >= 0.01 && hint.scale_tolerance <= 0.5)) {
        throw out_of_range("scale_tolerance", hint.scale_tolerance, "0.01 to 0.5");
    }
    for (const double factor : hint.scale_factors) {
        if (!(factor >= 0.01 && factor <= 100.0)) {
            throw out_of_range("scale_factors", factor, "0.01 to 100");
        }
    }
    if (!(limits.search_radius >= 0.0 && limits.search_radius <= 90.0)) {
        throw out_of_range("search_radius", limits.search_radius, "0 to 90");
    }
    if (limits.time_budget < Clock::duration::zero()) {
        throw ParameterError("time_budget", "the time budget must not be negative");
    }
    if (options.distortion_order < 0 || options.distortion_order > 5) {
        throw out_of_range("distortion_order", options.distortion_order, "0 to 5");
    }
    if (options.pattern_stars < 8 || options.pattern_stars > 60) {
        throw out_of_range("pattern_stars", static_cast<double>(options.pattern_stars), "8 to 60");
    }
    if (options.reference_stars < 20 || options.reference_stars > 5000) {
        throw out_of_range("reference_stars", static_cast<double>(options.reference_stars),
                           "20 to 5000");
    }
    if (options.magnitude_limit &&
        !(*options.magnitude_limit >= 3.0 && *options.magnitude_limit <= 21.0)) {
        throw out_of_range("magnitude_limit", *options.magnitude_limit, "3 to 21");
    }
    if (options.epoch && !(*options.epoch >= 1000.0 && *options.epoch <= 3000.0)) {
        throw out_of_range("epoch", *options.epoch, "1000 to 3000");
    }
}

} // namespace

std::string_view plate_solve_status_identifier(PlateSolveStatus status) noexcept {
    switch (status) {
    case PlateSolveStatus::solved:
        return "solved";
    case PlateSolveStatus::no_hint:
        return "no_hint";
    case PlateSolveStatus::too_few_stars:
        return "too_few_stars";
    case PlateSolveStatus::no_catalogue:
        return "no_catalogue";
    case PlateSolveStatus::no_match:
        return "no_match";
    case PlateSolveStatus::cancelled:
        return "cancelled";
    case PlateSolveStatus::out_of_time:
        return "out_of_time";
    }
    return "no_match";
}

std::string plate_fit_source_text(const PlateFitStars& stars) {
    std::vector<std::string> parts;
    if (stars.local_tiles > 0) {
        parts.emplace_back("the local catalogue");
    }
    if (stars.cached_tiles > 0) {
        parts.emplace_back("the cache");
    }
    if (stars.fetched_tiles > 0) {
        parts.emplace_back("the online services");
    }
    if (parts.empty()) {
        return "the catalogue";
    }
    std::string text = parts.front();
    for (std::size_t i = 1; i < parts.size(); ++i) {
        text += (i + 1 == parts.size() ? " and " : ", ") + parts[i];
    }
    return text;
}

double pixel_scale_of(double focal_length, double pixel_size) noexcept {
    return 206.264806247 * pixel_size / focal_length;
}

PlateSolveHint hint_from_metadata(const ImageMetadata& metadata) {
    const ApproximatePointing pointing = approximate_pointing(metadata);
    PlateSolveHint hint;
    hint.centre = pointing.centre;
    hint.pixel_scale = pointing.pixel_scale;
    // Only a scale from the pixel size may have left the binning out.
    if (pointing.pixel_scale && pointing.binning > 1.0 &&
        pointing.scale_keywords.starts_with("FOCALLEN")) {
        hint.scale_factors.push_back(pointing.binning);
    }
    return hint;
}

std::string_view blind_solve_mode_identifier(BlindSolveMode mode) noexcept {
    switch (mode) {
    case BlindSolveMode::off:
        return "off";
    case BlindSolveMode::when_needed:
        return "when_needed";
    case BlindSolveMode::always:
        return "always";
    }
    return "off";
}

std::optional<BlindSolveMode> blind_solve_mode_from(std::string_view identifier) {
    for (const BlindSolveMode mode :
         {BlindSolveMode::off, BlindSolveMode::when_needed, BlindSolveMode::always}) {
        if (blind_solve_mode_identifier(mode) == identifier) {
            return mode;
        }
    }
    return std::nullopt;
}

PlateSolveResult solve_plate(const StarMeasurement& stars, const PlateSolveHint& hint,
                             const StarCatalogue& catalogue, const PlateSolveLimits& limits,
                             const PlateSolveOptions& options) {
    check_ranges(hint, limits, options);
    if (stars.width == 0 || stars.height == 0) {
        throw ParameterError("the image is empty");
    }
    if (limits.blind_deadline < std::chrono::milliseconds::zero()) {
        throw ParameterError("blind_deadline", "the deadline of the blind solver must not be "
                                               "negative");
    }
    // Every search measures the same budget from the start of the run.
    const auto now = [&limits] { return limits.clock ? limits.clock() : Clock::now(); };
    const Clock::time_point start = now();
    if (limits.blind == BlindSolveMode::off) {
        return Solver(stars, hint, catalogue, limits, options, start).run();
    }
    PlateSolveResult result;
    result.detected_stars = stars.stars.size();
    if (stars.stars.size() < least_plate_stars) {
        result.status = PlateSolveStatus::too_few_stars;
        result.message = too_few_stars_message(stars.stars.size());
        return result;
    }
    // Stop between searches too, including after callbacks that can take time or cancel.
    Clock::duration remaining = Clock::duration::max();
    const auto stopped = [&](bool cancelled = false) {
        if (cancelled ||
            (limits.cancel != nullptr && limits.cancel->load(std::memory_order_relaxed))) {
            result.status = PlateSolveStatus::cancelled;
            result.message = "the plate solving was cancelled";
            return true;
        }
        if (limits.time_budget > Clock::duration::zero()) {
            remaining = limits.time_budget - (now() - start);
            if (remaining <= Clock::duration::zero()) {
                result.status = PlateSolveStatus::out_of_time;
                result.message = "the time budget for plate solving was used up";
                return true;
            }
        }
        return false;
    };
    const bool searched = limits.blind == BlindSolveMode::when_needed && hint.centre;
    if (searched) {
        if (stopped()) {
            return result;
        }
        result = Solver(stars, hint, catalogue, limits, options, start).run();
        // A bad hint can put the field outside the coverage of the local catalogue.
        if (result.status != PlateSolveStatus::no_match &&
            result.status != PlateSolveStatus::no_catalogue) {
            return result;
        }
    }
    if (stopped()) {
        return result;
    }

    BlindSolveRequest request;
    request.cancel = limits.cancel;
    request.progress = limits.progress;
    if (hint.pixel_scale) {
        const double width = static_cast<double>(stars.width) * *hint.pixel_scale / 3600.0;
        double low = width / blind_field_factor;
        double high = width * blind_field_factor;
        for (const double factor : hint.scale_factors) {
            low = std::min(low, width * factor / blind_field_factor);
            high = std::max(high, width * factor * blind_field_factor);
        }
        request.least_field = low;
        request.most_field = std::min(high, 360.0);
    }
    if (limits.figures) {
        PlateSolveProgress figures;
        figures.stage = PlateSolveProgress::Stage::blind;
        figures.image_stars = stars.stars.size();
        limits.figures(figures);
    }
    if (limits.progress) {
        limits.progress("Looking for the position of " +
                        std::to_string(std::min(stars.stars.size(), most_blind_stars)) +
                        " stars with the blind solver");
    }
    if (stopped()) {
        return result;
    }
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(remaining);
    request.deadline = std::min(limits.blind_deadline, left);
    const BlindSolveResult blind =
        request.deadline <= std::chrono::milliseconds::zero()
            ? BlindSolveResult{BlindSolveStatus::not_found, "no time was left for a blind solve",
                               std::nullopt}
        : limits.blind_solver ? limits.blind_solver(stars, request)
                              : skyshot_blind_solve(stars, request);
    if (stopped(blind.status == BlindSolveStatus::cancelled)) {
        if (result.status == PlateSolveStatus::out_of_time) {
            result.blind = blind.position;
            if (!blind.position) {
                result.blind_problem = blind.message;
            }
        }
        return result;
    }
    if (!blind.position) {
        const std::string problem = blind.message.empty()
                                        ? std::string("the blind solver found no position")
                                        : blind.message;
        if (searched) {
            result.message += "; the blind solver found no position either: " + problem;
        } else if (hint.centre) {
            // always: the search around the hint follows, in what is left of the time budget.
            result = Solver(stars, hint, catalogue, limits, options, start).run();
            if (!result.solved()) {
                result.message += "; the blind solver found no position either: " + problem;
            }
        } else {
            result.status = PlateSolveStatus::no_hint;
            result.message =
                std::string(no_hint_message) + ", and the blind solver gave none: " + problem;
        }
        result.blind_problem = problem;
        return result;
    }

    const BlindPosition& position = *blind.position;
    if (limits.progress) {
        limits.progress(position.solver + " places the image at RA " +
                        fixed(position.centre.ra, 4) + ", Dec " + fixed(position.centre.dec, 4) +
                        " degrees, " + fixed(position.pixel_scale, 3) +
                        " arcsec/pixel; solving the field there");
    }
    PlateSolveHint around;
    around.centre = position.centre;
    around.pixel_scale = std::clamp(position.pixel_scale, 0.01, 3600.0);
    around.scale_tolerance = blind_scale_tolerance;
    if (stopped()) {
        if (result.status == PlateSolveStatus::out_of_time) {
            result.blind = position;
        }
        return result;
    }
    PlateSolveLimits there = limits;
    there.search_radius = 0.0;
    Solver refinement(stars, around, catalogue, there, options, start);
    PlateSolveResult refined = refinement.run();
    refined.fields_tried += result.fields_tried;
    refined.catalogue_queries += result.catalogue_queries;
    refined.blind = position;
    if (refined.solution) {
        PlateSolution& solution = *refined.solution;
        solution.hint_offset = hint.centre ? angular_distance(*hint.centre, solution.centre)
                                           : std::numeric_limits<double>::quiet_NaN();
        solution.hint_scale_ratio = hint.pixel_scale ? solution.pixel_scale / *hint.pixel_scale
                                                     : std::numeric_limits<double>::quiet_NaN();
        refined.message += " around the position that " + position.solver + " found";
    } else if (refined.status == PlateSolveStatus::no_match) {
        refined.message = position.solver + " placed the image at RA " +
                          fixed(position.centre.ra, 4) + ", Dec " + fixed(position.centre.dec, 4) +
                          " degrees, " + fixed(position.pixel_scale, 3) +
                          " arcsec/pixel, but the stars of the catalogue there did not match the "
                          "image's";
        if (!refinement.recentring_problem().empty()) {
            refined.message += "; " + refinement.recentring_problem();
        }
    }
    return refined;
}

PlateSolveResult solve_plate(const Image& image, const PlateSolveHint& hint,
                             const StarCatalogue& catalogue, const PlateSolveLimits& limits,
                             const PlateSolveOptions& options) {
    check_ranges(hint, limits, options);
    PlateSolveOptions given = options;
    if (!given.epoch) {
        given.epoch = observation_epoch(image.metadata());
    }
    if (limits.progress) {
        limits.progress("Finding the stars of the image");
    }
    if (limits.figures) {
        limits.figures(PlateSolveProgress{});
    }
    ExecutionContext context;
    context.cancel = limits.cancel;
    context.thread_limit = limits.thread_limit;
    StarMeasurement stars;
    try {
        stars = measure_stars(image, {given.faintest, given.largest}, context);
    } catch (const ProcessCancelled&) {
        PlateSolveResult result;
        result.status = PlateSolveStatus::cancelled;
        result.message = "the plate solving was cancelled";
        return result;
    }
    return solve_plate(stars, hint, catalogue, limits, given);
}

void apply_plate_solution(ImageMetadata& metadata, const PlateSolution& solution) {
    write_world_coordinates(metadata, solution.coordinates);
}

} // namespace starbench
