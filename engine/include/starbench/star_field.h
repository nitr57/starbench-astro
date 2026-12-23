// SPDX-License-Identifier: GPL-3.0-or-later

// What the stars of one image tell about the image and the optics: figures of their sizes and
// shapes (median, mean and spread of FWHM, eccentricity, axis ratio, half flux diameter), maps of
// FWHM and eccentricity over the field, figures per zone, and an evaluation that tells a tilted
// sensor from field curvature, from a wrong spacing of a flattener or corrector and from
// tracking, with the figures it rests on and in plain words. Also the mosaic of crops from a
// grid over the image that shows the stars of the corners, the edges and the centre side by
// side. Nothing here changes the image.
//
// The stars are those of measure_stars (starbench/star_measurement.h).
// docs/procedures/star_measurement.md gives the definitions, the stars left out, the fits and their
// limits. Every result is computed in a fixed order from the measurement, so it does not depend on
// the number of threads.

#pragma once

#include <starbench/credit.h>
#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/star_measurement.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace starbench {

/// Whether a measured star counts for the figures of the field, or why not.
enum class StarUse {
    used,
    /// Flat-topped: its size and shape come from its wings only.
    saturated,
    /// Its signal to noise ratio is below 10: its shape is mostly noise.
    faint,
    /// Another star lies within 2 x the larger FWHM (MeasuredStar::crowded).
    crowded,
    /// Its centre lies at the edge of the image (MeasuredStar::edge).
    edge,
    /// The profile leaves much more than the noise explains: a blend the detection took for one
    /// star, a star on a nebula's structure, or a part of an extended object.
    poor_fit,
};

/// A quantity over the stars used: NaN where there are none.
struct StarSpread {
    std::size_t count = 0;
    double median = 0.0;
    double mean = 0.0;
    /// 1.4826 x the median absolute deviation from the median: the standard deviation for
    /// normally distributed values, little changed by outliers.
    double deviation = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
};

/// The figures of the stars of an image.
struct StarFieldSummary {
    /// Spots found: the stars fitted and the spots rejected (hot pixels, cosmic ray hits, fits
    /// that failed).
    std::size_t found = 0;
    std::size_t fitted = 0;
    std::size_t rejected = 0;
    /// The stars used (the figures are taken over those of them that are no extra, see
    /// summarise_star_field), and those left out by reason.
    std::size_t used = 0;
    std::size_t saturated = 0;
    std::size_t faint = 0;
    std::size_t crowded = 0;
    std::size_t edge = 0;
    std::size_t poor_fit = 0;
    /// FWHM (geometric mean of the axes) and along the longest axis, in pixels.
    StarSpread fwhm;
    StarSpread fwhm_major;
    StarSpread eccentricity;
    /// The shortest over the longest axis: 1 for round stars.
    StarSpread axis_ratio;
    StarSpread hfd;
    /// The Moffat exponent (NaN for a Gaussian profile).
    StarSpread beta;
    StarSpread residual;
    /// As StarMeasurement has them.
    double background = 0.0;
    double noise = 0.0;
    /// For each star of the measurement, in its order, whether it is used.
    std::vector<StarUse> uses;
};

/// Sorts the stars into used and left out, and takes the figures over the used ones. A star is
/// left out for the first reason that applies, in the order of StarUse. A poor fit is one whose
/// residual, after the share the noise explains (1 / signal to noise) is taken off in
/// quadrature, is above 0.05 and above 3 x the median of that of the other stars. Stars fitted
/// besides a sample (MeasuredStar::extra) are sorted as the others, so that frame_star_weight
/// takes them, but the figures and that median are those of the sample, unless no star of the
/// sample is used (for that median: unless none is left before the poor fits). The figures of
/// the field below (zone_figures, field_map, evaluate_star_field) take the same stars as the
/// summary's figures: the stars used, without the extra ones unless no star of the sample is
/// used.
[[nodiscard]] StarFieldSummary summarise_star_field(const StarMeasurement& measurement);

/// A figure for comparing frames of one target taken with one instrument, by which the better
/// ones can be kept and weighted: (S / (noise x FWHM))^2, with S the median flux of the
/// brightest used stars (up to 20), the noise of one pixel and the median FWHM. The signal to
/// noise ratio of a faint star in a frame limited by the sky's noise grows as its light over the
/// noise and the width it is spread over, and a weight as its square; clouds lower S, haze and a
/// bright sky raise the noise, poor seeing and focus widen the stars. Only ratios between frames
/// mean something. NaN without used stars or without noise.
[[nodiscard]] double frame_star_weight(const StarMeasurement& measurement,
                                       const StarFieldSummary& summary);

/// A rectangle of the image, in pixels from the top left corner.
struct FieldZone {
    double left = 0.0;
    double top = 0.0;
    double width = 0.0;
    double height = 0.0;

    friend bool operator==(const FieldZone&, const FieldZone&) = default;
};

/// The zones of a grid of grid x grid equal parts over an image, row by row from the top left.
[[nodiscard]] std::vector<FieldZone> grid_zones(std::size_t width, std::size_t height,
                                                std::size_t grid);

/// The squares of a mosaic: grid x grid crops of crop pixels (at most the image's shorter side),
/// evenly spaced so that the first and last touch the edges, row by row from the top left. A grid
/// of 3 gives the corners, the middles of the edges and the centre.
[[nodiscard]] std::vector<FieldZone> mosaic_crops(std::size_t width, std::size_t height,
                                                  std::size_t grid, std::size_t crop_size);

/// The stars used inside a zone (as summarise_star_field takes them for its figures) and their
/// medians; NaN without stars.
struct ZoneFigures {
    FieldZone zone;
    std::size_t stars = 0;
    double fwhm = 0.0;
    double eccentricity = 0.0;
    double hfd = 0.0;
};

[[nodiscard]] std::vector<ZoneFigures> zone_figures(const StarMeasurement& measurement,
                                                    std::span<const StarUse> uses,
                                                    std::span<const FieldZone> zones);

/// What a map shows.
enum class FieldQuantity { fwhm, eccentricity };

/// A map of a quantity over the image: values at the centres of columns x rows cells that cover
/// it, row by row from the top left. Each value is the median of the nearest used stars (as
/// summarise_star_field takes them for its figures). It takes 9 to 60 stars, more where there
/// are more stars, or all of them if there are fewer than 9. Empty with fewer than 5 stars.
struct FieldMap {
    std::size_t columns = 0;
    std::size_t rows = 0;
    std::vector<double> values;
    double minimum = 0.0;
    double maximum = 0.0;
    /// The number of stars each value is the median of.
    std::size_t neighbours = 0;
    /// The scatter a value has from the measurement alone: the standard error of the median of
    /// neighbours values, sqrt(pi / 2) = 1.2533 times the spread of the stars used about the
    /// map (1.4826 times the MAD of their differences from value_at at their places, which the
    /// field's own changes do not widen) over sqrt(neighbours). A map whose range is a few times
    /// this shows the scatter of the stars, not the field. NaN for an empty map.
    double scatter = 0.0;
    /// The value at a point of the image (pixels from the top left), interpolated bilinearly
    /// between the cell centres and held at the outermost ones; NaN for an empty map.
    [[nodiscard]] double value_at(double x, double y, std::size_t width, std::size_t height) const;
};

/// cells is the number of cells along the longer side of the image (from 2 to 64); the shorter
/// side has as many as keep the cells about square.
[[nodiscard]] FieldMap field_map(const StarMeasurement& measurement, std::span<const StarUse> uses,
                                 FieldQuantity quantity, std::size_t cells = 16);

/// What the evaluation found worth saying.
enum class FieldFindingKind {
    /// FWHM grows from one side of the field to the other.
    tilt,
    /// FWHM grows from the centre towards the corners (or falls, with a negative size).
    curvature,
    /// FWHM is larger on two opposite sides than on the other two.
    two_sides,
    /// The stars of the whole field are stretched along one common direction.
    shared_elongation,
    /// Stars away from the centre are elongated along the radius.
    radial_elongation,
    /// Stars away from the centre are elongated across the radius.
    tangential_elongation,
};

enum class FindingStrength { slight, strong };

struct FieldFinding {
    FieldFindingKind kind = FieldFindingKind::tilt;
    FindingStrength strength = FindingStrength::slight;
    /// The size: for the FWHM findings in pixels, for the elongations the eccentricity of the
    /// elongation (shared, or at the corners).
    double size = 0.0;
    /// For the FWHM findings the size over the median FWHM, for the elongations the ellipticity
    /// (e as below).
    double share = 0.0;
    /// The direction in degrees from the x axis towards the y axis (clockwise as shown): where
    /// FWHM grows (tilt), the axis of the worse sides (two_sides), the shared elongation.
    double direction = 0.0;
};

/// The surface fitted to FWHM over the field and the pattern of the elongations.
///
/// Positions are taken from the centre of the image in units of half its diagonal, so that the
/// corners lie at distance 1. FWHM is fitted, robustly (Tukey's biweight), by
///
///     FWHM = c + gx x + gy y + k r^2 + s1 (x^2 - y^2) + s2 (2 x y),
///
/// a plane (tilt), a term that grows with the distance from the centre (curvature) and one that
/// grows on two opposite sides (two_sides). The elongation of each star as the vector
/// e (cos 2 angle, sin 2 angle) with e = (a^2 - b^2) / (a^2 + b^2) of its axes is fitted by a
/// shared part and a part that points along (or across) the radius and grows as r^2.
struct StarFieldEvaluation {
    /// The stars the fits use (the stars used, as summarise_star_field takes them for its
    /// figures), and whether they cover the field enough to judge: at least 20
    /// stars, and at least 3 in 7 of the 9 zones of a 3 x 3 grid. problem says why not.
    std::size_t stars = 0;
    bool judged = false;
    std::string problem;
    double median_fwhm = 0.0;
    /// The scatter of the stars' FWHM about the fitted surface (1.4826 MAD).
    double scatter = 0.0;
    /// The fitted FWHM at the centre and at the corners: top left, top right, bottom left,
    /// bottom right.
    double centre_fwhm = 0.0;
    std::array<double, 4> corner_fwhm{};
    /// The plane: its highest less its lowest corner, the standard error of that, and the direction
    /// in which FWHM grows.
    double tilt = 0.0;
    double tilt_error = 0.0;
    double tilt_direction = 0.0;
    /// The radial term: how much wider the stars are at the corners than at the centre, without
    /// the tilt and the difference of two sides, and its standard error.
    double curvature = 0.0;
    double curvature_error = 0.0;
    /// The term of two opposite sides: their difference to the other two at the corners'
    /// distance, its standard error and the axis of the worse sides.
    double two_sides = 0.0;
    double two_sides_error = 0.0;
    double two_sides_direction = 0.0;
    /// The shared elongation (e as above), its standard error and direction.
    double shared_elongation = 0.0;
    double shared_error = 0.0;
    double shared_direction = 0.0;
    /// The elongation along the radius at the corners (negative: across it), and its error.
    double radial_elongation = 0.0;
    double radial_error = 0.0;
    /// What is worth saying, strongest first; empty for a field without anything notable.
    std::vector<FieldFinding> findings;
    /// The findings in plain English sentences with their figures, or that nothing is notable,
    /// or the problem.
    std::string verdict;
};

/// The limits of the findings. A finding needs both: a size of at least the slight share (or
/// eccentricity) and at least 3 standard errors.
inline constexpr double field_slight_share = 0.10;
inline constexpr double field_strong_share = 0.20;
inline constexpr double field_slight_eccentricity = 0.40;
inline constexpr double field_strong_eccentricity = 0.55;

[[nodiscard]] StarFieldEvaluation evaluate_star_field(const StarMeasurement& measurement,
                                                      std::span<const StarUse> uses);

/// The credits of the evaluation (starbench/credit.h): the split of the elongations is an idea of
/// Seti Astro Suite Pro's analysis of the focal plane.
[[nodiscard]] std::vector<Credit> star_field_credits();

/// The eccentricity of a star whose e = (a^2 - b^2) / (a^2 + b^2) is given: sqrt(2e / (1 + e)).
[[nodiscard]] double eccentricity_of_ellipticity(double ellipticity) noexcept;

/// Everything about the stars of one image.
struct StarFieldOptions {
    StarDetectionOptions detection;
    /// The zones whose figures are given: grid x grid (from 2 to 9).
    std::size_t grid = 3;
};

struct StarFieldReport {
    StarMeasurement measurement;
    StarFieldSummary summary;
    std::vector<ZoneFigures> zones;
    StarFieldEvaluation evaluation;
};

/// Measures the stars and computes the summary, the zones of the grid and the evaluation.
/// Throws ParameterError for options outside their ranges and ProcessCancelled.
[[nodiscard]] StarFieldReport inspect_star_field(const Image& image,
                                                 const StarFieldOptions& options = {},
                                                 const ExecutionContext& context = {});

/// The pixel scale of an image in arcseconds per pixel and where it comes from: the astrometric
/// solution of the header ("plate solution"), else its acquisition keywords (the keywords, as
/// approximate_pointing names them). Nothing when the header gives neither.
struct ImagePixelScale {
    double arcsec_per_pixel = 0.0;
    std::string source;
};

[[nodiscard]] std::optional<ImagePixelScale> find_pixel_scale(const ImageMetadata& metadata);

/// A mosaic of crops.
struct MosaicOptions {
    /// grid x grid crops (from 2 to 9) of crop x crop pixels (from 16 to 4096, at most the
    /// shorter side of the image).
    std::size_t grid = 3;
    std::size_t crop_size = 256;
    /// Each crop magnified (each pixel shown as magnify x magnify) or reduced (the mean of
    /// reduce x reduce pixels); one of the two is 1, each from 1 to 8.
    std::size_t magnify = 1;
    std::size_t reduce = 1;
    /// Pixels between the crops, and their value.
    std::size_t separation = 4;
    float separator = 0.5F;
};

struct Mosaic {
    /// The image: one channel, or three (as display_channel_count shows the image), with the
    /// values the display shows (display_values), from 0 to 1.
    Image image;
    /// Where each crop lies in the image measured and at which pixel it starts in the mosaic.
    std::vector<FieldZone> crops;
    std::vector<std::array<std::size_t, 2>> places;
};

/// Makes the mosaic of an image with the display transfers (empty for none, or one per shown
/// channel). Throws ParameterError for options outside their ranges, std::invalid_argument for
/// transfers that do not fit the image, and ProcessCancelled.
[[nodiscard]] Mosaic make_mosaic(const Image& image, std::span<const DisplayTransfer> transfers,
                                 const MosaicOptions& options = {},
                                 const ExecutionContext& context = {});

} // namespace starbench
