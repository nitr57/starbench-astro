// SPDX-License-Identifier: GPL-3.0-or-later

// The stars of an image as a whole from Python: their figures, the zones of a grid, the
// evaluation of the field (tilt, curvature, elongation) and the mosaic of crops
// (starbench/star_field.h). The field names are those of the command line's aberration and of
// the MCP tool inspect_stars. See module.cpp for the rules on engine calls, progress and
// cancellation.

#include "binding.h"

#include <starbench/display.h>
#include <starbench/image_io.h>
#include <starbench/star_field.h>
#include <starbench/statistics.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

/// Runs an engine call with the GIL released, with progress 0 before.
template <typename Work> void run_field_call(ProgressBridge& bridge, const Work& work) {
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        work();
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
}

py::object number_or_none(double value) {
    return std::isfinite(value) ? py::object(py::float_(value)) : py::object(py::none());
}

bool is_path(const py::handle& object) {
    return py::isinstance<py::str>(object) || py::hasattr(object, "__fspath__");
}

/// The image of an argument: loaded from a path inside the engine call, or copied now.
struct ImageSource {
    std::optional<std::filesystem::path> path;
    std::optional<Image> image;

    explicit ImageSource(const py::object& source) {
        if (is_path(source)) {
            path = source.cast<std::filesystem::path>();
        } else {
            image = image_value(source);
        }
    }
    const Image& get() {
        if (!image) {
            image = load_image(*path);
        }
        return *image;
    }
};

StarDetectionOptions detection(const std::string& profile, const py::object& beta, double faintest,
                               double largest) {
    StarDetectionOptions options;
    options.faintest = faintest;
    options.largest = largest;
    if (profile == "gaussian") {
        options.profile = StarProfile::gaussian;
    } else if (profile == "moffat") {
        options.profile = StarProfile::moffat;
    } else {
        throw ParameterError("profile", "unknown profile '" + profile +
                                            "'; use 'gaussian' or "
                                            "'moffat'");
    }
    if (!beta.is_none()) {
        if (options.profile != StarProfile::moffat) {
            throw ParameterError("beta", "beta needs the profile 'moffat'");
        }
        options.moffat_beta = beta.cast<double>();
    }
    return options;
}

const char* use_name(StarUse use) {
    switch (use) {
    case StarUse::used:
        return "used";
    case StarUse::saturated:
        return "saturated";
    case StarUse::faint:
        return "faint";
    case StarUse::crowded:
        return "crowded";
    case StarUse::edge:
        return "edge";
    case StarUse::poor_fit:
        break;
    }
    return "poor_fit";
}

const char* kind_name(FieldFindingKind kind) {
    switch (kind) {
    case FieldFindingKind::tilt:
        return "tilt";
    case FieldFindingKind::curvature:
        return "curvature";
    case FieldFindingKind::two_sides:
        return "two_sides";
    case FieldFindingKind::shared_elongation:
        return "shared_elongation";
    case FieldFindingKind::radial_elongation:
        return "radial_elongation";
    case FieldFindingKind::tangential_elongation:
        break;
    }
    return "tangential_elongation";
}

py::dict spread_dict(const StarSpread& spread) {
    py::dict entry;
    entry["count"] = spread.count;
    entry["median"] = number_or_none(spread.median);
    entry["mean"] = number_or_none(spread.mean);
    entry["deviation"] = number_or_none(spread.deviation);
    entry["minimum"] = number_or_none(spread.minimum);
    entry["maximum"] = number_or_none(spread.maximum);
    return entry;
}

py::dict summary_dict(const StarFieldReport& report, const std::optional<ImagePixelScale>& scale) {
    const StarFieldSummary& summary = report.summary;
    py::dict entry;
    entry["found"] = summary.found;
    entry["fitted"] = summary.fitted;
    entry["rejected"] = summary.rejected;
    entry["used"] = summary.used;
    entry["saturated"] = summary.saturated;
    entry["faint"] = summary.faint;
    entry["crowded"] = summary.crowded;
    entry["edge"] = summary.edge;
    entry["poor_fit"] = summary.poor_fit;
    entry["fwhm"] = spread_dict(summary.fwhm);
    entry["fwhm_major"] = spread_dict(summary.fwhm_major);
    entry["eccentricity"] = spread_dict(summary.eccentricity);
    entry["axis_ratio"] = spread_dict(summary.axis_ratio);
    entry["hfd"] = spread_dict(summary.hfd);
    entry["beta"] = spread_dict(summary.beta);
    entry["residual"] = spread_dict(summary.residual);
    entry["background"] = number_or_none(summary.background);
    entry["noise"] = number_or_none(summary.noise);
    entry["weight"] = number_or_none(frame_star_weight(report.measurement, summary));
    entry["arcsec_per_pixel"] = scale ? number_or_none(scale->arcsec_per_pixel) : py::none();
    entry["scale_source"] = scale ? py::object(py::str(scale->source)) : py::none();
    return entry;
}

py::dict stars_dict(const StarFieldReport& report) {
    const std::vector<MeasuredStar>& stars = report.measurement.stars;
    const std::size_t count = stars.size();
    const auto column = [&](double MeasuredStar::*member) {
        py::array_t<double> values(static_cast<py::ssize_t>(count));
        auto view = values.mutable_unchecked<1>();
        for (std::size_t i = 0; i < count; ++i) {
            view(static_cast<py::ssize_t>(i)) = stars[i].*member;
        }
        return values;
    };
    const auto flags = [&](bool MeasuredStar::*member) {
        py::array_t<bool> values(static_cast<py::ssize_t>(count));
        auto view = values.mutable_unchecked<1>();
        for (std::size_t i = 0; i < count; ++i) {
            view(static_cast<py::ssize_t>(i)) = stars[i].*member;
        }
        return values;
    };
    py::list uses;
    for (const StarUse use : report.summary.uses) {
        uses.append(use_name(use));
    }
    py::dict entry;
    entry["x"] = column(&MeasuredStar::x);
    entry["y"] = column(&MeasuredStar::y);
    entry["flux"] = column(&MeasuredStar::flux);
    entry["amplitude"] = column(&MeasuredStar::amplitude);
    entry["background"] = column(&MeasuredStar::background);
    entry["fwhm"] = column(&MeasuredStar::fwhm);
    entry["fwhm_major"] = column(&MeasuredStar::fwhm_major);
    entry["fwhm_minor"] = column(&MeasuredStar::fwhm_minor);
    entry["elongation"] = column(&MeasuredStar::elongation);
    entry["eccentricity"] = column(&MeasuredStar::eccentricity);
    entry["angle"] = column(&MeasuredStar::angle);
    entry["hfd"] = column(&MeasuredStar::hfd);
    entry["beta"] = column(&MeasuredStar::beta);
    entry["residual"] = column(&MeasuredStar::residual);
    entry["signal_to_noise"] = column(&MeasuredStar::signal_to_noise);
    entry["saturated"] = flags(&MeasuredStar::saturated);
    entry["crowded"] = flags(&MeasuredStar::crowded);
    entry["edge"] = flags(&MeasuredStar::edge);
    entry["use"] = std::move(uses);
    return entry;
}

py::list zones_list(const std::vector<ZoneFigures>& zones) {
    py::list list;
    for (const ZoneFigures& zone : zones) {
        py::dict entry;
        entry["left"] = zone.zone.left;
        entry["top"] = zone.zone.top;
        entry["width"] = zone.zone.width;
        entry["height"] = zone.zone.height;
        entry["stars"] = zone.stars;
        entry["fwhm"] = number_or_none(zone.fwhm);
        entry["eccentricity"] = number_or_none(zone.eccentricity);
        entry["hfd"] = number_or_none(zone.hfd);
        list.append(std::move(entry));
    }
    return list;
}

py::dict evaluation_dict(const StarFieldEvaluation& evaluation) {
    py::dict entry;
    entry["stars"] = evaluation.stars;
    entry["judged"] = evaluation.judged;
    entry["problem"] = evaluation.problem;
    entry["median_fwhm"] = number_or_none(evaluation.median_fwhm);
    entry["scatter"] = number_or_none(evaluation.scatter);
    entry["centre_fwhm"] = number_or_none(evaluation.centre_fwhm);
    py::list corners;
    for (const double corner : evaluation.corner_fwhm) {
        corners.append(number_or_none(corner));
    }
    entry["corner_fwhm"] = std::move(corners);
    entry["tilt"] = number_or_none(evaluation.tilt);
    entry["tilt_error"] = number_or_none(evaluation.tilt_error);
    entry["tilt_direction"] = number_or_none(evaluation.tilt_direction);
    entry["curvature"] = number_or_none(evaluation.curvature);
    entry["curvature_error"] = number_or_none(evaluation.curvature_error);
    entry["two_sides"] = number_or_none(evaluation.two_sides);
    entry["two_sides_error"] = number_or_none(evaluation.two_sides_error);
    entry["two_sides_direction"] = number_or_none(evaluation.two_sides_direction);
    entry["shared_elongation"] = number_or_none(evaluation.shared_elongation);
    entry["shared_error"] = number_or_none(evaluation.shared_error);
    entry["shared_direction"] = number_or_none(evaluation.shared_direction);
    entry["radial_elongation"] = number_or_none(evaluation.radial_elongation);
    entry["radial_error"] = number_or_none(evaluation.radial_error);
    py::list findings;
    for (const FieldFinding& finding : evaluation.findings) {
        py::dict found;
        found["kind"] = kind_name(finding.kind);
        found["strength"] = finding.strength == FindingStrength::strong ? "strong" : "slight";
        found["size"] = finding.size;
        found["share"] = number_or_none(finding.share);
        found["direction"] = number_or_none(finding.direction);
        findings.append(std::move(found));
    }
    entry["findings"] = std::move(findings);
    entry["verdict"] = evaluation.verdict;
    return entry;
}

py::dict inspect(const py::object& source, const std::string& profile, const py::object& beta,
                 double faintest, double largest, std::size_t grid, long long threads,
                 const ProgressObject& progress) {
    StarFieldOptions options;
    options.detection = detection(profile, beta, faintest, largest);
    options.grid = grid;
    const CallOptions call_settings = call_options(threads, progress);
    ImageSource image(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    StarFieldReport report;
    std::optional<ImagePixelScale> scale;
    run_field_call(bridge, [&] {
        const Image& pixels = image.get();
        report = inspect_star_field(pixels, options, context);
        scale = find_pixel_scale(pixels.metadata());
    });
    py::dict result;
    result["width"] = report.measurement.width;
    result["height"] = report.measurement.height;
    result["profile"] = profile;
    result["summary"] = summary_dict(report, scale);
    result["zones"] = zones_list(report.zones);
    result["evaluation"] = evaluation_dict(report.evaluation);
    result["stars"] = stars_dict(report);
    bridge.report(1.0);
    return result;
}

py::tuple mosaic(const py::object& source, std::size_t grid, std::size_t crop_size,
                 std::size_t magnify, std::size_t reduce, std::size_t separation, bool stretch,
                 long long threads, const ProgressObject& progress) {
    MosaicOptions options;
    options.grid = grid;
    options.crop_size = crop_size;
    options.magnify = magnify;
    options.reduce = reduce;
    options.separation = separation;
    const CallOptions call_settings = call_options(threads, progress);
    ImageSource image(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Mosaic made;
    run_field_call(bridge, [&] {
        const Image& pixels = image.get();
        std::vector<DisplayTransfer> transfers;
        if (stretch) {
            transfers = suggest_display_transfers(image_statistics(pixels, {}, context));
            transfers.resize(display_channel_count(pixels));
        }
        made = make_mosaic(pixels, transfers, options, context);
    });
    py::list crops;
    for (std::size_t k = 0; k < made.crops.size(); ++k) {
        py::dict entry;
        entry["left"] = made.crops[k].left;
        entry["top"] = made.crops[k].top;
        entry["width"] = made.crops[k].width;
        entry["height"] = made.crops[k].height;
        entry["mosaic_x"] = made.places[k][0];
        entry["mosaic_y"] = made.places[k][1];
        crops.append(std::move(entry));
    }
    py::object result = py::cast(std::make_unique<PyImage>(std::move(made.image)));
    bridge.report(1.0);
    return py::make_tuple(std::move(result), std::move(crops));
}

} // namespace

void register_star_field(py::module_& m) {
    m.def(
        "inspect_stars", &inspect, py::arg("image"), py::kw_only(), py::arg("profile") = "gaussian",
        py::arg("beta") = py::none(), py::arg("faintest") = 5.0, py::arg("largest") = 16.0,
        py::arg("grid") = 3, py::arg("threads") = 0, py::arg("progress") = py::none(),
        with_credits(
            "Measures the stars of an image (a starbench.Image, an array, or the path of an image "
            "file) and tells what they say about the image and the optics; changes nothing. Stars "
            "are found as by measure_stars (faintest, largest) and fitted with an elliptical "
            "profile: 'gaussian' or 'moffat' (beta None: fitted per star; else fixed, 1.5 to "
            "10).\n\n"
            "Returns a dict: 'width', 'height', 'profile'; 'summary' with the counts 'found', "
            "'fitted', 'rejected' (hot pixels, cosmic ray hits, failed fits), 'used', and the "
            "stars "
            "left out by the first reason that applies: 'saturated', 'faint' (signal to noise "
            "below 10), 'crowded' (a neighbour within 2 x FWHM), 'edge', 'poor_fit'; the spreads "
            "(dicts of 'count', 'median', 'mean', 'deviation' (1.4826 MAD), 'minimum', 'maximum') "
            "of 'fwhm' (pixels, geometric mean of the axes), 'fwhm_major', 'eccentricity' "
            "(sqrt(1 - (b/a)^2)), 'axis_ratio' (b/a), 'hfd' (half flux diameter), 'beta' and "
            "'residual'; 'background', 'noise', 'weight' ((S / (noise x FWHM))^2, for comparing "
            "frames), 'arcsec_per_pixel' and 'scale_source' (None without a scale in the header). "
            "'zones': per zone of a grid x grid grid (2 to 9), row by row from the top left, "
            "'left', 'top', 'width', 'height', 'stars', 'fwhm', 'eccentricity', 'hfd'. "
            "'evaluation': the fit of FWHM over the field and of the elongations: 'stars', "
            "'judged', 'problem', 'median_fwhm', 'scatter', 'centre_fwhm', 'corner_fwhm' (top "
            "left, top right, bottom left, bottom right), 'tilt' (best to worst corner, pixels), "
            "'tilt_error', 'tilt_direction' (degrees from the x axis towards y, where the stars "
            "grow), 'curvature' (how much wider the stars are at the corners than at the centre, "
            "without the tilt and the difference of two sides), 'curvature_error', 'two_sides', "
            "'two_sides_error', 'two_sides_direction', 'shared_elongation', 'shared_error', "
            "'shared_direction', 'radial_elongation' (negative: tangential), 'radial_error', "
            "'findings' (dicts of 'kind', 'strength', 'size', 'share', 'direction') and "
            "'verdict' (plain English). 'stars': numpy arrays per star, brightest first: 'x', "
            "'y', 'flux', 'amplitude', 'background', 'fwhm', 'fwhm_major', 'fwhm_minor', "
            "'elongation', 'eccentricity', 'angle', 'hfd', 'beta', 'residual', "
            "'signal_to_noise', 'saturated', 'crowded', 'edge', and 'use' (a list of 'used', "
            "'saturated', 'faint', 'crowded', 'edge' or 'poor_fit').\n\n"
            "One frame in focus cannot tell on which side of the focus a part of the field lies. "
            "Raises ParameterError and ImageIoError. Releases the GIL; progress and Ctrl-C work "
            "as for processes.",
            star_field_credits()));
    m.def("star_mosaic", &mosaic, py::arg("image"), py::kw_only(), py::arg("grid") = 3,
          py::arg("crop_size") = 256, py::arg("magnify") = 1, py::arg("reduce") = 1,
          py::arg("separation") = 4, py::arg("stretch") = true, py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "A mosaic of grid x grid crops (2 to 9) of crop_size pixels square (16 to 4096) from "
          "evenly "
          "spaced places of an image, the first and last at its edges (for 3: the corners, the "
          "middles of the edges and the centre), each magnified or reduced by 1 to 8 (one of "
          "them 1), separation pixels apart (0 to 64). With stretch the crops show the display "
          "stretch that makes a linear image visible; without it the values as they are.\n\n"
          "Returns (image, crops): a new starbench.Image (one channel, or three) and per crop a "
          "dict of 'left', 'top', 'width', 'height' (in the image) and 'mosaic_x', 'mosaic_y' "
          "(where it starts in the mosaic). Raises ParameterError and ImageIoError.");
}

} // namespace starbench::python
