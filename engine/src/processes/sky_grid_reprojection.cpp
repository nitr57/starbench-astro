// SPDX-License-Identifier: GPL-3.0-or-later

// sky_grid_reprojection: puts a plate-solved image, a field of a mosaic, onto the sky grid of the
// chosen fields, keeping only its own box of the grid (starbench/sky_mosaic.h,
// reproject_to_sky_grid). docs/architecture.md, section "Mosaics", describes the method.
//
// The grid. Automatic: planned from the fields the parameter "fields" names (their headers, read
// through ExecutionContext::headers or the images; plan_sky_grid), or from the image alone when
// it names none; a field on a grid already gives its grid. Given: the centre, scale and rotation
// of the parameters. The process settles an automatic grid into a given one
// (ProcessDeclaration::settles_images), so that a history step and a process icon made of it
// put every image onto the same grid without reading the fields again. Settled on each field
// against the fields as they were before the first step, every field gets the same grid
// (ProcessDeclaration::applies_to_named_images).
//
// The placement. As solved: the field's solution alone. Refined: refine_placement
// (starbench/field_placement.h) solves the corrections of all named fields from the stars of
// their overlaps once (a cache keyed by the grid, the options and the identity of the fields
// serves every field of one Apply to All Fields), and settling writes all of them into the step
// as Recorded with their text, so that undo, a process icon and a replay need none of the other
// fields and each field is resampled once, the correction composed into its map to the grid.
// The refinement lives here rather than in a process of its own because a field already on the
// grid is never resampled again: a correction after the reprojection would resample every field
// twice. A field already on the grid keeps its place, is copied, and the others are placed
// against it.
//
// Masks and the selection of the image come onto the grid as its pixels do, with 0 where the
// field has no data (mask_parameters); the document gives them the image's header, which holds
// the solution (ProcessDeclaration::needs_solution).

#include "mosaic/solve_cache.h"
#include "process/credits.h"
#include "text/number_text.h"

#include <starbench/field_placement.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::processes {

namespace {

namespace options {
constexpr const char* solved = "solved";
constexpr const char* refined = "refined";
constexpr const char* recorded = "recorded";
constexpr const char* shift = "shift";
constexpr const char* affine = "affine";
constexpr const char* second_degree = "second_degree";
constexpr const char* mean = "mean";
constexpr const char* most_connected = "most_connected";
constexpr const char* both_axes = "both_axes";
constexpr const char* one_axis = "one_axis";
constexpr const char* automatic = "auto";
constexpr const char* given = "given";
constexpr const char* north_up = "north_up";
constexpr const char* smallest_area = "smallest_area";
constexpr const char* nan = "nan";
constexpr const char* zero = "zero";
} // namespace options

ProcessDeclaration sky_grid_reprojection_declaration() {
    ProcessDeclaration declaration;
    declaration.identifier = std::string(sky_grid_identifier);
    declaration.label = std::string(sky_grid_label);
    declaration.summary = "Resamples a plate-solved image onto the common sky grid of the fields "
                          "of a mosaic, keeping only the part of the grid it covers.";
    declaration.description =
        "The first step of a mosaic. The fields are the plate-solved images that make it up; "
        "this process puts one of them onto a sky grid that all of them share: a tangent "
        "projection with one centre, pixel scale and rotation. Each pixel of the grid takes the "
        "value of the field at the same place of the sky, found through both astrometric "
        "solutions, the field's distortion included, and interpolated with Lanczos-3 by default. "
        "The field keeps only its own box of the grid, so it stays about as large as it was; "
        "its new solution says where that box lies, and Join Fields puts the boxes together.\n"
        "\n"
        "Choose the fields among the open images (the image the process acts on may be one of "
        "them) and leave Grid at Automatic: the grid is then centred on the fields, has the "
        "finest pixel scale among them, and has north up, or the rotation at which the mosaic "
        "takes the smallest area. A field that lies on a grid already lends its grid, so that "
        "fields added later come onto it. When the step is applied the grid is written into the "
        "parameters as Given, so that undo, redo and a process icon put every image onto the same "
        "grid. Apply to All Fields in the window does that for every chosen field, each in its own "
        "history; a process icon dropped on the fields one by one does the same.\n"
        "\n"
        "Values stay surface brightness: a flat sky stays at its level whatever the scales, and "
        "the noise per pixel drops where the grid is finer than the field (its pixels then become "
        "correlated). The header records the grid and what was done. Pixels of the box that the "
        "field does not cover have no value (NaN). A field without an astrometric solution is "
        "refused: solve it first with Plate Solve. The process also aligns images of one target "
        "by their solutions alone, without matching stars: put them onto one grid and crop them "
        "alike.\n"
        "\n"
        "Placement: the fields land where their solutions put them. Where those disagree by a "
        "fraction of a pixel, stars in the overlaps come out doubled or widened in the mosaic. "
        "Refined from overlap stars measures every star that two fields share and moves each "
        "field by a small correction (a shift, an affine correction, or a second-degree one for "
        "a distortion the solutions left), all fields solved together so that errors do not "
        "grow along a chain; the correction enters the map into the field, so the field is "
        "still resampled once. What the overlaps of a field cannot pin stays 0: its slopes "
        "where its stars do not lie on both sides of its centre, the whole correction where "
        "they give fewer than three pairs. Keep in place: the corrections average to none, or the "
        "field with the most star pairs keeps its solution. A field that lies on the grid "
        "already keeps its place and is not resampled again; the others are placed against it. "
        "When the step is applied, the corrections of all fields are written into the "
        "parameters (Recorded), so that undo, redo and a process icon place every field alike "
        "without reading the others; the report gives every field's correction with its "
        "error, and for every overlap how far apart its stars lay before and after, in pixels "
        "and arcseconds.\n"
        "\n"
        "Crop keeps a field on its grid; Rotate and Resample take it off, and Join Fields then "
        "asks to reproject it again.";
    declaration.keeps_size = false;
    // A preview on a reduced copy (ReducedPreview): it changes the size and reads other images.
    declaration.reduced_preview = ReducedPreview::full;
    declaration.keeps_linearity = true;
    // It leaves what a sample unit stands for, so a flux calibration in the header holds on.
    declaration.keeps_flux_scale = true;
    declaration.uses_images = true;
    declaration.settles_images = true;
    declaration.images_of_any_size = true;
    declaration.applies_to_named_images = std::string(fields_parameter);
    declaration.needs_solution = true;
    // The solution in the header places the samples (and refuses an image without one).
    declaration.reads_metadata = true;
    declaration.credits = {
        detail::siril_credit(CreditKind::idea, "maximum framing", "smallest-area rotation")};
    declaration.mask_parameters = {{"no_data", ParameterValue{std::string(options::zero)}}};

    const ParameterCondition when_auto{.parameter = "grid", .options = {options::automatic}};
    const ParameterCondition when_given{.parameter = "grid", .options = {options::given}};
    const std::string grid_group = "Given Grid";
    const auto angle = [&](const char* identifier, const char* label, std::string help,
                           double minimum, double maximum) {
        return ParameterDeclaration{
            .identifier = identifier,
            .label = label,
            .help = std::move(help),
            .kind = RealParameter{.default_value = 0.0,
                                  .minimum = minimum,
                                  .maximum = maximum,
                                  .step = 0.01,
                                  .scale = ControlScale::linear,
                                  .unit = "°",
                                  .decimals = 6},
            .used_when = when_given,
            .group = grid_group,
        };
    };
    declaration.parameters = {
        ParameterDeclaration{
            .identifier = std::string(fields_parameter),
            .label = "Fields",
            .help = "The fields of the mosaic, among the open images (one name per line on the "
                    "command line): the automatic grid is planned over all of them. Empty: the "
                    "grid is planned over the image alone.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 32000,
                                  .examples = {"Panel 1\nPanel 2"},
                                  .names_images = true},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "grid",
            .label = "Grid",
            .help = "Automatic plans the grid over the fields; Given takes the centre, scale and "
                    "rotation below. Applying a step turns Automatic into Given.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::automatic,
                                 .label = "Automatic",
                                 .help = "Centred on the fields, at their finest pixel scale; the "
                                         "grid of a field that lies on one already."},
                                {.identifier = options::given,
                                 .label = "Given",
                                 .help = "The centre, scale and rotation below."}},
                    .default_value = options::automatic},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "orientation",
            .label = "Orientation",
            .help = "How the automatic grid is turned: north up, or at the rotation that gives "
                    "the mosaic the smallest area (fewer empty pixels for a long, slanted "
                    "mosaic). Used with Automatic.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::north_up,
                                 .label = "North up",
                                 .help = "North up, east to the left."},
                                {.identifier = options::smallest_area,
                                 .label = "Smallest area",
                                 .help =
                                     "The rotation at which the box of all fields is smallest."}},
                    .default_value = options::north_up},
            .used_when = when_auto,
        },
        ParameterDeclaration{
            .identifier = "placement",
            .label = "Placement",
            .help = "Where each field lands: as its solution puts it, or refined from the stars "
                    "the fields share in their overlaps (all fields solved together, each "
                    "resampled once). Applying a step turns Refined into Recorded.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::solved,
                                 .label = "As solved",
                                 .help = "By the field's astrometric solution alone."},
                                {.identifier = options::refined,
                                 .label = "Refined from overlap stars",
                                 .help = "A small correction per field that brings the stars of "
                                         "the overlaps together; needs the fields named."},
                                {.identifier = options::recorded,
                                 .label = "Recorded",
                                 .help = "The corrections written by an applied step."}},
                    .default_value = options::solved},
        },
        ParameterDeclaration{
            .identifier = "placement_model",
            .label = "Correction",
            .help = "What each field's correction may hold. Affine, the default, corrects scale "
                    "and rotation as well as the shift; Second degree also a distortion the "
                    "solutions left. A slope or curvature that a field's overlaps do not pin "
                    "stays 0.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::shift,
                                 .label = "Shift",
                                 .help = "A shift of the whole field."},
                                {.identifier = options::affine,
                                 .label = "Affine",
                                 .help = "A shift, scale, rotation and shear."},
                                {.identifier = options::second_degree,
                                 .label = "Second degree",
                                 .help = "Also terms of the second degree, for a distortion."}},
                    .default_value = options::affine},
            .used_when =
                ParameterCondition{.parameter = "placement", .options = {options::refined}},
        },
        ParameterDeclaration{
            .identifier = "placement_gauge",
            .label = "Keep in place",
            .help = "A correction common to all fields moves the whole mosaic, which the "
                    "overlaps cannot tell: either the corrections average to none, or the field "
                    "with the most star pairs keeps its solution.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::mean,
                                 .label = "Mean of the fields",
                                 .help = "The mean shift, scale and rotation of the corrections "
                                         "is none."},
                                {.identifier = options::most_connected,
                                 .label = "Most connected field",
                                 .help = "The field with the most star pairs is not moved."}},
                    .default_value = options::mean},
            .used_when =
                ParameterCondition{.parameter = "placement", .options = {options::refined}},
        },
        ParameterDeclaration{
            .identifier = "placement_scatter",
            .label = "Weigh star pairs by",
            .help = "The further a star pair lies from the fit, the less it counts. Its distance "
                    "is measured in units of the scatter of all pairs: in both directions "
                    "together, or along one direction, which is a stricter limit.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::both_axes,
                                 .label = "Scatter in both directions",
                                 .help = "The square root of 2 times the scatter along one "
                                         "direction: pairs that scatter as the others do keep "
                                         "nearly their full weight."},
                                {.identifier = options::one_axis,
                                 .label = "Scatter along one direction",
                                 .help = "Pairs far off lose their weight sooner: safer where many "
                                         "pairs join two different stars."}},
                    .default_value = options::both_axes},
            .advanced = true,
            .used_when =
                ParameterCondition{.parameter = "placement", .options = {options::refined}},
        },
        of_one_image(
            angle("centre_ra", "Centre RA",
                  "The right ascension of the grid's centre, its tangent point, in degrees (0 to "
                  "360). Used with Given.",
                  0.0, 360.0)),
        of_one_image(
            angle("centre_dec", "Centre Dec",
                  "The declination of the grid's centre in degrees (-90 to 90). Used with Given.",
                  -90.0, 90.0)),
        ParameterDeclaration{
            .identifier = "scale",
            .label = "Scale",
            .help = "The pixel scale of the grid in arcseconds per pixel. Used with Given.",
            .kind = RealParameter{.default_value = 1.0,
                                  .minimum = 0.001,
                                  .maximum = 36000.0,
                                  .step = 0.01,
                                  .scale = ControlScale::logarithmic,
                                  .unit = "arcsec/px",
                                  .decimals = 6},
            .used_when = when_given,
            .group = grid_group,
            .of_image = true,
        },
        of_one_image(
            angle("rotation", "Rotation",
                  "The direction of the grid's up, in degrees from north towards east (0 to 360): "
                  "0 is north up. Used with Given.",
                  0.0, 360.0)),
        ParameterDeclaration{
            .identifier = "placement_corrections",
            .label = "Recorded corrections",
            .help = "The corrections of all fields, written when a step with the placement "
                    "refined is applied: the grid, then per field its box on the grid, six terms "
                    "along x and six along y in pixels of the grid, and its name.",
            .kind = TextParameter{.default_value = "",
                                  .maximum_length = 32000,
                                  .examples = {"grid 201.4 41.2 2 0\n"
                                               "field -150 -60 160 120 0.4 0 0 0 0 0 -0.2 0 0 0 "
                                               "0 0 Panel 1"}},
            .advanced = true,
            .used_when =
                ParameterCondition{.parameter = "placement", .options = {options::recorded}},
            .of_image = true,
        },
        ParameterDeclaration{
            .identifier = "interpolation",
            .label = "Interpolation",
            .help = "How the field is sampled at the places of the grid's pixels. Where the grid "
                    "is coarser than the field, every method averages over the pixels one grid "
                    "pixel covers.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = "lanczos3",
                                 .label = "Lanczos-3",
                                 .help =
                                     "Keeps stars and fine detail sharpest; held within the range "
                                     "of its pixels so that no dark rings appear around stars."},
                                {.identifier = "bicubic",
                                 .label = "Bicubic",
                                 .help = "A little softer than Lanczos-3, held within its range in "
                                         "the same way."},
                                {.identifier = "bilinear",
                                 .label = "Bilinear",
                                 .help = "Mixes the four nearest pixels: smooth, a little soft."},
                                {.identifier = "nearest",
                                 .label = "Nearest neighbour",
                                 .help = "The value of the nearest pixel unchanged; stars shift by "
                                         "up to half a pixel."}},
                    .default_value = "lanczos3"},
            .advanced = true,
        },
        ParameterDeclaration{
            .identifier = "ringing_limit",
            .label = "Ringing limit",
            .help = "How far Lanczos-3 and Bicubic may leave the four pixels around a place: 1 "
                    "only to the range of all the pixels they use; lower values keep the dark "
                    "rings next to bright stars shallower; 0 holds every value within its four "
                    "nearest pixels. 0.3 by default, as Star Alignment uses.",
            .kind = RealParameter{.default_value = 0.3,
                                  .minimum = 0.0,
                                  .maximum = 1.0,
                                  .step = 0.05,
                                  .scale = ControlScale::linear,
                                  .unit = "",
                                  .decimals = 2},
            .advanced = true,
            .used_when = ParameterCondition{.parameter = "interpolation",
                                            .options = {"lanczos3", "bicubic"}},
        },
        ParameterDeclaration{
            .identifier = "no_data",
            .label = "Without data",
            .help = "The value of the pixels of the box that the field does not cover: no value "
                    "(NaN), which Join Fields and the statistics leave out, or 0.",
            .kind =
                ChoiceParameter{
                    .options = {{.identifier = options::nan,
                                 .label = "No value",
                                 .help = "NaN, the program's mark for a pixel without data."},
                                {.identifier = options::zero, .label = "0", .help = "Zero."}},
                    .default_value = options::nan},
            .advanced = true,
        },
    };
    return declaration;
}

ReprojectionOptions reprojection_options(const ParameterSet& parameters) {
    ReprojectionOptions options;
    options.interpolation =
        find_interpolation(parameters.choice("interpolation")).value_or(default_interpolation);
    options.ringing_limit = parameters.real("ringing_limit");
    options.zero_without_data = parameters.choice("no_data") == options::zero;
    return options;
}

PlacementOptions placement_options(const ParameterSet& parameters) {
    PlacementOptions options;
    const std::string& model = parameters.choice("placement_model");
    options.model = model == options::shift           ? PlacementModel::shift
                    : model == options::second_degree ? PlacementModel::second_degree
                                                      : PlacementModel::affine;
    options.gauge = parameters.choice("placement_gauge") == options::most_connected
                        ? PlacementGauge::most_connected
                        : PlacementGauge::mean;
    options.scatter = parameters.choice("placement_scatter") == options::one_axis
                          ? PlacementScatter::one_axis
                          : PlacementScatter::both_axes;
    options.interpolation =
        find_interpolation(parameters.choice("interpolation")).value_or(default_interpolation);
    return options;
}

/// The latest refinements, so that the fields of one Apply to All are solved once.
detail::SolveCache<FieldPlacement>& placement_cache() {
    static detail::SolveCache<FieldPlacement> cache;
    return cache;
}

SkyGrid given_grid(const ParameterSet& parameters) {
    return SkyGrid{{parameters.real("centre_ra"), parameters.real("centre_dec")},
                   parameters.real("scale"),
                   parameters.real("rotation")};
}

class SkyGridReprojection final : public Process {
  public:
    SkyGridReprojection() : Process(sky_grid_reprojection_declaration()) {}

  protected:
    [[nodiscard]] std::optional<ParameterProblem>
    check_combination_problem(const ParameterSet& parameters) const override {
        // Recorded corrections are checked whenever there are some, so that wrong ones are found
        // before Placement is switched to them.
        const bool recorded = parameters.choice("placement") == options::recorded;
        if (recorded || !parameters.text("placement_corrections").empty()) {
            std::string problem;
            std::size_t where = 0;
            if (!parse_placement_solution(parameters.text("placement_corrections"), problem,
                                          &where)) {
                return ParameterProblem{.message = std::move(problem),
                                        .position = ParameterProblem::TextPosition{
                                            .parameter = "placement_corrections", .offset = where}};
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<std::string>
    names_of_images(const ParameterSet& parameters) const override {
        if (parameters.choice("grid") != options::automatic &&
            parameters.choice("placement") != options::refined) {
            return {};
        }
        return field_names(parameters.text(fields_parameter));
    }

    [[nodiscard]] Settlement settle_with_images(const Image& image, const ParameterSet& parameters,
                                                const ExecutionContext& context) const override {
        ParameterSet settled = parameters;
        const SkyGrid grid = grid_of(image, parameters, context);
        settled.set("grid", ParameterValue{std::string(options::given)});
        settled.set("centre_ra", ParameterValue{grid.centre.ra});
        settled.set("centre_dec", ParameterValue{grid.centre.dec});
        settled.set("scale", ParameterValue{grid.scale});
        settled.set("rotation", ParameterValue{grid.rotation});
        if (parameters.choice("placement") == options::refined) {
            const auto placement = refined_for(image, parameters, grid, context, true);
            settled.set("placement", ParameterValue{std::string(options::recorded)});
            settled.set("placement_corrections",
                        ParameterValue{placement_solution_text(grid, placement->corrections)});
        }
        return Settlement{.parameters = std::move(settled), .metadata = std::nullopt};
    }

    [[nodiscard]] std::string summarise_change(const ParameterSet& parameters) const override {
        if (parameters.choice("grid") != options::given) {
            return {};
        }
        const SkyGrid grid = given_grid(parameters);
        const auto rounded = [](double value, double factor) {
            const double r = std::round(value * factor) / factor;
            return detail::shortest_real_text(r == 0.0 ? 0.0 : r);
        };
        std::string summary = "RA " + rounded(grid.centre.ra, 1e4) + "°, Dec " +
                              rounded(grid.centre.dec, 1e4) + "°, " + rounded(grid.scale, 1e3) +
                              " arcsec/px, rotation " + rounded(grid.rotation, 1e2) + "°";
        if (parameters.choice("placement") == options::recorded) {
            summary += ", placement refined";
        }
        return summary;
    }

    [[nodiscard]] Image compute(const Image& input, const ParameterSet& parameters,
                                const ExecutionContext& context) const override {
        const SkyGrid grid = grid_of(input, parameters, context);
        ReprojectionOptions reprojection = reprojection_options(parameters);
        const std::string& placement = parameters.choice("placement");
        if (placement == options::solved) {
            return reproject_to_sky_grid(input, "The image", grid, reprojection, context);
        }
        const FieldOutline outline =
            field_outline("The image", input.metadata(), input.width(), input.height());
        const bool on_grid = outline.placement && outline.placement->grid.same_as(grid);
        const GridBox box = field_box(grid, outline);
        if (placement == options::recorded) {
            std::string problem;
            const auto recorded =
                parse_placement_solution(parameters.text("placement_corrections"), problem);
            if (!recorded) {
                throw ProcessError(problem);
            }
            if (!recorded->grid.same_as(grid)) {
                throw ProcessError("The recorded corrections belong to another sky grid than "
                                   "the step's: refine the placement again on this grid.");
            }
            const PlacementCorrection* correction = recorded->find(box);
            if (correction == nullptr) {
                throw ProcessError("This image is not one of the fields whose placement was "
                                   "refined (its box on the sky grid is none of theirs): apply "
                                   "the step to one of them, or refine again with this image "
                                   "among the fields.");
            }
            if (!on_grid) {
                reprojection.correction = *correction;
            }
            context.report_message(std::string(sky_grid_label) + ": " +
                                   placement_correction_line(*correction) + ".");
            return reproject_to_sky_grid(input, "The image", grid, reprojection, context);
        }
        const auto refined = refined_for(input, parameters, grid, context.part(0.0, 0.5), false);
        const PlacementCorrection* correction = refined->find(box);
        if (correction != nullptr && !on_grid) {
            reprojection.correction = *correction;
        }
        return reproject_to_sky_grid(input, "The image", grid, reprojection,
                                     context.part(0.5, 1.0));
    }

  private:
    /// The grid of the step: the given one, or the one planned over the fields.
    static SkyGrid grid_of(const Image& image, const ParameterSet& parameters,
                           const ExecutionContext& context) {
        if (parameters.choice("grid") == options::given) {
            return given_grid(parameters);
        }
        const GridPlan plan = planned(image, parameters, context);
        for (const std::string& caution : plan.cautions) {
            context.report_caution(caution);
        }
        return plan.grid;
    }

    /// The refinement of the named fields on the grid, after checking that the image is one of
    /// them; the report goes to the context once per solution, the image's own correction every
    /// time.
    static std::shared_ptr<const FieldPlacement>
    refined_for(const Image& image, const ParameterSet& parameters, const SkyGrid& grid,
                const ExecutionContext& context, bool settling) {
        const std::vector<std::string> names = field_names(parameters.text(fields_parameter));
        if (names.size() < 2) {
            throw ProcessError("The placement is refined from the overlaps of the fields: name "
                               "the fields of the mosaic, two or more.");
        }
        if (!context.images) {
            throw ProcessError(std::string(sky_grid_label) +
                               " refines the placement from the fields' pixels, and no images "
                               "were given to read.");
        }
        const std::string& own = context.target_name;
        if (!own.empty() && std::find(names.begin(), names.end(), own) == names.end()) {
            throw ProcessError(own + " is not among the fields: add it to Fields, or apply " +
                               std::string(sky_grid_label) + " to one of them.");
        }
        std::vector<FieldImage> fields;
        for (const std::string& name : names) {
            std::shared_ptr<const Image> pixels = context.images(name);
            if (!pixels) {
                throw ProcessError(std::string(sky_grid_label) + " reads the image " + name +
                                   ", which is not open.");
            }
            std::shared_ptr<const ImageMetadata> header;
            if (context.headers) {
                if (const auto read = context.headers(name)) {
                    header = std::shared_ptr<const ImageMetadata>(read, &read->metadata);
                }
            }
            fields.push_back(FieldImage{name, std::move(pixels), std::move(header)});
        }
        const PlacementOptions options = placement_options(parameters);
        const auto found = placement_cache().get(key_of(grid, options, fields), fields, [&] {
            return refine_placement(fields, grid, options, context);
        });
        if (!found.reported) {
            for (const std::string& line : placement_report_lines(found.match->report)) {
                context.report_message(line);
            }
            for (const std::string& caution : found.match->report.cautions) {
                context.report_caution(caution);
            }
        }
        const FieldOutline outline =
            field_outline("The image", image.metadata(), image.width(), image.height());
        const PlacementCorrection* correction = found.match->find(field_box(grid, outline));
        if (correction == nullptr) {
            throw ProcessError("This image is not one of the fields (its box on the sky grid is "
                               "none of theirs): tick it in Fields, or apply the step to one of "
                               "them.");
        }
        context.report_message(std::string(sky_grid_label) + ": " +
                               placement_correction_line(*correction) + ".");
        if (settling) {
            context.report_findings(
                std::shared_ptr<const PlacementReport>(found.match, &found.match->report));
        }
        return found.match;
    }

    /// The key of a refinement: the grid, what the parameters ask and the fields.
    static std::string key_of(const SkyGrid& grid, const PlacementOptions& options,
                              const std::vector<FieldImage>& fields) {
        std::string key = detail::shortest_real_text(grid.centre.ra) + " " +
                          detail::shortest_real_text(grid.centre.dec) + " " +
                          detail::shortest_real_text(grid.scale) + " " +
                          detail::shortest_real_text(grid.rotation) + " " +
                          std::to_string(static_cast<int>(options.model)) +
                          std::to_string(static_cast<int>(options.gauge)) +
                          std::to_string(static_cast<int>(options.scatter)) +
                          std::to_string(static_cast<int>(options.interpolation)) + "\n";
        for (const FieldImage& field : fields) {
            key += field.name + "\n";
        }
        return key;
    }

    /// The automatic grid of the named fields, or of the image alone where none is named.
    static GridPlan planned(const Image& image, const ParameterSet& parameters,
                            const ExecutionContext& context) {
        std::vector<FieldOutline> outlines;
        for (const std::string& name : field_names(parameters.text(fields_parameter))) {
            const std::shared_ptr<const OtherImageHeader> header = image_header_of(context, name);
            outlines.push_back(
                field_outline(name, header->metadata, header->width, header->height));
        }
        if (outlines.empty()) {
            outlines.push_back(
                field_outline("The image", image.metadata(), image.width(), image.height()));
        }
        const GridOrientation orientation = parameters.choice("orientation") == options::north_up
                                                ? GridOrientation::north_up
                                                : GridOrientation::smallest_area;
        GridPlan plan = plan_sky_grid(outlines, orientation);
        // A mirrored field says so itself when it is reprojected.
        std::erase_if(plan.cautions, [](const std::string& caution) {
            return caution.find(" is mirrored against the sky") != std::string::npos;
        });
        return plan;
    }
};

} // namespace

std::unique_ptr<Process> make_sky_grid_reprojection() {
    return std::make_unique<SkyGridReprojection>();
}

} // namespace starbench::processes
