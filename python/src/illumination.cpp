// SPDX-License-Identifier: GPL-3.0-or-later

// Field Illumination from Python: how evenly an image is illuminated, and with its master flat
// whether a flat correction was too strong or too weak (starbench/illumination.h). The field
// names are those of the command line's illumination and of the MCP tool inspect_illumination.
// See module.cpp for the rules on engine calls, progress and cancellation.

#include "binding.h"

#include <starbench/illumination.h>
#include <starbench/image_io.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

py::object number_or_none(double value) {
    return std::isfinite(value) ? py::object(py::float_(value)) : py::object(py::none());
}

bool is_path(const py::handle& object) {
    return py::isinstance<py::str>(object) || py::hasattr(object, "__fspath__");
}

/// An image argument: a path (loaded inside the engine call) or an image copied now; None for
/// none.
struct Source {
    std::optional<std::filesystem::path> path;
    std::optional<Image> image;

    explicit Source(const py::object& source) {
        if (source.is_none()) {
            return;
        }
        if (is_path(source)) {
            path = source.cast<std::filesystem::path>();
        } else {
            image = image_value(source);
        }
    }
    [[nodiscard]] bool given() const { return path || image; }
    const Image* get() {
        if (!image && path) {
            image = load_image_with_pattern(*path);
        }
        return image ? &*image : nullptr;
    }
};

py::list profile_list(const IlluminationProfile& profile) {
    py::list list;
    for (std::size_t k = 0; k < profile.positions.size(); ++k) {
        list.append(py::make_tuple(profile.positions[k], number_or_none(profile.values[k])));
    }
    return list;
}

py::dict part_dict(const IlluminationPart& part) {
    const FalloffFit& fit = part.fit;
    py::dict entry;
    entry["name"] = part.name;
    entry["level"] = number_or_none(part.level);
    entry["fitted"] = fit.fitted;
    entry["falloff"] = number_or_none(fit.fitted ? fit.falloff : std::nan(""));
    entry["falloff_error"] = number_or_none(fit.fitted ? fit.falloff_error : std::nan(""));
    py::list corners;
    py::list corner_errors;
    for (std::size_t k = 0; k < 4; ++k) {
        corners.append(number_or_none(fit.fitted ? fit.corners[k] : std::nan("")));
        corner_errors.append(number_or_none(fit.fitted ? fit.corner_errors[k] : std::nan("")));
    }
    entry["corners"] = std::move(corners);
    entry["corner_errors"] = std::move(corner_errors);
    entry["centre_x"] = number_or_none(fit.fitted ? fit.centre_x : std::nan(""));
    entry["centre_y"] = number_or_none(fit.fitted ? fit.centre_y : std::nan(""));
    entry["centre_x_error"] = number_or_none(fit.fitted ? fit.centre_x_error : std::nan(""));
    entry["centre_y_error"] = number_or_none(fit.fitted ? fit.centre_y_error : std::nan(""));
    entry["centre_known"] = fit.centre_known;
    entry["centre_confounded"] = fit.centre_confounded;
    entry["tilt"] = number_or_none(fit.fitted ? fit.tilt : std::nan(""));
    entry["tilt_error"] = number_or_none(fit.fitted ? fit.tilt_error : std::nan(""));
    entry["tilt_direction"] = number_or_none(fit.fitted ? fit.tilt_direction : std::nan(""));
    entry["scatter"] = number_or_none(fit.fitted ? fit.scatter : std::nan(""));
    entry["cells_used"] = fit.cells_used;
    entry["cells"] = fit.cells;
    py::list tiles;
    for (const double tile : part.tiles) {
        tiles.append(number_or_none(tile));
    }
    entry["tiles"] = std::move(tiles);
    entry["radial"] = profile_list(part.radial);
    entry["diagonal_down"] = profile_list(part.diagonal_down);
    entry["diagonal_up"] = profile_list(part.diagonal_up);
    return entry;
}

py::list dust_list(const std::vector<DustShadow>& shadows) {
    py::list list;
    for (const DustShadow& shadow : shadows) {
        py::dict entry;
        entry["x"] = shadow.x;
        entry["y"] = shadow.y;
        entry["diameter"] = shadow.diameter;
        entry["depth"] = shadow.depth;
        list.append(std::move(entry));
    }
    return list;
}

py::object correction_dict(const std::optional<CorrectionTest>& correction) {
    if (!correction) {
        return py::none();
    }
    const CorrectionTest& test = *correction;
    py::dict entry;
    entry["tested"] = test.tested;
    entry["judged"] = test.judged;
    entry["problem"] = test.problem;
    entry["flat_width"] = test.flat_width;
    entry["flat_height"] = test.flat_height;
    entry["flat_channels"] = test.flat_channels;
    entry["flat_falloff"] = number_or_none(test.flat_falloff);
    entry["error"] = number_or_none(test.error);
    entry["error_error"] = number_or_none(test.error_error);
    entry["offset"] = number_or_none(test.offset);
    entry["offset_error"] = number_or_none(test.offset_error);
    entry["sky_tilt"] = number_or_none(test.sky_tilt);
    entry["sky_direction"] = number_or_none(test.sky_direction);
    entry["correlation"] = number_or_none(test.correlation);
    entry["outer_only"] = test.outer_only;
    entry["cells_used"] = test.cells_used;
    entry["remaining_dust"] = dust_list(test.remaining_dust);
    entry["bright_dust"] = dust_list(test.bright_dust);
    return entry;
}

constexpr std::array<const char*, 9> tile_names{"top left",    "top",    "top right",
                                                "left",        "centre", "right",
                                                "bottom left", "bottom", "bottom right"};

/// What the search for the master flat found (find_illumination_flat), or None.
py::object search_dict(const std::optional<IlluminationFlatSearch>& search) {
    if (!search) {
        return py::none();
    }
    py::dict result;
    result["named"] = search->named;
    py::list folders;
    for (const std::filesystem::path& folder : search->folders) {
        folders.append(folder.string());
    }
    result["folders"] = std::move(folders);
    py::list unreadable;
    for (const std::filesystem::path& folder : search->unreadable) {
        unreadable.append(folder.string());
    }
    result["unreadable"] = std::move(unreadable);
    py::list candidates;
    for (const IlluminationFlatCandidate& candidate : search->candidates) {
        py::dict entry;
        entry["path"] = candidate.path.string();
        entry["place"] = std::string(illumination_flat_place_identifier(candidate.place));
        entry["named"] = candidate.named;
        candidates.append(std::move(entry));
    }
    result["candidates"] = std::move(candidates);
    py::list refused;
    for (const IlluminationFlatRefusal& refusal : search->refused) {
        py::dict entry;
        entry["path"] = refusal.path.string();
        entry["reason"] = refusal.reason;
        refused.append(std::move(entry));
    }
    result["refused"] = std::move(refused);
    result["headers_read"] = search->headers_read;
    result["bound_reached"] = search->bound_reached;
    result["taken"] = search->taken ? py::object(py::int_(*search->taken)) : py::object(py::none());
    return result;
}

py::dict report_dict(const IlluminationReport& report, const std::string& flat_source) {
    py::dict result;
    result["width"] = report.width;
    result["height"] = report.height;
    result["layout"] = report.layout;
    result["situation"] = std::string(illumination_situation_identifier(report.situation));
    result["situation_from_header"] = report.situation_from_header;
    result["header_evidence"] = report.header.evidence;
    result["header_flat"] = report.header.flat_file;
    result["stack"] = report.header.stack;
    result["stack_evidence"] = report.header.stack_evidence;
    result["frames"] = report.header.frames;
    result["flat_divided"] = report.header.flat_divided;
    result["flat_evidence"] = report.header.flat_evidence;
    result["mosaic"] = report.header.mosaic;
    result["offset_known"] = report.offset_known;
    result["flat"] =
        flat_source.empty() ? py::object(py::none()) : py::object(py::str(flat_source));
    result["flat_origin"] =
        report.flat_source ? py::object(py::str(std::string(
                                 illumination_flat_origin_identifier(report.flat_source->origin))))
                           : py::object(py::none());
    result["flat_place"] =
        report.flat_source && report.flat_source->place
            ? py::object(py::str(
                  std::string(illumination_flat_place_identifier(*report.flat_source->place))))
            : py::object(py::none());
    result["flat_search"] = search_dict(report.flat_search);
    result["columns"] = report.grid.columns;
    result["rows"] = report.grid.rows;
    result["judged"] = report.judged;
    result["problem"] = report.problem;
    result["centre_covered"] = report.centre_covered;
    result["overall"] = part_dict(report.overall);
    py::list parts;
    for (const IlluminationPart& part : report.parts) {
        parts.append(part_dict(part));
    }
    result["parts"] = std::move(parts);
    result["dust_searched"] = report.dust_searched;
    result["dust_limit"] = number_or_none(report.dust_limit);
    result["dust"] = dust_list(report.dust);
    py::list excess;
    for (const LocalExcess& patch : report.excess) {
        py::dict entry;
        entry["tile"] = tile_names[patch.tile];
        entry["size"] = patch.size;
        entry["error"] = patch.error;
        excess.append(std::move(entry));
    }
    result["brighter_patches"] = std::move(excess);
    result["correction"] = correction_dict(report.correction);
    py::list findings;
    for (const IlluminationFinding& finding : report.findings) {
        py::dict found;
        found["kind"] = std::string(illumination_finding_identifier(finding.kind));
        found["size"] = number_or_none(finding.size);
        found["error"] = number_or_none(finding.error);
        found["direction"] = number_or_none(finding.direction);
        found["detail"] = finding.detail;
        found["sentence"] = finding.sentence;
        findings.append(std::move(found));
    }
    result["findings"] = std::move(findings);
    result["verdict"] = report.verdict;
    return result;
}

py::dict inspect(const py::object& source, const py::object& situation, const py::object& flat,
                 const py::object& offset, std::size_t cells, double tolerance, bool dust,
                 bool cfa_places, bool images, long long threads, const ProgressObject& progress) {
    IlluminationOptions options;
    if (!situation.is_none()) {
        const auto text = situation.cast<std::string>();
        options.situation = illumination_situation_from_identifier(text);
        if (!options.situation) {
            throw ParameterError("situation", "unknown situation '" + text +
                                                  "'; use 'light', 'flat', 'corrected' or "
                                                  "'stack'");
        }
    }
    options.cells = cells;
    options.tolerance = tolerance;
    options.dust = dust;
    options.cfa_places = cfa_places;
    const CallOptions call_settings = call_options(threads, progress);
    Source image(source);
    Source flat_image(flat);
    Source offset_image(offset);
    std::string flat_source;
    if (flat_image.path) {
        flat_source = flat_image.path->string();
    } else if (flat_image.image) {
        flat_source = "given";
    }
    if (flat_image.given()) {
        options.flat_source = IlluminationFlatSource{
            .origin = IlluminationFlatOrigin::chosen,
            .place = std::nullopt,
            .name = flat_image.path ? flat_image.path->filename().string() : std::string()};
    }
    std::optional<IlluminationFlatSearch> search;
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    std::vector<std::string> cautions;
    context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
    IlluminationReport report;
    std::optional<Image> background;
    std::optional<Image> flattened;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        const Image& pixels = *image.get();
        options.offset = offset_image.get();
        options.flat = flat_image.get();
        // The master flat looked for beside an image given as a path (find_illumination_flat).
        const IlluminationHeader header = read_illumination_header(pixels.metadata());
        if (options.flat == nullptr && image.path &&
            illumination_flat_wanted(header, options.situation.value_or(header.situation))) {
            search = find_illumination_flat(*image.path, pixels.width(), pixels.height(),
                                            pixels.channels(), pixels.metadata());
            if (search->taken) {
                const IlluminationFlatCandidate& taken = search->candidates[*search->taken];
                flat_image.path = taken.path;
                options.flat = flat_image.get();
                flat_source = taken.path.string();
                options.flat_source =
                    IlluminationFlatSource{.origin = taken.named ? IlluminationFlatOrigin::named
                                                                 : IlluminationFlatOrigin::found,
                                           .place = taken.place,
                                           .name = taken.path.filename().string()};
            }
            options.flat_search = &*search;
        }
        report = inspect_illumination(pixels, pixels.metadata(), options, context);
        if (images) {
            background = illumination_background(report, context);
            flattened = illumination_flattened(pixels, report, options.offset, context);
        }
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    py::dict result = report_dict(report, flat_source);
    if (images) {
        result["cautions"] = cautions;
        result["background"] = py::cast(std::make_unique<PyImage>(std::move(*background)));
        result["flattened"] = py::cast(std::make_unique<PyImage>(std::move(*flattened)));
    }
    bridge.report(1.0);
    return result;
}

} // namespace

void register_illumination(py::module_& m) {
    m.def("inspect_illumination", &inspect, py::arg("image"), py::kw_only(),
          py::arg("situation") = py::none(), py::arg("flat") = py::none(),
          py::arg("offset") = py::none(), py::arg("cells") = 48, py::arg("tolerance") = 2.5,
          py::arg("dust") = true, py::arg("cfa_places") = true, py::arg("images") = false,
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Measures how evenly an image (a starbench.Image, an array, or the path of an image "
          "file) is illuminated; changes nothing. The sky background is measured on a grid of "
          "cells (cells along the longer side, 16 to 128; each the clipped median of its "
          "samples at tolerance noise widths, 2 to 10), and a radial falloff about a free "
          "centre times a plane is fitted to it. situation is 'light' (an uncalibrated light), "
          "'flat' (a master flat), 'corrected' (a flat-corrected light) or 'stack' (a stack of "
          "frames: its zero point is not known, its errors are lower limits, dust in it is "
          "blurred, a mosaic has no single falloff, and whether its frames were divided by a "
          "flat is said only where its header says so); None reads it from the header "
          "(IMAGETYP, the calibration HISTORY, NCOMBINE, STACKCNT, NSTACK, SNAPSHOT, STACKED). "
          "offset is a master bias or dark subtracted from a light first; without one, and "
          "unless the header says one was subtracted, the falloff is a lower bound. flat is the "
          "master flat of a corrected image or a stack: the background is fitted against the "
          "flat's shape plus a plane, which tells whether the flat corrected too much or too "
          "little. Without it, for an image given as a path, it is looked for: the file the "
          "HISTORY names, else a master flat, in the image's folder, the folder above and their "
          "subfolders for masters and calibration files; one that fits is taken, of several "
          "none (they are listed in 'flat_search' to choose from). Images and flats may be "
          "paths or images; a flat of another size is not compared.\n\n"
          "Returns a dict: 'width', 'height', 'layout', 'situation', 'situation_from_header', "
          "'header_evidence', 'header_flat', 'stack', 'stack_evidence', 'frames' (0 if not "
          "known), 'flat_divided', 'flat_evidence', 'mosaic', 'offset_known', 'flat' (the "
          "flat's path, 'given', or None), 'flat_origin' ('chosen', 'named', 'found' or None), "
          "'flat_place' ('beside', 'beside_folder', 'above', 'above_folder' or None), "
          "'flat_search' (None, or a dict of 'named', 'folders', 'unreadable', 'candidates' "
          "(dicts of 'path', 'place', 'named'), 'refused' (dicts of 'path', 'reason'), "
          "'headers_read', 'bound_reached', 'taken'), 'columns', 'rows', 'judged', 'problem', "
          "'centre_covered'; "
          "'overall' and per channel or place of the colour filter array 'parts', each a dict "
          "of 'name', 'level', 'fitted', 'falloff' (mean of the corners, a share: 0.1 is 10 % "
          "darker than the image centre), 'falloff_error', 'corners' and 'corner_errors' (top "
          "left, top right, bottom left, bottom right), 'centre_x', 'centre_y' (pixels) with "
          "errors, 'centre_known', 'centre_confounded' (a slope of the sky and a shift of the "
          "centre cannot be told apart), 'tilt' (brightest corner over darkest of the plane, "
          "less 1), 'tilt_error', 'tilt_direction' (degrees from the x axis towards y, where it "
          "brightens), 'scatter', 'cells_used', 'cells', 'tiles' (medians of 3 x 3 tiles over "
          "the centre tile, row by row), 'radial', 'diagonal_down', 'diagonal_up' (lists of "
          "(position, share of the centre); the position in half diagonals); 'dust_searched', "
          "'dust_limit', 'dust' (dicts of 'x', 'y', 'diameter', 'depth'); 'brighter_patches' "
          "(dicts of 'tile', 'size', 'error'); 'correction' (None without a flat, else 'tested', "
          "'judged', 'problem', the flat's size, 'flat_falloff', 'error' (at the dimmest part "
          "of the flat, positive: over-corrected), 'error_error', 'offset' (in data units, that "
          "would explain it), 'offset_error', 'sky_tilt', 'sky_direction', 'correlation', "
          "'outer_only', 'cells_used', 'remaining_dust', 'bright_dust'); 'findings' (dicts of "
          "'kind', 'size', 'error', 'direction', 'detail', 'sentence') and 'verdict' (plain "
          "English). With images, also 'background' (the smooth background) and 'flattened' "
          "(the image divided by it over its value at the centre) as starbench.Image, and "
          "'cautions' (a list of cautions from making the images, including how many pixels "
          "had samples set to NaN for invalid divisors, empty if none).\n\n"
          "Raises ParameterError and ImageIoError. Releases the GIL; progress and Ctrl-C work "
          "as for processes.");
}

} // namespace starbench::python
