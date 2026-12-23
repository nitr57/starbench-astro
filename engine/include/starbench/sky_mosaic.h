// SPDX-License-Identifier: GPL-3.0-or-later

// Mosaics of plate-solved images, the fields: the sky grid they are put onto, the reprojection
// of one field onto it, and the join of the fields on one grid into one image. Two processes
// use them: "Reproject to Sky Grid" (sky_grid_identifier) resamples the image it acts on onto
// the sky grid of the chosen fields, keeping only its own bounding box there, and "Join Fields"
// (join_fields_identifier) makes one image of fields on one grid by a weighted mean.
// docs/processes/sky_grid_reprojection.md and docs/processes/field_join.md describe the methods and
// their sources.
//
// The sky grid. A grid is a gnomonic (TAN) projection without distortion: its tangent point
// (centre), its pixel scale and its rotation (the position angle of its up direction, degrees
// east of north), never mirrored, with east to the left when north is up. Its pixel (i, j)
// spans i to i + 1 and j to j + 1 in the coordinates of starbench/world_coordinates.h, so that
// the tangent point lies at the corner (0, 0): the solution of the grid has its reference pixel
// there. A field on the grid keeps only its bounding box, the whole pixels of the grid that its
// data touch, from (left, top) on: its solution is the grid's moved by the box, with the
// reference pixel at (-left, -top), whole numbers. So the boxes of all fields of one grid differ
// by whole pixels, a crop keeps a field on its grid (it moves the reference pixel by whole
// pixels), and the box of an image on the grid follows from its solution alone.
//
// The record. Besides the solution, the header of a field on a grid holds the grid itself in
// the keywords SKYGRIDA, SKYGRIDD, SKYGRIDS and SKYGRIDR (centre, scale, rotation), which no
// geometric process changes: an image lies on its recorded grid while its solution is the
// grid's moved by whole pixels (sky_grid_placement). Rotate, Resample or a new plate solution
// take it off its grid, which the join then refuses with what to do.

#pragma once

#include <starbench/image.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// The identifiers and the labels of the processes, and the parameter of both that names the
/// fields (TextParameter::names_images, one name per line).
inline constexpr std::string_view sky_grid_identifier = "sky_grid_reprojection";
inline constexpr std::string_view sky_grid_label = "Reproject to Sky Grid";
inline constexpr std::string_view join_fields_identifier = "field_join";
inline constexpr std::string_view join_fields_label = "Join Fields";
inline constexpr std::string_view fields_parameter = "fields";

/// The keywords of the record of the grid: its centre (right ascension and declination,
/// degrees), its scale (arcseconds per pixel) and its rotation (degrees).
inline constexpr std::string_view sky_grid_ra_keyword = "SKYGRIDA";
inline constexpr std::string_view sky_grid_dec_keyword = "SKYGRIDD";
inline constexpr std::string_view sky_grid_scale_keyword = "SKYGRIDS";
inline constexpr std::string_view sky_grid_rotation_keyword = "SKYGRIDR";

/// The extent above which the tangent projection is said to stretch the pixels too much at the
/// edges: degrees from the centre of the grid to its farthest corner (about ten degrees across).
inline constexpr double sky_grid_extent_warning = 5.0;

/// The names in a list of fields (TextParameter::names_images): one per line, without the spaces
/// around them, without empty lines, each once in the order of its first line.
[[nodiscard]] std::vector<std::string> field_names(std::string_view text);

/// The text of a list of names, one per line.
[[nodiscard]] std::string field_names_text(std::span<const std::string> names);

/// A sky grid: the gnomonic projection with its tangent point at the corner (0, 0) of the grid's
/// pixels.
struct SkyGrid {
    /// The tangent point (ICRS, degrees).
    SkyPosition centre;
    /// Arcseconds per pixel.
    double scale = 1.0;
    /// The position angle of the grid's up direction, degrees east of north, 0 to 360.
    double rotation = 0.0;

    /// Whether the values can be used: finite, a declination within -90 to 90 degrees, a scale
    /// above 0.
    [[nodiscard]] bool valid() const noexcept;

    /// The solution of the grid itself: reference pixel (0, 0), no distortion, not mirrored.
    [[nodiscard]] WorldCoordinates solution() const;

    /// Whether two grids are the same, within rounding of the values as a header stores them
    /// (a billionth of a degree, of the scale).
    [[nodiscard]] bool same_as(const SkyGrid& other) const noexcept;

    friend bool operator==(const SkyGrid&, const SkyGrid&) = default;
};

/// A rectangle of whole pixels of a grid; left and top may be below 0.
struct GridBox {
    std::int64_t left = 0;
    std::int64_t top = 0;
    std::size_t width = 0;
    std::size_t height = 0;

    [[nodiscard]] std::int64_t right() const noexcept {
        return left + static_cast<std::int64_t>(width);
    }
    [[nodiscard]] std::int64_t bottom() const noexcept {
        return top + static_cast<std::int64_t>(height);
    }
    [[nodiscard]] bool empty() const noexcept { return width == 0 || height == 0; }

    friend bool operator==(const GridBox&, const GridBox&) = default;
};

/// The smallest box that holds both; the other one where one is empty.
[[nodiscard]] GridBox united(const GridBox& a, const GridBox& b) noexcept;

/// The common part of two boxes; empty (width or height 0) where they do not meet.
[[nodiscard]] GridBox intersected(const GridBox& a, const GridBox& b) noexcept;

/// The solution of a field whose pixels are the box of the grid.
[[nodiscard]] WorldCoordinates box_solution(const SkyGrid& grid, const GridBox& box);

/// The grid that a header records (SKYGRIDA, SKYGRIDD, SKYGRIDS, SKYGRIDR); nothing when it has
/// none or one that is not valid.
[[nodiscard]] std::optional<SkyGrid> recorded_sky_grid(const ImageMetadata& metadata);

/// Where an image of width x height pixels lies on the grid its header records.
struct GridPlacement {
    SkyGrid grid;
    GridBox box;
};

/// The grid an image's header records and the image's box on it, when the image lies on that
/// grid: its solution is the grid's moved by whole pixels (rounding of a header aside). Nothing
/// otherwise (no record, no solution, or a solution changed since).
[[nodiscard]] std::optional<GridPlacement>
sky_grid_placement(const ImageMetadata& metadata, std::size_t width, std::size_t height);

/// Writes the solution of the box of the grid (write_world_coordinates) and the record of the
/// grid into the header, in place of what it held.
void write_sky_grid(ImageMetadata& metadata, const SkyGrid& grid, const GridBox& box);

/// A field as a grid sees it: its name for messages, its solution and its size.
struct FieldOutline {
    std::string name;
    WorldCoordinates solution;
    std::size_t width = 0;
    std::size_t height = 0;
    /// The grid the field lies on already (sky_grid_placement), if it does.
    std::optional<GridPlacement> placement;
};

/// The outline of a field from its header: throws ProcessError, naming the field and saying how
/// to solve it, when the header holds no solution Starbench can use.
[[nodiscard]] FieldOutline field_outline(std::string_view name, const ImageMetadata& metadata,
                                         std::size_t width, std::size_t height);

/// A small correction of where a field lands on a grid, as the refinement of the placement from
/// the stars of the overlaps finds it (starbench/field_placement.h): what the field's solution
/// puts at the place (x, y) of the grid goes to (x, y) + displacement(x, y), in pixels of the
/// grid. Along each axis the displacement is t0 + t1 u + t2 w + t3 u^2 + t4 u w + t5 w^2 of the
/// position in the box (u and w from -1 at its left or top edge to +1 at its right or bottom
/// edge, as field_background takes them), the box being the field's box on the grid by its
/// solution alone (field_box without a correction), which also names the field in a
/// solution.
struct PlacementCorrection {
    std::string name;
    GridBox box;
    std::array<double, 6> x{};
    std::array<double, 6> y{};

    /// The displacement at the place (x, y) of the grid (pixel coordinates of the grid, the
    /// centre of pixel i at i + 0.5).
    [[nodiscard]] PixelPosition displacement(double grid_x, double grid_y) const noexcept;
    /// Whether every term is 0.
    [[nodiscard]] bool none() const noexcept;

    friend bool operator==(const PlacementCorrection&, const PlacementCorrection&) = default;
};

/// The box of the grid that a field's data touch: the field's edges, followed every few pixels
/// and at the corners into the grid (and moved by the correction, if one is given), rounded out
/// to whole pixels. A field on the grid already gives its own box. Throws ProcessError, naming
/// the field, where its edges do not reach the grid (90 degrees or more from its centre) or the
/// box would be larger than a million pixels on a side.
[[nodiscard]] GridBox field_box(const SkyGrid& grid, const FieldOutline& field,
                                const PlacementCorrection* correction = nullptr);

/// How the automatic grid is turned.
enum class GridOrientation {
    /// North up, east left.
    north_up,
    /// The rotation at which the box of all fields has the smallest area.
    smallest_area,
};

/// The grid of a set of fields and what was found while planning it.
struct GridPlan {
    SkyGrid grid;
    /// The boxes of the fields on the grid, in their order, and the box of all of them.
    std::vector<GridBox> boxes;
    GridBox canvas;
    /// The name of a field whose grid was taken because it lies on it already; empty when the
    /// grid was computed.
    std::string adopted_from;
    /// Sentences a user should not miss: a field that overlaps none of the others, a grid wider
    /// than the projection holds well, a mirrored field, fields of different scales.
    std::vector<std::string> cautions;
};

/// The automatic grid of the fields (at least one): the grid of a field that lies on one already,
/// so that fields added to a mosaic come onto the grid of those reprojected before (fields on
/// different grids are refused with ProcessError, naming them); otherwise the tangent point at
/// the mean direction of the fields' centres, the finest scale among the fields (at their
/// reference pixels), and the rotation the orientation chooses.
[[nodiscard]] GridPlan plan_sky_grid(std::span<const FieldOutline> fields,
                                     GridOrientation orientation);

/// The boxes, canvas and cautions of a given grid for the fields (the plan without choosing the
/// grid).
[[nodiscard]] GridPlan plan_on_grid(std::span<const FieldOutline> fields, const SkyGrid& grid);

/// How reproject_to_sky_grid resamples.
struct ReprojectionOptions {
    /// The interpolation and the limit of its ringing (ResamplingOptions in
    /// starbench/registration.h): Lanczos-3 with the ringing limit 0.3 by default.
    Interpolation interpolation = Interpolation::lanczos3;
    double ringing_limit = 0.3;
    /// The box of the result; the field's own box (field_box) without one.
    std::optional<GridBox> box;
    /// The value of pixels without data: NaN (the program's mark for no data), or 0 for a mask.
    bool zero_without_data = false;
    /// The correction of the field's placement, if any: the map from the grid into the field
    /// takes it in, so that the field is resampled once. Without a box, the box is the field's
    /// own with the correction. Not for a field that lies on the grid already, which is refused.
    std::optional<PlacementCorrection> correction;
};

/// The pixels of a field resampled onto the box of the grid: each pixel centre of the box goes to
/// the sky by the grid's solution and from there into the field by its own solution (with its
/// distortion), exactly on a lattice of 16 pixels of the box and bilinearly between, and the
/// field is interpolated there, the kernel widened where the grid is coarser than the field.
/// Samples are surface brightness: a flat field stays flat whatever the scales, and the sum over
/// an area grows with the square of the ratio of the field's scale to the grid's. Pixels whose
/// source lies outside the field are without data. A field that lies on the grid already is
/// copied into the box, not resampled. The header is the field's with the solution of the box,
/// the record of the grid, the pixel size keywords scaled with the pixels and HISTORY entries;
/// cautions (a mirrored field) go to the context. The same with any number of threads. Throws
/// ProcessError for a field without a solution, ParameterError for options out of range, and
/// ProcessCancelled.
[[nodiscard]] Image reproject_to_sky_grid(const Image& field, std::string_view name,
                                          const SkyGrid& grid, const ReprojectionOptions& options,
                                          const ExecutionContext& context = {});

/// A field to join: its samples and header.
struct FieldImage {
    std::string name;
    std::shared_ptr<const Image> image;
    /// The header; the image's own where null.
    std::shared_ptr<const ImageMetadata> header;
};

/// Where one field ends and the next begins.
enum class JoinSeam {
    /// The feathered mean: every field counts wherever it has data, its weight rising from the
    /// edge of its data over the feather.
    feathered_mean,
    /// A seam line: in every overlap a line through the places where the fields agree and no star
    /// lies, chosen so that every pixel away from it comes from one field alone, with a narrow
    /// band across it (seam_band) where the two are mixed by their noise weights.
    seam_line,
};

/// The width in pixels of the grid of the band across a seam line in which the fields on either
/// side are mixed (by a smooth step, each field's share 1/2 on the line): wider than the
/// correlation length of resampled noise (Lanczos-3 correlates neighbours over two to three
/// pixels), so that the change from one field's noise to the other's shows no edge, and
/// narrower than most gaps between the stars that the line passes, so that as a rule none of them
/// falls into it; where stars are crowded some do.
inline constexpr double seam_band = 8.0;

/// How much farther inside its data one field may be than the other where a seam line runs, in
/// pixels of the grid. In the middle of an overlap both are equally far from the edges of their
/// data; between two fields side by side one distance grows as the other falls, so a line may leave
/// the middle by half of this, 64 pixels, to either side. Room enough to pass round bright stars
/// and their halos.
inline constexpr double seam_reach = 128.0;

/// How join_fields weighs the fields.
struct JoinOptions {
    /// The feathered mean (the default) or a seam line.
    JoinSeam seam = JoinSeam::feathered_mean;
    /// The width of the feather in pixels of the grid: a field's weight rises from the edge of
    /// its data over this distance by a smooth step, 3 t^2 - 2 t^3 of t = distance / feather.
    /// 0 gives every pixel with data the full weight. Unused with a seam line.
    double feather = 200.0;
    /// Whether each field's weight is also the inverse of the variance of its noise, per channel.
    bool noise_weights = true;
    /// Whether the coverage map and the field index map are made too.
    bool maps = false;
    /// The most bytes the join may take besides the fields; 0 for half of the computer's memory
    /// (starbench/history.h, physical_memory).
    std::size_t memory_limit = 0;
};

/// What join_fields found about one field.
struct JoinedField {
    std::string name;
    GridBox box;
    /// The noise of each channel (multiscale estimate of the field's own pixels), and the
    /// weight it gives the field (inverse variance, the largest among the fields 1; 1 without
    /// noise weights).
    std::vector<double> noise;
    std::vector<double> weight;
    /// The share of the result's pixels with data where this field has data.
    double share = 0.0;
};

/// An overlap of two fields.
struct FieldOverlap {
    std::size_t first = 0;
    std::size_t second = 0;
    /// Pixels where both have data.
    std::size_t pixels = 0;
    /// Per channel: the median of first minus second over the overlap, and that in units of the
    /// noise of the difference (the root of the sum of both variances).
    std::vector<double> difference;
    std::vector<double> step;
    /// Per channel the noise of the result over the overlap as the weights give it (the median
    /// over its pixels of sqrt(sum w_f^2 sigma_f^2) / sum w_f): below either field's where the
    /// mean mixes them, that of one field where a seam line leaves each pixel to one.
    std::vector<double> result_noise;
    /// With a seam line: the share of the overlap's pixels taken from one field alone (outside
    /// the band across the line), and the stars found in the overlap that lie in the band.
    double single_share = 0.0;
    std::size_t stars_in_band = 0;
};

/// What join_fields did.
struct JoinReport {
    SkyGrid grid;
    GridBox canvas;
    std::vector<JoinedField> fields;
    std::vector<FieldOverlap> overlaps;
    /// Pixels of the result with data.
    std::size_t covered = 0;
    double feather = 0.0;
    bool noise_weights = true;
    JoinSeam seam = JoinSeam::feathered_mean;
    /// With a seam line: the stars found in all overlaps, and those of them the band crosses.
    std::size_t seam_stars = 0;
    std::size_t seam_stars_in_band = 0;
};

/// The joined image and, if asked for, the maps.
struct JoinedFields {
    Image mosaic;
    /// Per pixel the number of fields with data there; and the number (1 for the first) of the
    /// field with the largest weight there, 0 where none has data. Empty without maps.
    Image coverage;
    Image field_index;
    JoinReport report;
};

/// The bytes a join of fields on the canvas with the channels takes besides the fields: the
/// result, the maps and the sums of one strip of rows; with a seam line also the map of which
/// field each pixel comes from and the order in which the lines are found.
[[nodiscard]] std::size_t join_memory(const GridBox& canvas, std::size_t channels, bool maps,
                                      double feather, JoinSeam seam = JoinSeam::feathered_mean);

/// Why the fields cannot be joined, for the user; empty if they can: fewer than one field, a
/// field that is not on a sky grid, fields on different grids, fields with different numbers of
/// channels. Only their headers and sizes are read.
[[nodiscard]] std::string join_fields_problem(std::span<const FieldImage> fields);

/// Joins the fields, which lie on one grid, into one image of the box of all of them: per pixel
/// and channel the mean of the fields with data there, weighted by the feather and the noise
/// (JoinOptions); without data where no field has any. Linear in the samples and flux-keeping:
/// fields that agree give their common value. The work goes in strips of rows, so that it holds
/// the result and one strip's sums besides the fields. The header is result_metadata's of the
/// fields' headers with the solution of the canvas, the record of the grid and HISTORY entries
/// naming the fields. The same with any number of threads. Throws ProcessError with the message
/// of join_fields_problem, or when the join would take more memory than the limit (with the
/// figures), and ProcessCancelled.
[[nodiscard]] JoinedFields join_fields(std::span<const FieldImage> fields,
                                       const JoinOptions& options,
                                       const ExecutionContext& context = {});

/// The sentences of the report for a log: per field its box, weight and share, per overlap its
/// step in units of the noise.
[[nodiscard]] std::vector<std::string> join_report_lines(const JoinReport& report);

/// The options of Join Fields' parameters.
[[nodiscard]] JoinOptions join_options(const ParameterSet& parameters);

/// A new image from the fields that the parameters of Join Fields name, read through the
/// context (ExecutionContext::images and headers): join_fields of them. The report goes to the
/// context's messages. Throws as join_fields, and ProcessError where the parameters name no
/// field or the context cannot give one.
[[nodiscard]] JoinedFields join_named_fields(const ParameterSet& parameters,
                                             const ExecutionContext& context);

} // namespace starbench
