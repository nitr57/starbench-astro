// SPDX-License-Identifier: GPL-3.0-or-later

// The matching of the fields of a mosaic that lie on one sky grid (starbench/sky_mosaic.h): one
// correction per field and channel, v' = gain * v + background(x, y), found by one joint solution
// over all overlaps, so that errors do not grow along a chain of fields. The process "Match
// Fields" (match_fields_identifier) applies it to each field as a history step of its own.
// docs/architecture.md, section "Mosaics", describes the method and its sources.
//
// Two solutions, one after the other, per channel. First the gains: the ratios of the fluxes of
// the stars in every overlap, measured at the same places of the grid in both fields, give for
// every pair of fields ln gain_a - ln gain_b; a weighted, iteratively reweighted least squares
// over all pairs, with a weak pull of every gain towards 1, solves them together. Then the
// backgrounds, with the gains: the clipped medians of the difference of the two fields in cells
// of every overlap, stars masked if gains are on, give background_a - background_b. A weighted,
// iteratively reweighted least squares over all cells solves a constant, a plane or a
// regularised second-degree surface per field. What an overlap cannot pin is held: a gain that
// the stars do not pin to 2 % stays 1, a slope along which a field's overlaps do not lie on both
// sides of its centre stays 0. The gauge: a reference field keeps its values (by default the
// field with the most overlaps), or the mean of all corrections is none; fields that hang
// together through no overlap are solved per group. Or the stars of the star catalogue tie the
// gains (catalogue_anchors): each field's measured starlight over what the catalogue spectra of
// its stars give is one more measurement of its gain, so that gains the overlaps cannot pin are
// found, and groups apart share one scale; the mean of the gains stays 1 and the backgrounds take
// the mean gauge.
//
// The solution is a list of every field's correction, by the field's box on the grid; a field is
// corrected by the entry of its own box (correct_field), so that the solution, written into the
// parameters (field_solution_text), corrects every field of the mosaic without reading the others
// again.

#pragma once

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

class StarCatalogue;

/// The identifier and the label of the process.
inline constexpr std::string_view match_fields_identifier = "field_match";
inline constexpr std::string_view match_fields_label = "Match Fields";

/// The figure below which the stars of a field's overlaps pin its gain: the standard error of
/// the logarithm of the gain, about 2 % of the gain. A gain pinned less well stays 1.
inline constexpr double gain_error_limit = 0.02;

/// The fewest stars a field's overlaps must give for its gain to be measured.
inline constexpr std::size_t gain_star_minimum = 5;

/// The background model of each field.
enum class FieldBackground {
    /// A constant: an offset only.
    constant,
    /// A plane: an offset and a slope along each axis of the grid.
    plane,
    /// A second-degree surface, held towards a plane by a weak penalty on its curvature.
    curved,
};

/// The fewest stars with a catalogue spectrum, measured in a field, that tie its gains to the
/// catalogue.
inline constexpr std::size_t anchor_star_minimum = 10;

/// The uncertainty of the catalogue's scale from one field to the next, as a fraction: added in
/// quadrature to each field's own error, it keeps the catalogue from outweighing well-measured
/// overlaps.
inline constexpr double anchor_floor = 0.01;

/// What the stars of the catalogue say about a field's brightness.
struct FieldAnchor {
    std::string name;
    /// Per channel the natural logarithm of the median, over the stars, of the light measured in
    /// the field over the light the star's catalogue spectrum gives through an ideal band (red,
    /// green or blue; for a field of one channel the sum of the three), and its standard error.
    /// The scale is common to all fields; only differences between fields count.
    std::vector<double> log_ratio;
    std::vector<double> error;
    /// The stars measured, and the catalogue stars with a spectrum in the field.
    std::size_t stars = 0;
    std::size_t catalogue_stars = 0;
};

/// The anchors of all fields, or why there are none.
struct CatalogueAnchors {
    std::vector<FieldAnchor> fields;
    std::optional<std::string> refusal;
};

/// Measures every field against the stars of the catalogue: the stars of its field with a
/// spectrum (Gaia's sampled spectra) through the star gathering and the photometry of the
/// spectrophotometric colour calibration (fit_colour_to_catalogue, with the camera not known),
/// so that the catalogue is asked as that calibration asks it. A refusal names the field and says
/// what to do: a catalogue that cannot give the stars (offline without the stars stored), a field
/// taken through a narrowband filter (its header's FILTER, or FILTER_R, FILTER_G and FILTER_B of
/// a combined image: the catalogue's broadband spectra say nothing about a line), a field without
/// an astrometric solution, or fewer than anchor_star_minimum stars measured. Throws
/// ProcessCancelled. The result is the same with any number of threads.
[[nodiscard]] CatalogueAnchors catalogue_anchors(std::span<const FieldImage> fields,
                                                 const StarCatalogue& catalogue,
                                                 const ExecutionContext& context = {});

/// How match_fields solves.
struct MatchOptions {
    /// Whether the gains are measured from the stars of the overlaps; false holds every gain at 1
    /// and matches the backgrounds only.
    bool gains = true;
    FieldBackground background = FieldBackground::plane;
    /// The field that keeps its values in its group: its name among the fields, or empty for the
    /// field with the most overlaps of each group. Unused with mean_gauge.
    std::string reference;
    /// Whether no field keeps its values: the mean of the logarithms of the measured gains of each
    /// group is 0 instead, and the backgrounds of a group take the common surface (constant, and
    /// the slopes and curvature every field of it has free) that gives the corrections, sampled
    /// on a 5 x 5 lattice of every box, the least sum of squares.
    bool mean_gauge = false;
    /// Whether the catalogue ties the gains: anchors then holds one entry per field, in their
    /// order (catalogue_anchors). The gains of all fields are solved together with the overlaps,
    /// each field's anchor one more measurement of its gain, and their mean logarithm is 0; the
    /// backgrounds take the mean gauge. Neither reference nor mean_gauge is used.
    bool catalogue = false;
    std::vector<FieldAnchor> anchors;
};

/// The correction of one channel of a field: v' = gain * v + background(u, w), with u and w the
/// position in the field's box, -1 at its left (top) edge and +1 at its right (bottom) edge:
/// background = b0 + b1 u + b2 w + b3 u^2 + b4 u w + b5 w^2.
struct ChannelCorrection {
    double gain = 1.0;
    std::array<double, 6> background{};

    friend bool operator==(const ChannelCorrection&, const ChannelCorrection&) = default;
};

/// The correction of one field: its name (for messages), its box on the grid and one correction
/// per channel.
struct FieldCorrection {
    std::string name;
    GridBox box;
    std::vector<ChannelCorrection> channels;

    friend bool operator==(const FieldCorrection&, const FieldCorrection&) = default;
};

/// The corrections of the fields of one mosaic on its grid.
struct FieldSolution {
    SkyGrid grid;
    std::vector<FieldCorrection> fields;

    /// The correction of the field with this box; null for none.
    [[nodiscard]] const FieldCorrection* find(const GridBox& box) const noexcept;

    friend bool operator==(const FieldSolution&, const FieldSolution&) = default;
};

/// The background of a channel at the centre of the grid pixel (x, y) of a field with the box:
/// (x + 0.5 - centre) / half width along each axis.
[[nodiscard]] double field_background(const ChannelCorrection& correction, const GridBox& box,
                                      std::int64_t x, std::int64_t y) noexcept;

/// A sample corrected: gain * v + background, rounded to float as the corrected field holds it;
/// NaN stays NaN.
[[nodiscard]] float corrected_sample(float value, double gain, double background) noexcept;

/// The solution as text, for a parameter (Match Fields' "given_solution"): a first line
/// "grid <ra> <dec> <scale> <rotation>", then one line per field "field <left> <top> <width>
/// <height> <channels>", per channel the gain and the six background terms, and the field's name
/// to the end of the line. Every number in its shortest form that reads back to the same double.
[[nodiscard]] std::string field_solution_text(const FieldSolution& solution);

/// The solution of such a text; nothing, with the problem (and the byte offset of the line where
/// it lies, if where is given), for a text that is not one.
[[nodiscard]] std::optional<FieldSolution>
parse_field_solution(std::string_view text, std::string& problem, std::size_t* where = nullptr);

/// The field corrected by the entry of its own box in the solution: each sample gain * v +
/// background, per channel. The header is the field's, with NOISEnn and MNOISEnn (the noise of
/// channel nn) multiplied by the channel's gain and a HISTORY line. Throws ProcessError, saying
/// what to do, when the field is not on the solution's grid, when the solution holds no field of
/// its box, or when the numbers of channels differ; ProcessCancelled. The same with any number
/// of threads.
[[nodiscard]] Image correct_field(const Image& field, const FieldSolution& solution,
                                  const ExecutionContext& context = {});

/// What match_fields found about one field.
struct MatchedField {
    std::string name;
    GridBox box;
    /// The number of its group of fields that hang together through overlaps, from 0.
    std::size_t group = 0;
    /// Whether it keeps its values (the reference of its group).
    bool reference = false;
    /// Per channel: the gain, the standard error of its logarithm (NaN where it was not
    /// measured), the stars that measured it, and whether it was held at 1 (with why: not
    /// pinned to 2 %, or too few stars).
    std::vector<double> gain;
    std::vector<double> gain_error;
    std::vector<std::size_t> stars;
    std::vector<bool> gain_held;
    /// Per channel the six background terms (ChannelCorrection::background).
    std::vector<std::array<double, 6>> background;
    /// Whether the slope along x (along y) and the curvature with it were held at 0: its
    /// overlaps do not lie on both sides of its centre along that axis.
    bool slope_x_held = false;
    bool slope_y_held = false;
    /// With FieldBackground::curved, whether the terms x^2, x y and y^2 (in this order) were held
    /// at 0: a slope they need is held, or the overlaps leave out the middle along that axis.
    std::array<bool, 3> curvature_held{};
    /// The noise of each channel before the correction (the multiscale estimate of its own
    /// pixels, as Join Fields measures it) and after it (times the gain).
    std::vector<double> noise;
    std::vector<double> corrected_noise;
    /// How badly it fits its neighbours after the solution: the median over its overlaps of their
    /// disagreement (MatchedOverlap::disagreement); 0 without overlaps.
    double misfit = 0.0;
    /// Whether it fits none of its neighbours: it has two overlaps or more and every one of them
    /// disagrees.
    bool fits_no_neighbour = false;
};

/// What match_fields found about one overlap of two fields.
struct MatchedOverlap {
    std::size_t first = 0;
    std::size_t second = 0;
    /// Pixels where both have data, and the cells of the background measurement.
    std::size_t pixels = 0;
    std::size_t cells = 0;
    /// The star pairs that measured the gains, and the root mean square of the distance of the
    /// two centres of a pair, in pixels of the grid (NaN without pairs).
    std::size_t stars = 0;
    double star_offset = 0.0;
    /// Per channel the step between the two fields in units of the noise of the difference, before
    /// and after the correction, as Join Fields reports it (the median of first minus second over
    /// the overlap, over the root of the sum of both variances).
    std::vector<double> step_before;
    std::vector<double> step_after;
    /// The root mean square of the cells' differences after the correction over their own
    /// uncertainty, robustly (1.4826 times the median absolute value, over all channels): about 1
    /// where the model fits, much more where the two fields disagree.
    double disagreement = 0.0;
    /// Whether it disagrees: its disagreement is more than 3 and more than 3 times the median of
    /// all overlaps.
    bool disagrees = false;
};

/// What match_fields did.
struct MatchReport {
    SkyGrid grid;
    FieldBackground background = FieldBackground::plane;
    bool gains = true;
    bool mean_gauge = false;
    /// Whether the catalogue tied the gains, and the anchors, one per field.
    bool catalogue = false;
    std::vector<FieldAnchor> anchors;
    std::vector<MatchedField> fields;
    std::vector<MatchedOverlap> overlaps;
    /// The groups of fields that hang together through overlaps, as indices into fields, the
    /// largest first.
    std::vector<std::vector<std::size_t>> groups;
    /// Sentences a user should not miss: groups apart, held gains, a field that fits no
    /// neighbour.
    std::vector<std::string> cautions;
};

/// The solution and the report.
struct FieldMatch {
    FieldSolution solution;
    MatchReport report;
};

/// Why the fields cannot be matched, for the user; empty if they can: fewer than two fields, a
/// field not on a sky grid, fields on different grids, of different numbers of channels, or two
/// with the same box. Only their headers and sizes are read.
[[nodiscard]] std::string match_fields_problem(std::span<const FieldImage> fields);

/// Solves the corrections of the fields, which lie on one grid, as the top of this file says.
/// The result is the same with any number of threads. Throws ProcessError with the message of
/// match_fields_problem, or naming a reference that is not among the fields, and
/// ProcessCancelled.
[[nodiscard]] FieldMatch match_fields(std::span<const FieldImage> fields,
                                      const MatchOptions& options,
                                      const ExecutionContext& context = {});

/// The sentences of the report for a log: the gauge, per field its gain with its error and
/// stars, its background and what was held, per overlap its steps before and after, its stars
/// and their offset, and whether it disagrees. The cautions are not among them.
[[nodiscard]] std::vector<std::string> match_report_lines(const MatchReport& report);

/// The line of one field's correction, for the log of a step that corrected it.
[[nodiscard]] std::string field_correction_line(const FieldCorrection& correction);

/// The options of Match Fields' parameters.
[[nodiscard]] MatchOptions match_options(const ParameterSet& parameters);

/// The fields that Match Fields' parameters name, read through the context (images and
/// headers). Throws ProcessError where the parameters name none or the context cannot give one.
[[nodiscard]] std::vector<FieldImage> named_field_images(const ParameterSet& parameters,
                                                         const ExecutionContext& context);

} // namespace starbench
