// SPDX-License-Identifier: GPL-3.0-or-later

// Mosaics from Python (starbench/sky_mosaic.h, starbench/field_placement.h,
// starbench/field_matching.h): the automatic sky grid of plate-solved fields, which the process
// sky_grid_reprojection takes as its given grid, the placement refined from the stars of their
// overlaps, which it takes as recorded corrections, the match of the fields on one grid to each
// other (with the catalogue's anchors that catalogue.cpp measures), and their join into one image.
// The images given are copied before the GIL is released, so no image lock is held while the engine
// works. See module.cpp for the rules on engine calls, progress and cancellation.

#include "binding.h"

#include <starbench/field_matching.h>
#include <starbench/field_placement.h>
#include <starbench/process.h>
#include <starbench/sky_mosaic.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

/// The fields of a dict of names and images, or of a sequence of images named "Field 1", ...,
/// copied.
std::vector<std::pair<std::string, std::shared_ptr<const Image>>>
fields_argument(const py::object& fields) {
    std::vector<std::pair<std::string, std::shared_ptr<const Image>>> result;
    if (py::isinstance<py::dict>(fields)) {
        for (const auto& [key, value] : fields.cast<py::dict>()) {
            if (!py::isinstance<py::str>(key)) {
                throw ParameterError("fields", "the keys of fields are the names of the fields");
            }
            result.emplace_back(key.cast<std::string>(),
                                std::make_shared<const Image>(image_value(value)));
        }
    } else if (py::isinstance<py::sequence>(fields) && !py::isinstance<py::str>(fields)) {
        for (const py::handle& value : fields.cast<py::sequence>()) {
            result.emplace_back("Field " + std::to_string(result.size() + 1),
                                std::make_shared<const Image>(image_value(value)));
        }
    } else {
        throw ParameterError("fields", "give the fields as a dict of names and images, or as a "
                                       "list of images");
    }
    if (result.empty()) {
        throw ParameterError("fields", "give at least one field");
    }
    return result;
}

py::tuple box_tuple(const GridBox& box) {
    return py::make_tuple(box.left, box.top, box.width, box.height);
}

py::dict sky_grid(const py::object& fields_object, const std::string& orientation_text) {
    GridOrientation orientation = GridOrientation::north_up;
    if (orientation_text == "smallest_area") {
        orientation = GridOrientation::smallest_area;
    } else if (orientation_text != "north_up") {
        throw ParameterError("orientation", "unknown orientation '" + orientation_text +
                                                "'; use 'north_up' or 'smallest_area'");
    }
    const auto fields = fields_argument(fields_object);
    std::vector<FieldOutline> outlines;
    for (const auto& [name, image] : fields) {
        outlines.push_back(field_outline(name, image->metadata(), image->width(), image->height()));
    }
    const GridPlan plan = plan_sky_grid(outlines, orientation);
    py::dict result;
    result["centre_ra"] = plan.grid.centre.ra;
    result["centre_dec"] = plan.grid.centre.dec;
    result["scale"] = plan.grid.scale;
    result["rotation"] = plan.grid.rotation;
    py::dict boxes;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        boxes[py::str(fields[i].first)] = box_tuple(plan.boxes[i]);
    }
    result["boxes"] = boxes;
    result["canvas"] = box_tuple(plan.canvas);
    result["adopted_from"] =
        plan.adopted_from.empty() ? py::object(py::none()) : py::object(py::str(plan.adopted_from));
    result["cautions"] = plan.cautions;
    return result;
}

py::dict join(const py::object& fields_object, double feather, bool noise_weights,
              const std::string& seam, bool maps, long long threads,
              const ProgressObject& progress) {
    if (seam != "mean" && seam != "line") {
        throw ParameterError("seam", "unknown seam '" + seam + "'; use 'mean' or 'line'");
    }
    const auto given = fields_argument(fields_object);
    std::vector<FieldImage> fields;
    for (const auto& [name, image] : given) {
        fields.push_back(FieldImage{name, image, nullptr});
    }
    const JoinOptions options{.seam =
                                  seam == "line" ? JoinSeam::seam_line : JoinSeam::feathered_mean,
                              .feather = feather,
                              .noise_weights = noise_weights,
                              .maps = maps};
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    std::vector<std::string> cautions;
    context.cautions = [&cautions](std::string_view text) { cautions.emplace_back(text); };
    JoinedFields joined;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        joined = join_fields(fields, options, context);
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    py::dict result;
    result["mosaic"] = py::cast(std::make_unique<PyImage>(std::move(joined.mosaic)));
    if (maps) {
        result["coverage"] = py::cast(std::make_unique<PyImage>(std::move(joined.coverage)));
        result["field_index"] = py::cast(std::make_unique<PyImage>(std::move(joined.field_index)));
    } else {
        result["coverage"] = py::none();
        result["field_index"] = py::none();
    }
    result["canvas"] = box_tuple(joined.report.canvas);
    std::vector<std::string> messages = join_report_lines(joined.report);
    result["messages"] = messages;
    result["warnings"] = cautions;
    bridge.report(1.0);
    return result;
}

/// The anchors that _catalogue_anchors gives, one per field in the order of the fields.
std::vector<FieldAnchor> anchors_argument(const py::object& anchors,
                                          const std::vector<FieldImage>& fields) {
    if (!py::isinstance<py::list>(anchors) || py::len(anchors) != fields.size()) {
        throw ParameterError("anchors", "give one anchor per field, as _catalogue_anchors does");
    }
    std::vector<FieldAnchor> result;
    for (const py::handle& item : anchors.cast<py::list>()) {
        const auto entry = item.cast<py::dict>();
        FieldAnchor anchor;
        anchor.name = entry["name"].cast<std::string>();
        anchor.log_ratio = entry["log_ratio"].cast<std::vector<double>>();
        anchor.error = entry["error"].cast<std::vector<double>>();
        anchor.stars = entry["stars"].cast<std::size_t>();
        anchor.catalogue_stars = entry["catalogue_stars"].cast<std::size_t>();
        result.push_back(std::move(anchor));
    }
    for (std::size_t k = 0; k < fields.size(); ++k) {
        if (result[k].name != fields[k].name) {
            throw ParameterError("anchors", "the anchors are not those of the fields, in order");
        }
    }
    return result;
}

py::dict match(const py::object& fields_object, bool gains, const std::string& background,
               const py::object& reference, const py::object& anchors, long long threads,
               const ProgressObject& progress) {
    const auto given = fields_argument(fields_object);
    std::vector<FieldImage> fields;
    for (const auto& [name, image] : given) {
        fields.push_back(FieldImage{name, image, nullptr});
    }
    MatchOptions options;
    options.gains = gains;
    if (background == "constant") {
        options.background = FieldBackground::constant;
    } else if (background == "curved") {
        options.background = FieldBackground::curved;
    } else if (background != "plane") {
        throw ParameterError("background", "unknown background '" + background +
                                               "'; use 'constant', 'plane' or 'curved'");
    }
    if (!reference.is_none()) {
        if (!py::isinstance<py::str>(reference)) {
            throw ParameterError("reference", "give the name of a field, or 'mean'");
        }
        const auto name = reference.cast<std::string>();
        if (name == "mean") {
            options.mean_gauge = true;
        } else if (name == "catalogue") {
            if (anchors.is_none()) {
                throw ParameterError("reference", "'catalogue' asks the star catalogue: use "
                                                  "starbench.match_fields, which asks it");
            }
            options.catalogue = true;
            options.anchors = anchors_argument(anchors, fields);
        } else {
            options.reference = name;
        }
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    FieldMatch match;
    std::vector<Image> corrected;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        match = match_fields(fields, options, context.part(0.0, 0.8));
        for (std::size_t k = 0; k < fields.size(); ++k) {
            const double share = 0.2 / static_cast<double>(fields.size());
            corrected.push_back(
                correct_field(*fields[k].image, match.solution,
                              context.part(0.8 + share * static_cast<double>(k),
                                           0.8 + share * static_cast<double>(k + 1))));
        }
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    py::dict result;
    py::dict images;
    py::dict field_gains;
    py::dict backgrounds;
    for (std::size_t k = 0; k < fields.size(); ++k) {
        const py::str name(fields[k].name);
        images[name] = py::cast(std::make_unique<PyImage>(std::move(corrected[k])));
        field_gains[name] = match.report.fields[k].gain;
        py::list terms;
        for (const auto& channel : match.report.fields[k].background) {
            terms.append(py::make_tuple(channel[0], channel[1], channel[2], channel[3], channel[4],
                                        channel[5]));
        }
        backgrounds[name] = terms;
    }
    result["fields"] = images;
    result["gains"] = field_gains;
    result["backgrounds"] = backgrounds;
    result["solution"] = field_solution_text(match.solution);
    result["messages"] = match_report_lines(match.report);
    result["warnings"] = match.report.cautions;
    bridge.report(1.0);
    return result;
}

py::dict refine(const py::object& fields_object, const py::object& grid_object,
                const std::string& model, const std::string& gauge, const std::string& scatter,
                long long threads, const ProgressObject& progress) {
    PlacementOptions options;
    if (model == "shift") {
        options.model = PlacementModel::shift;
    } else if (model == "second_degree") {
        options.model = PlacementModel::second_degree;
    } else if (model != "affine") {
        throw ParameterError("model", "unknown model '" + model +
                                          "'; use 'shift', 'affine' or 'second_degree'");
    }
    if (gauge == "most_connected") {
        options.gauge = PlacementGauge::most_connected;
    } else if (gauge != "mean") {
        throw ParameterError("gauge", "unknown gauge '" + gauge +
                                          "'; use 'mean' or "
                                          "'most_connected'");
    }
    if (scatter == "one_axis") {
        options.scatter = PlacementScatter::one_axis;
    } else if (scatter != "both_axes") {
        throw ParameterError("scatter",
                             "unknown scatter '" + scatter + "'; use 'both_axes' or 'one_axis'");
    }
    const auto given = fields_argument(fields_object);
    std::vector<FieldImage> fields;
    std::vector<FieldOutline> outlines;
    for (const auto& [name, image] : given) {
        fields.push_back(FieldImage{name, image, nullptr});
        outlines.push_back(field_outline(name, image->metadata(), image->width(), image->height()));
    }
    SkyGrid grid;
    if (grid_object.is_none()) {
        grid = plan_sky_grid(outlines, GridOrientation::north_up).grid;
    } else {
        if (!py::isinstance<py::dict>(grid_object)) {
            throw ParameterError("grid", "give the grid as sky_grid returns it, or None");
        }
        const auto entry = grid_object.cast<py::dict>();
        grid.centre.ra = entry["centre_ra"].cast<double>();
        grid.centre.dec = entry["centre_dec"].cast<double>();
        grid.scale = entry["scale"].cast<double>();
        grid.rotation = entry["rotation"].cast<double>();
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    FieldPlacement placement;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        placement = refine_placement(fields, grid, options, context);
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    const PlacementReport& report = placement.report;
    py::dict result;
    result["corrections"] = placement_solution_text(grid, placement.corrections);
    py::dict placed;
    for (const PlacedField& field : report.fields) {
        py::dict entry;
        entry["shift"] = py::make_tuple(field.correction.x[0], field.correction.y[0]);
        entry["error"] = py::make_tuple(field.error_x, field.error_y);
        entry["largest"] = field.largest;
        entry["pairs"] = field.pairs;
        entry["on_grid"] = field.on_grid;
        entry["too_few"] = field.too_few;
        entry["reference"] = field.reference;
        entry["slope_x_held"] = field.slope_x_held;
        entry["slope_y_held"] = field.slope_y_held;
        entry["curvature_held"] = field.curvature_held;
        entry["group"] = field.group;
        placed[py::str(field.name)] = entry;
    }
    result["fields"] = placed;
    py::list overlaps;
    for (const PlacedOverlap& overlap : report.overlaps) {
        py::dict entry;
        entry["fields"] =
            py::make_tuple(report.fields[overlap.first].name, report.fields[overlap.second].name);
        entry["pairs"] = overlap.pairs;
        entry["rejected"] = overlap.rejected;
        entry["rms_before"] = overlap.rms_before;
        entry["rms_after"] = overlap.rms_after;
        entry["rms_before_arcsec"] = overlap.rms_before_arcsec;
        entry["rms_after_arcsec"] = overlap.rms_after_arcsec;
        entry["disagrees"] = overlap.disagrees;
        overlaps.append(entry);
    }
    result["overlaps"] = overlaps;
    result["messages"] = placement_report_lines(report);
    result["warnings"] = report.cautions;
    bridge.report(1.0);
    return result;
}

} // namespace

void register_mosaic(py::module_& m) {
    m.def("_match_fields", &match, py::arg("fields"), py::kw_only(), py::arg("gains") = true,
          py::arg("background") = "plane", py::arg("reference") = py::none(),
          py::arg("anchors") = py::none(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          "The engine of starbench.match_fields, which asks the catalogue for the anchors. "
          "Brings fields that lie on one sky grid to one brightness and background, as the "
          "process field_match does: fields is a dict of names and Images (or a list). All "
          "fields are solved together from their overlaps: per channel a gain from the stars "
          "measured in both fields (held at 1 where they do not pin it to 2 %, or with "
          "gains=False), then per field a background, 'constant', 'plane' or 'curved' (a plane "
          "and a gentle second-degree bend), from the differences in small cells; a slope no "
          "overlap shows stays 0. reference names the field that keeps its values (None: the "
          "one with the most overlaps; 'mean': none, the corrections are 0 on average). Returns "
          "a dict: fields (the corrected Images by name; the given ones stay as they are), gains "
          "(per field a list per channel), backgrounds (per field and channel the terms b0 + b1 "
          "u + b2 w + b3 u^2 + b4 u w + b5 w^2, u and w from -1 to 1 across its box), solution "
          "(the text that field_match takes as given_solution, to correct a field again without "
          "the others), messages (the report: gains with their errors and stars, backgrounds, "
          "what was held, every overlap's step in units of the noise before and after) and "
          "warnings. Raises ProcessError for fewer than two fields, fields not on one grid, of "
          "different numbers of channels or taking the same box. Releases the GIL; progress and "
          "Ctrl-C work as for processes. Join the corrected fields with join_fields.");
    m.def("sky_grid", &sky_grid, py::arg("fields"), py::kw_only(),
          py::arg("orientation") = "north_up",
          "The automatic sky grid of plate-solved fields, as the process sky_grid_reprojection "
          "plans it with Grid 'auto': fields is a dict of names and Images (or a list, named "
          "'Field 1', ...), each with an astrometric solution in its header. The grid is centred "
          "on the fields, has their finest pixel scale and, with orientation 'north_up', north "
          "up, with 'smallest_area' the rotation at which the box of all fields is smallest; a "
          "field on a grid already gives its grid. Returns a dict: centre_ra, centre_dec "
          "(degrees), scale (arcseconds per pixel) and rotation (degrees), which "
          "sky_grid_reprojection takes with grid='given'; boxes (each field's box of the grid, "
          "(left, top, width, height)), canvas (the box of all), adopted_from (the field whose "
          "grid was taken, or None) and cautions (sentences about mirrored fields, different "
          "scales, a field apart from the others, a mosaic wider than the projection holds "
          "well). Raises ProcessError for a field without a solution and for fields on "
          "different grids.");
    m.def("refine_placement", &refine, py::arg("fields"), py::arg("grid") = py::none(),
          py::kw_only(), py::arg("model") = "affine", py::arg("gauge") = "mean",
          py::arg("scatter") = "both_axes", py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Refines the placement of plate-solved fields on a sky grid from the stars they share "
          "in their overlaps, as the process sky_grid_reprojection does with "
          "placement='refined': fields is a dict of names and Images (or a list), grid the dict "
          "sky_grid returns (None plans it). Each field gets a small correction of the grid "
          "pixels where its solution puts its content, all fields solved together: model "
          "'shift', 'affine' (the default: also scale, rotation and shear) or 'second_degree' "
          "(also a distortion the solutions left); a slope or curvature a field's overlaps do "
          "not pin stays 0. gauge 'mean': the corrections average to none; 'most_connected': "
          "the field with the most star pairs keeps its place. scatter: the unit in which the "
          "distance of a star pair from the fit is measured where its weight is found, "
          "'both_axes' (the scatter of the pairs in both directions, sqrt(2) times that along "
          "one axis) or 'one_axis' (that along one axis: pairs far off lose their weight "
          "sooner). Returns a dict: corrections (the "
          "text that sky_grid_reprojection takes as placement_corrections with "
          "placement='recorded', so that each field is resampled once), fields (per name: "
          "shift (x, y) at the centre in grid pixels, error, largest, pairs, on_grid, too_few, "
          "reference, what was held and its group), overlaps (per pair of fields: pairs, "
          "rejected, rms_before, rms_after in grid pixels and arcseconds, disagrees), messages "
          "and warnings. Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def("join_fields", &join, py::arg("fields"), py::kw_only(), py::arg("feather") = 200.0,
          py::arg("noise_weights") = true, py::arg("seam") = "mean", py::arg("maps") = false,
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Joins fields that lie on one sky grid (put there by sky_grid_reprojection) into one "
          "image, as the process field_join does: fields is a dict of names and Images (or a "
          "list). Each pixel is the mean of the fields with data there, each weighted by a "
          "smooth step over feather pixels of the grid from the edge of its data (0: no "
          "feather) and, with noise_weights, by the inverse of its noise squared in each "
          "channel. With seam='line' each pixel of an overlap comes from one field instead, "
          "along lines where the fields agree and around stars, mixed over a band of 8 pixels "
          "by the noise weights; its noise is one field's there, up to 1.41 times the mean's. "
          "Pixels without any field are NaN. Returns a dict: mosaic (the Image, its "
          "header with the solution of the grid), coverage and field_index (with maps=True, "
          "Images of the number of fields per pixel and of the field that counts most, 1 for "
          "the first; else None), canvas (its box of the grid), messages (every field's box, "
          "noise, weight and share; every overlap's step in units of the noise) and warnings. "
          "Raises ProcessError for fields not on one grid, of different numbers of channels, "
          "or a mosaic larger than half the memory. Releases the GIL; progress and Ctrl-C work "
          "as for processes.");
}

} // namespace starbench::python
