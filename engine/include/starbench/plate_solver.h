// SPDX-License-Identifier: GPL-3.0-or-later

// The plate solver: finds where on the sky an image looks (its astrometric solution, see
// starbench/world_coordinates.h) from its stars and the stars of the catalogue
// (starbench/star_catalogue.h), searching around an approximate centre, and stores the solution
// in the image's header keywords.
//
// The method (docs/architecture.md, section "Plate solver", gives it in full):
// 1. The stars of the image are found and fitted as measure_stars finds them
//    (starbench/star_measurement.h); the catalogue gives the stars of a cone around a trial
//    centre at the epoch of the observation, projected onto the tangent plane there.
// 2. Triangles of the brightest stars of both lists are compared by invariants that a shift, a
//    rotation, a change of scale and a mirror image leave alone, and each pair of similar
//    triangles votes for its three pairs of stars: E. J. Groth, "A pattern-matching algorithm for
//    two-dimensional coordinate lists", AJ 91, 1244 (1986), with the invariants of F. G. Valdes
//    et al., "FOCAS automatic catalog matching algorithms", PASP 107, 1119 (1995).
// 3. The pairs with the most votes propose similarities, each checked against all stars: it must
//    pair clearly more stars than chance would (the verification of a hypothesis against the
//    rate of chance matches of D. Lang et al., "Astrometry.net: blind astrometric calibration of
//    arbitrary astronomical images", AJ 139, 1782 (2010), reduced to a count of pairs against
//    its expectation by chance).
// 4. The gnomonic projection (TAN) is fitted to the pairs by least squares, then the SIP
//    polynomials of the order asked for (D. L. Shupe et al., ASP Conf. Ser. 347, 491, 2005)
//    with the inverse polynomials AP and BP, rejecting pairs that do not fit.
// 5. When the field at the hint gives no match, trial centres on rings of growing distance follow,
//    within the search radius and the time budget.
// 6. The solution found is fitted once more to all stars of the image and of the catalogue that
//    it brings together, with catalogue stars about as deep as the image's where the local
//    catalogue or the cache holds them (asked without the network, ConeQuery::stored_only).
//
// Blind solving (PlateSolveLimits::blind). The search above needs a centre. With a blind solver
// (starbench/blind_solver.h, Skyshot), the solver can do without one: the blind solver finds the
// rough centre and scale from the stars alone, when the hint has no centre or its search found
// no match or no catalogue coverage (when_needed), or before any search (always). The field is
// then solved and fitted as above with the blind solver's centre and scale and no rings.
// The blind solver gives only the hint: the solution is the plate solver's own.
//
// The result is the same with any number of threads: the stars are measured as measure_stars
// measures them, and everything after that runs in a fixed order.
//
//     starbench::PlateSolveHint hint = starbench::hint_from_metadata(image.metadata());
//     const auto catalogue = starbench::open_star_catalogue(settings);
//     const starbench::PlateSolveResult result = starbench::solve_plate(image, hint, *catalogue);
//     if (result.solution) {
//         starbench::apply_plate_solution(image.metadata(), *result.solution);
//         for (const starbench::PlateMatch& match : result.solution->matches) {
//             // match.image_star.x, match.image_star.y and match.catalogue_star.source ...
//         }
//     } else {
//         // result.status and result.message say why.
//     }

#pragma once

#include <starbench/blind_solver.h>
#include <starbench/image.h>
#include <starbench/star_catalogue.h>
#include <starbench/star_measurement.h>
#include <starbench/world_coordinates.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// Where the image is thought to look, before it is solved.
struct PlateSolveHint {
    /// The approximate sky position of the image's centre. Needed: the solver searches around it
    /// (it does not search the whole sky).
    std::optional<SkyPosition> centre;
    /// The approximate pixel scale in arcseconds per pixel; none to try scales from
    /// unknown_scale_low to unknown_scale_high.
    std::optional<double> pixel_scale;
    /// How far the true scale may lie from pixel_scale, as a fraction: from pixel_scale / (1 +
    /// tolerance) to pixel_scale * (1 + tolerance). From 0.01 to 0.5.
    double scale_tolerance = 0.15;
    /// Further readings of the scale, as factors of pixel_scale, tried when pixel_scale itself
    /// gives no match: the binning when the header's pixel size may or may not include it.
    std::vector<double> scale_factors;
};

/// The range of scales tried when the hint has none, in arcseconds per pixel.
inline constexpr double unknown_scale_low = 0.3;
inline constexpr double unknown_scale_high = 30.0;

/// The hint that the image's acquisition keywords give (approximate_pointing): the centre from
/// RA/DEC, OBJCTRA/OBJCTDEC or CRVAL1/CRVAL2, the scale from FOCALLEN and XPIXSZ (or PIXSIZE1,
/// YPIXSZ), else PIXSCALE or SCALE, and with XBINNING above 1 a scale from the pixel size times
/// the binning as a further reading, since programs differ in whether XPIXSZ includes the
/// binning.
[[nodiscard]] PlateSolveHint hint_from_metadata(const ImageMetadata& metadata);

/// The pixel scale in arcseconds per pixel of a focal length in millimetres and a pixel size in
/// micrometres: 206.264806247 times the pixel size over the focal length.
[[nodiscard]] double pixel_scale_of(double focal_length, double pixel_size) noexcept;

/// Where a run is, in figures, for a progress display.
struct PlateSolveProgress {
    enum class Stage {
        /// The stars of the image are being found.
        finding_stars,
        /// The catalogue is asked for the stars of the trial fields (catalogue says how far).
        catalogue,
        /// Trial fields are compared with the image.
        matching,
        /// A match is being fitted.
        fitting,
        /// The blind solver looks for the image's position from its stars alone.
        blind,
    };
    Stage stage = Stage::finding_stars;
    /// The stars found in the image; 0 while they are being found.
    std::size_t image_stars = 0;
    /// With catalogue: the figures of the query under way.
    CatalogueProgress catalogue;
    /// Catalogue queries made so far.
    std::size_t queries = 0;
    /// Trial fields tried so far, and those within the search radius at all scales.
    std::size_t fields_tried = 0;
    std::size_t fields_total = 0;
    /// The trial field under way: its distance from the hint (degrees) and the scale it is tried
    /// at (arcseconds per pixel).
    double field_distance = 0.0;
    double field_scale = 0.0;
    /// With fitting: the pairs of image and catalogue stars of the match.
    std::size_t matched = 0;
};

/// When the blind solver (starbench/blind_solver.h) is asked.
enum class BlindSolveMode {
    /// Never: without a centre the run fails with no_hint.
    off,
    /// When the hint has no centre, and when the search around the hint's centre found no match
    /// or no catalogue coverage within the search radius.
    when_needed,
    /// First, whatever the hint: its centre and scale are only used to narrow the fields the
    /// blind solver considers. Without a position from it, the search around the hint follows.
    always,
};

/// The identifier of a mode, such as "when_needed".
[[nodiscard]] std::string_view blind_solve_mode_identifier(BlindSolveMode mode) noexcept;

/// The mode with an identifier; nothing for an unknown one.
[[nodiscard]] std::optional<BlindSolveMode> blind_solve_mode_from(std::string_view identifier);

/// The bounds of a run.
struct PlateSolveLimits {
    /// How far from the hint's centre the image's centre may lie, in degrees: trial centres lie
    /// on rings around the hint up to this distance. From 0 to 90; 0 tries the hint alone.
    double search_radius = 2.0;
    /// The longest the search may take; zero for no limit. Finding the stars of the image and a
    /// catalogue query that is under way are not interrupted by it; the search stops before the
    /// next trial field. Once a solution is found, the last fit (step 6 above) stops before its
    /// next round with what its rounds so far gave, if anything, and the solution is kept.
    std::chrono::steady_clock::duration time_budget = std::chrono::seconds(120);
    /// The clock the budget is measured with; empty for std::chrono::steady_clock::now. Tests
    /// give one of their own.
    std::function<std::chrono::steady_clock::time_point()> clock;
    /// Stops the run when another thread sets it; may be null.
    const std::atomic<bool>* cancel = nullptr;
    /// Receives a line about what the solver does (from the thread that runs it); may be empty.
    std::function<void(std::string_view message)> progress;
    /// Receives the figures (from the thread that runs it): when a stage begins, as the
    /// catalogue reports, and for each trial field; may be empty.
    std::function<void(const PlateSolveProgress& figures)> figures;
    /// Most threads for finding the stars; 0 for one per processor core. The result does not
    /// depend on it.
    unsigned thread_limit = 0;
    /// When the blind solver is asked (see the top). Off unless the caller asks for it.
    BlindSolveMode blind = BlindSolveMode::off;
    /// The blind solver; empty for skyshot_blind_solve. Tests give one of their own.
    BlindSolver blind_solver;
    /// The longest the blind solver may search, within the time budget.
    std::chrono::milliseconds blind_deadline{30000};
};

/// How the solution is found and fitted.
struct PlateSolveOptions {
    /// The order of the SIP distortion polynomials, from 2 to 5, or 0 (and 1) for none: the
    /// gnomonic projection with its linear transformation alone. A lower order is used when too
    /// few stars are paired for the terms (at least three pairs per term of each polynomial).
    int distortion_order = 2;
    /// The brightest stars of the image that form the triangles, from 8 to 60; the catalogue
    /// gives twice as many from the trial field.
    std::size_t pattern_stars = 25;
    /// The catalogue stars in a field that verify and fit a solution, from 20 to 5000; the image
    /// gives up to twice as many of its brightest.
    std::size_t reference_stars = 300;
    /// The faintest catalogue star asked for (G); none to choose it from the area of the field
    /// and the number of reference stars wanted.
    std::optional<double> magnitude_limit;
    /// The epoch of the observation (Julian year) for the proper motions; none to take it from
    /// the image (observation_epoch), else the catalogue's epoch.
    std::optional<double> epoch;
    /// Which spots count as stars, as StarDetectionOptions.
    double faintest = 5.0;
    double largest = 16.0;
};

/// One star of the image paired with its catalogue star.
struct PlateMatch {
    /// The star as measure_stars found it (position in pixels, flux, size).
    MeasuredStar image_star;
    /// The catalogue star at the epoch of the observation.
    CatalogueStar catalogue_star;
    /// The distance between the star's position and its catalogue position through the solution,
    /// in pixels and in arcseconds. If the catalogue position cannot be projected back into
    /// pixels, residual_pixels is NaN and the pair is left out of both RMS values.
    double residual_pixels = 0.0;
    double residual_arcsec = 0.0;
};

/// The catalogue stars of the last fit of a solution (see the top of plate_solver.cpp): the
/// search's answer, or a deeper one from the stored sky tiles alone.
struct PlateFitStars {
    /// The magnitude (G) down to which every catalogue star of the field was offered to the last
    /// fit, and the one down to which the search's answer went.
    double depth = 0.0;
    double search_depth = 0.0;
    /// The deeper answer from what is stored (the local catalogue, the cache) was taken.
    bool deepened = false;
    /// The sky tiles of the answer taken from the local catalogue, the cache and the archive (all
    /// 0 for a catalogue without tiles, such as one in memory).
    std::size_t local_tiles = 0;
    std::size_t cached_tiles = 0;
    std::size_t fetched_tiles = 0;
};

/// Where the stars of the last fit came from, in words: "the local catalogue", "the cache", "the
/// online services", or two or three of them joined ("the local catalogue and the cache"); "the
/// catalogue" for one without tiles.
[[nodiscard]] std::string plate_fit_source_text(const PlateFitStars& stars);

/// A found solution and what it says about the image.
struct PlateSolution {
    /// The solution, with the reference pixel at the image's centre.
    WorldCoordinates coordinates;
    /// The pairs the solution was fitted to (outliers left out), brightest catalogue star first.
    std::vector<PlateMatch> matches;
    /// The root mean square of the residuals of the pairs.
    double rms_pixels = 0.0;
    double rms_arcsec = 0.0;
    /// The order of the SIP polynomials fitted (0 for none).
    int distortion_order = 0;
    /// How deep the catalogue stars of the last fit went and where they came from.
    PlateFitStars fit_stars;
    /// What the solution says, as WorldCoordinates gives it.
    double pixel_scale = 0.0;
    double rotation = 0.0;
    bool mirrored = false;
    SkyPosition centre;
    /// The width and height of the field in degrees (the pixel scale times the image's size) and
    /// the distance from the centre to the farthest corner.
    double field_width = 0.0;
    double field_height = 0.0;
    double field_radius = 0.0;
    /// How far the hint was off: the distance from its centre to the solution's centre in
    /// degrees (NaN when the hint had no centre and the blind solver gave it), and the solved
    /// scale over the hint's scale (NaN without one).
    double hint_offset = 0.0;
    double hint_scale_ratio = 0.0;
    /// The epoch of the catalogue positions (Julian year).
    double epoch = 0.0;
};

/// How a run ended.
enum class PlateSolveStatus {
    solved,
    /// The hint has no centre.
    no_hint,
    /// Too few stars were found in the image.
    too_few_stars,
    /// The catalogue could not give the stars of the field at the hint (its message follows).
    no_catalogue,
    /// No trial field within the search radius gave a match.
    no_match,
    cancelled,
    /// The time budget was used up before a match was found.
    out_of_time,
};

/// The identifier of a status, such as "no_match".
[[nodiscard]] std::string_view plate_solve_status_identifier(PlateSolveStatus status) noexcept;

/// The fewest stars the image must have for a solution: the pairs that a fit without distortion
/// needs, three for each of its three terms.
inline constexpr std::size_t least_plate_stars = 9;

/// The outcome of a run.
struct PlateSolveResult {
    PlateSolveStatus status = PlateSolveStatus::no_match;
    /// Why the run failed, for the user (English, one or two sentences); a summary when solved.
    std::string message;
    /// The solution, when one was found.
    std::optional<PlateSolution> solution;
    /// Stars found in the image, trial fields tried and catalogue queries made.
    std::size_t detected_stars = 0;
    std::size_t fields_tried = 0;
    std::size_t catalogue_queries = 0;
    /// When the blind solver found a position: that position, around which the field was solved.
    std::optional<BlindPosition> blind;
    /// When the blind solver was asked and gave no position: why, for the user; empty
    /// otherwise.
    std::string blind_problem;

    [[nodiscard]] bool solved() const noexcept { return status == PlateSolveStatus::solved; }
};

/// Solves an image: finds its stars (measure_stars, on the brightness of a colour image, linear
/// or stretched alike), then searches as described at the top of this file. The epoch is
/// options.epoch, else observation_epoch of the image's metadata. Throws ParameterError for
/// options or limits outside their ranges; every other outcome is a result.
[[nodiscard]] PlateSolveResult solve_plate(const Image& image, const PlateSolveHint& hint,
                                           const StarCatalogue& catalogue,
                                           const PlateSolveLimits& limits = {},
                                           const PlateSolveOptions& options = {});

/// Solves from stars already found in an image of the measurement's size (the epoch is
/// options.epoch, else the catalogue's).
[[nodiscard]] PlateSolveResult solve_plate(const StarMeasurement& stars, const PlateSolveHint& hint,
                                           const StarCatalogue& catalogue,
                                           const PlateSolveLimits& limits = {},
                                           const PlateSolveOptions& options = {});

/// Writes the solution into the metadata (write_world_coordinates): every world coordinate
/// keyword there was is replaced, so an earlier solution is gone. Other keywords stay.
void apply_plate_solution(ImageMetadata& metadata, const PlateSolution& solution);

} // namespace starbench
