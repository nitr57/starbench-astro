// SPDX-License-Identifier: GPL-3.0-or-later

// Stars and registration from Python: measuring the stars of an image, registering frames onto
// a reference (Star Alignment) and aligning one image onto another. All run with the GIL
// released and return their results as dicts. See module.cpp for the rules on engine calls,
// progress and cancellation.

#include "binding.h"

#include <starbench/image_io.h>
#include <starbench/layer_transform.h>
#include <starbench/registration.h>
#include <starbench/star_measurement.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

/// Runs an engine call with the GIL released, with progress 0 before.
template <typename Work> void run_engine_call(ProgressBridge& bridge, const Work& work) {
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
    return std::isnan(value) ? py::object(py::none()) : py::object(py::float_(value));
}

/// The summary of a measurement, without its stars.
void add_summary(py::dict& entry, const StarMeasurement& measurement) {
    entry["rejected"] = measurement.rejected;
    entry["saturated"] = measurement.saturated;
    entry["measured"] = measurement.measured;
    entry["median_fwhm"] = number_or_none(measurement.median_fwhm);
    entry["median_elongation"] = number_or_none(measurement.median_elongation);
    entry["background"] = number_or_none(measurement.background);
    entry["noise"] = measurement.noise;
}

py::dict stars_dict(const StarMeasurement& measurement) {
    const std::size_t count = measurement.stars.size();
    const auto column = [&](double MeasuredStar::*member) {
        py::array_t<double> values(static_cast<py::ssize_t>(count));
        auto view = values.mutable_unchecked<1>();
        for (std::size_t i = 0; i < count; ++i) {
            view(static_cast<py::ssize_t>(i)) = measurement.stars[i].*member;
        }
        return values;
    };
    py::array_t<bool> saturated(static_cast<py::ssize_t>(count));
    auto flags = saturated.mutable_unchecked<1>();
    for (std::size_t i = 0; i < count; ++i) {
        flags(static_cast<py::ssize_t>(i)) = measurement.stars[i].saturated;
    }
    py::dict stars;
    stars["x"] = column(&MeasuredStar::x);
    stars["y"] = column(&MeasuredStar::y);
    stars["flux"] = column(&MeasuredStar::flux);
    stars["amplitude"] = column(&MeasuredStar::amplitude);
    stars["background"] = column(&MeasuredStar::background);
    stars["fwhm"] = column(&MeasuredStar::fwhm);
    stars["elongation"] = column(&MeasuredStar::elongation);
    stars["angle"] = column(&MeasuredStar::angle);
    stars["signal_to_noise"] = column(&MeasuredStar::signal_to_noise);
    stars["saturated"] = std::move(saturated);
    py::dict result;
    result["width"] = measurement.width;
    result["height"] = measurement.height;
    result["count"] = count;
    add_summary(result, measurement);
    result["stars"] = std::move(stars);
    return result;
}

/// Whether a Python object names a file: a str or an os.PathLike.
bool is_path(const py::handle& object) {
    return py::isinstance<py::str>(object) || py::hasattr(object, "__fspath__");
}

py::dict measure(const py::object& source, double faintest, double largest, long long threads,
                 const ProgressObject& progress) {
    StarDetectionOptions options;
    options.faintest = faintest;
    options.largest = largest;
    const CallOptions call_settings = call_options(threads, progress);
    std::optional<std::filesystem::path> path;
    std::optional<Image> image;
    if (is_path(source)) {
        path = source.cast<std::filesystem::path>();
    } else {
        image = image_value(source);
    }
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    StarMeasurement measurement;
    run_engine_call(bridge, [&] {
        if (path) {
            image = load_image(*path);
        }
        measurement = starbench::measure_stars(*image, options, context);
    });
    py::dict result = stars_dict(measurement);
    bridge.report(1.0);
    return result;
}

std::string status_text(RegisteredFrame::Status status) {
    switch (status) {
    case RegisteredFrame::Status::registered:
        return "registered";
    case RegisteredFrame::Status::failed:
        return "failed";
    case RegisteredFrame::Status::rejected:
        return "rejected";
    case RegisteredFrame::Status::not_started:
        break;
    }
    return "not_started";
}

py::tuple matrix_tuple(const FrameTransform& transform) {
    const auto& m = transform.matrix;
    return py::make_tuple(py::make_tuple(m[0], m[1], m[2]), py::make_tuple(m[3], m[4], m[5]),
                          py::make_tuple(m[6], m[7], m[8]));
}

py::object distortion_dict(const FrameTransform& transform) {
    if (!transform.distortion) {
        return py::none();
    }
    const DistortionModel& model = *transform.distortion;
    py::dict result;
    result["nodes"] = model.nodes.size();
    result["largest"] = model.largest;
    result["smoothing"] = model.smoothing;
    return result;
}

/// The keys of a transformation found by matching stars.
void add_match(py::dict& entry, const StarMatch& match, const TransformSummary& summary) {
    entry["model"] = std::string(transform_model_identifier(match.transform.model));
    entry["matrix"] = matrix_tuple(match.transform);
    entry["distortion"] = distortion_dict(match.transform);
    entry["pairs"] = match.pairs.size();
    entry["rms_residual"] = match.rms_residual;
    entry["rms_without_distortion"] = match.rms_without_distortion;
    entry["max_residual"] = match.max_residual;
    entry["shift_x"] = summary.shift_x;
    entry["shift_y"] = summary.shift_y;
    entry["rotation"] = summary.rotation;
    entry["scale"] = summary.scale;
    entry["mirrored"] = summary.mirrored;
}

py::dict registration_report(const RegistrationReport& report) {
    py::list frames;
    for (const RegisteredFrame& frame : report.frames) {
        py::dict entry;
        entry["input"] = py::cast(frame.input);
        entry["output"] = py::cast(frame.output);
        entry["status"] = status_text(frame.status);
        entry["error"] =
            frame.error.empty() ? py::object(py::none()) : py::object(py::str(frame.error));
        entry["is_reference"] = frame.is_reference;
        entry["stars"] =
            frame.measured ? py::object(py::int_(frame.star_count)) : py::object(py::none());
        if (frame.measured) {
            add_summary(entry, frame.stars);
        }
        const bool registered = frame.status == RegisteredFrame::Status::registered;
        if (registered) {
            entry["model"] = std::string(transform_model_identifier(frame.transform.model));
            entry["matrix"] = matrix_tuple(frame.transform);
            entry["distortion"] = distortion_dict(frame.transform);
            entry["pairs"] = frame.pairs;
            entry["rms_residual"] = frame.rms_residual;
            entry["rms_without_distortion"] = frame.rms_without_distortion;
            entry["max_residual"] = frame.max_residual;
            entry["shift_x"] = frame.summary.shift_x;
            entry["shift_y"] = frame.summary.shift_y;
            entry["rotation"] = frame.summary.rotation;
            entry["scale"] = frame.summary.scale;
            entry["mirrored"] = frame.summary.mirrored;
            if (!frame.channels.empty()) {
                py::list channels;
                for (const ChannelAlignment& channel : frame.channels) {
                    py::dict own;
                    own["fit"] = std::string(channel_fit_identifier(channel.fit));
                    own["shift_x"] = channel.shift_x;
                    own["shift_y"] = channel.shift_y;
                    own["scale"] = channel.scale;
                    own["shift_error"] = channel.shift_error;
                    own["scale_error"] = channel.scale_error;
                    own["stars"] = channel.stars;
                    own["pairs"] = channel.pairs;
                    own["rms_residual"] = channel.rms_residual;
                    channels.append(std::move(own));
                }
                entry["channels"] = std::move(channels);
            } else {
                entry["channels"] = py::none();
            }
        }
        entry["warnings"] = py::cast(frame.warnings);
        frames.append(std::move(entry));
    }
    py::dict result;
    if (report.reference.empty()) {
        result["reference"] = py::none();
    } else {
        result["reference"] = py::cast(report.reference);
    }
    result["reference_index"] = report.reference_index
                                    ? py::object(py::int_(*report.reference_index))
                                    : py::object(py::none());
    result["reference_reason"] = report.reference_reason;
    py::dict reference_stars;
    reference_stars["stars"] = report.reference_star_count;
    add_summary(reference_stars, report.reference_stars);
    result["reference_stars"] = std::move(reference_stars);
    result["frames"] = std::move(frames);
    result["registered"] = report.registered;
    result["failed"] = report.failed;
    result["rejected"] = report.rejected;
    result["record"] =
        report.record.empty() ? py::object(py::none()) : py::object(py::cast(report.record));
    result["device"] = report.device;
    result["device_frames"] = report.device_frames;
    result["device_note"] = report.device_note;
    result["warnings"] = py::cast(report.warnings);
    return result;
}

/// The options of matching and resampling that register_frames and align_image share.
RegistrationOptions alignment_options(const std::string& model, const std::string& interpolation,
                                      double faintest, double largest, long long minimum_pairs,
                                      double match_radius, double scale_tolerance,
                                      bool allow_mirrored, bool distortion, double ringing_limit) {
    RegistrationOptions options;
    if (const auto value = transform_model_from_identifier(model)) {
        options.matching.model = *value;
    } else {
        throw ParameterError("model", "unknown value '" + model +
                                          "'; use 'similarity', 'affine' or "
                                          "'projective'");
    }
    if (const auto value = find_interpolation(interpolation)) {
        options.interpolation = *value;
    } else {
        throw ParameterError("interpolation", "unknown value '" + interpolation +
                                                  "'; use 'lanczos3', 'bicubic', 'bilinear' or "
                                                  "'nearest'");
    }
    options.detection.faintest = faintest;
    options.detection.largest = largest;
    if (minimum_pairs < 0) {
        throw ParameterError("minimum_pairs", "the number of pairs must be 0 or more, not " +
                                                  std::to_string(minimum_pairs));
    }
    options.matching.minimum_pairs = static_cast<std::size_t>(minimum_pairs);
    options.matching.match_radius = match_radius;
    options.matching.scale_tolerance = scale_tolerance;
    options.matching.allow_mirrored = allow_mirrored;
    options.matching.distortion = distortion;
    options.ringing_limit = ringing_limit;
    return options;
}

py::dict register_list(const std::vector<std::filesystem::path>& frames,
                       const std::filesystem::path& output_directory,
                       const std::optional<std::filesystem::path>& reference,
                       const std::string& model, const std::string& interpolation, double faintest,
                       double largest, long long minimum_pairs, double match_radius,
                       double scale_tolerance, bool allow_mirrored, bool distortion,
                       bool align_channels, double ringing_limit, long long minimum_stars,
                       double maximum_fwhm_ratio, double maximum_elongation, double maximum_rms,
                       const std::optional<std::filesystem::path>& record, bool transforms_only,
                       const std::optional<std::string>& format, const std::string& suffix,
                       bool overwrite, bool stop_on_error, long long memory_budget,
                       const DeviceObject& device_object, long long threads,
                       const ProgressObject& progress) {
    RegistrationOptions options =
        alignment_options(model, interpolation, faintest, largest, minimum_pairs, match_radius,
                          scale_tolerance, allow_mirrored, distortion, ringing_limit);
    options.reference = reference;
    options.align_channels = align_channels;
    if (minimum_stars < 0) {
        throw ParameterError("minimum_stars", "the number of stars must be 0 or more, not " +
                                                  std::to_string(minimum_stars));
    }
    options.acceptance.minimum_stars = static_cast<std::size_t>(minimum_stars);
    options.acceptance.maximum_fwhm_ratio = maximum_fwhm_ratio;
    options.acceptance.maximum_elongation = maximum_elongation;
    options.acceptance.maximum_rms_residual = maximum_rms;

    RegistrationOutput output;
    if (record) {
        output.record = *record;
    }
    output.write_images = !transforms_only;
    output.directory = output_directory;
    output.suffix = suffix;
    if (format) {
        if (*format == "fits") {
            output.format = FileFormat::fits;
        } else if (*format == "xisf") {
            output.format = FileFormat::xisf;
        } else {
            throw ParameterError("format", "unknown format '" + *format +
                                               "'; use 'fits' or 'xisf' (or None)");
        }
    }
    output.overwrite = overwrite;
    output.stop_on_error = stop_on_error;
    if (memory_budget < 1) {
        throw ParameterError("memory_budget", "the memory budget must be at least 1 byte, not " +
                                                  std::to_string(memory_budget));
    }
    output.memory_budget = static_cast<std::size_t>(memory_budget);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call, also if the device object is closed meanwhile, and released before
    // the call is unregistered, so that the interpreter's shutdown finds no device in use.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    RegistrationReport report;
    run_engine_call(bridge,
                    [&] { report = starbench::register_frames(frames, options, output, context); });
    py::dict result = registration_report(report);
    bridge.report(1.0);
    return result;
}

py::dict align(const py::object& reference, const py::object& source, const std::string& model,
               const std::string& interpolation, double faintest, double largest,
               long long minimum_pairs, double match_radius, double scale_tolerance,
               bool allow_mirrored, bool distortion, double ringing_limit, long long threads,
               const ProgressObject& progress) {
    const RegistrationOptions options =
        alignment_options(model, interpolation, faintest, largest, minimum_pairs, match_radius,
                          scale_tolerance, allow_mirrored, distortion, ringing_limit);
    const Image target = image_value(reference);
    const Image image = image_value(source);
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    std::optional<ImageAlignment> aligned;
    run_engine_call(bridge,
                    [&] { aligned = starbench::align_image(target, image, options, context); });
    py::dict result;
    add_match(result, aligned->match, aligned->summary);
    py::dict reference_stars;
    reference_stars["stars"] = aligned->reference_star_count;
    add_summary(reference_stars, aligned->reference_stars);
    result["reference_stars"] = std::move(reference_stars);
    py::dict image_stars;
    image_stars["stars"] = aligned->image_star_count;
    add_summary(image_stars, aligned->image_stars);
    result["image_stars"] = std::move(image_stars);
    result["warnings"] = py::cast(aligned->warnings);
    result["image"] = py::cast(std::make_unique<PyImage>(std::move(aligned->image)));
    bridge.report(1.0);
    return result;
}

} // namespace

void register_registration(py::module_& m) {
    m.def("measure_stars", &measure, py::arg("image"), py::kw_only(), py::arg("faintest") = 5.0,
          py::arg("largest") = 16.0, py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Finds and measures the stars of an image: a starbench.Image, an array of shape "
          "(height, width) or (channels, height, width), or the path of an image file (str or "
          "os.PathLike). Stars are found as the process star_selection finds them (faintest: how "
          "far above the noise a star must stand, in noise widths, 2 to 100; largest: the size "
          "in pixels beyond which spots count as extended objects, unless they are round as a "
          "bright star or thin as its spikes, 4 to 128) and measured by "
          "fitting an elliptical Gaussian to each.\n\n"
          "Returns a dict: 'width', 'height', 'count' (stars), 'rejected' (spots as sharp as a "
          "pixel, such as hot pixels and cosmic ray hits, or that could not be fitted), "
          "'saturated', 'measured' (the stars the medians are taken over: unsaturated, signal to "
          "noise ratio of at least 10), 'median_fwhm' and 'median_elongation' (None without "
          "stars), 'background' (the median brightness), 'noise' (of one pixel) and 'stars', a "
          "dict of numpy arrays, brightest first: 'x', 'y' (x to the right, y downwards, the "
          "centre of the top left pixel at 0.5, 0.5), 'flux', 'amplitude', 'background', "
          "'fwhm' (pixels), 'elongation' (longest over shortest axis), 'angle' (of the longest "
          "axis, degrees), 'signal_to_noise' and 'saturated' (bool).\n\n"
          "Raises ParameterError for options outside their ranges and ImageIoError for a file "
          "that cannot be read. Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def("register_frames", &register_list, py::arg("frames"), py::arg("output_directory"),
          py::kw_only(), py::arg("reference") = py::none(), py::arg("model") = "projective",
          py::arg("interpolation") = "lanczos3", py::arg("faintest") = 5.0,
          py::arg("largest") = 16.0, py::arg("minimum_pairs") = 6, py::arg("match_radius") = 3.0,
          py::arg("scale_tolerance") = 0.1, py::arg("allow_mirrored") = false,
          py::arg("distortion") = false, py::arg("align_channels") = false,
          py::arg("ringing_limit") = 0.3, py::arg("minimum_stars") = 0,
          py::arg("maximum_fwhm_ratio") = 0.0, py::arg("maximum_elongation") = 0.0,
          py::arg("maximum_rms") = 0.0, py::arg("record") = py::none(),
          py::arg("transforms_only") = false, py::arg("format") = py::none(),
          py::arg("suffix") = "_registered", py::arg("overwrite") = false,
          py::arg("stop_on_error") = false,
          py::arg("memory_budget") = static_cast<long long>(default_frame_memory_budget()),
          py::arg("device") = py::none(), py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Registers image files onto a reference by their stars and writes each result into "
          "output_directory (made if needed), named after its input with the suffix and the "
          "extension of format ('fits' or 'xisf'; None for the input's if it is one of them, "
          "else FITS), as 32-bit floating point with the input's keywords and HISTORY entries "
          "with the transformation.\n\n"
          "reference is one of the frames or another file; None chooses the frame with the "
          "smallest median FWHM among those with at least three quarters of the most stars. The "
          "stars (faintest, largest, as for measure_stars) of each frame are matched with the "
          "reference's by similar triangles, whatever the shift and rotation, with a scale that "
          "differs by at most scale_tolerance, mirrored only with allow_mirrored. model "
          "('similarity', 'affine' or 'projective', which means projective where the stars show "
          "perspective and affine elsewhere) is fitted to all pairs, at least "
          "minimum_pairs, paired within match_radius pixels at first; with distortion a "
          "thin-plate spline follows the distortion the stars show beyond the matrix, kept only "
          "where it predicts pairs it was not fitted to better. The output frames share the "
          "reference grid. Set interpolation to 'lanczos3', 'bicubic', 'bilinear' or "
          "'nearest'. ringing_limit (0 to 1, 0.3 by default) narrows the range bicubic and "
          "lanczos3 are limited to towards the four nearest samples (more along an axis "
          "reduced by 2 or more), against dark rings next "
          "to bright stars, and the light that limit changes is given back to the pixels near "
          "by, so that the stars keep their light; pixels without a source are NaN. The results "
          "do not depend on memory_budget or threads.\n\n"
          "device (a GpuDevice, or None for the CPU) resamples the frames with 'lanczos3' and "
          "'bicubic'; the results are the same, bit for bit, as on the CPU. The CPU does it where "
          "the device cannot do it exactly (without fast 64-bit floating point), has too "
          "little memory or fails, and for frames whose scale reduces them by 2 or more; the "
          "report's 'device_note' says so. Reading, measuring, matching and writing run on the "
          "CPU.\n\n"
          "With align_channels the red, green and blue of colour frames are aligned each by "
          "itself onto the reference's green, or onto the stars of a mono reference, against the "
          "dispersion of the air and the lateral colour of the optics: a shift and a scale of each "
          "channel against the "
          "frame's transformation are fitted to the stars of the channel (the shift alone from "
          "fewer than 8 pairs) and each channel is resampled once with its own transformation, "
          "the reference's red and blue too; a channel with fewer pairs than minimum_pairs "
          "keeps the frame's transformation, with a warning. Mono frames are aligned as a "
          "whole.\n\n"
          "Frames are rejected (left out, with the reason in 'error') with fewer stars than "
          "minimum_stars, a median FWHM above maximum_fwhm_ratio times the reference's, a "
          "median elongation above maximum_elongation or a residual (RMS, pixels) above "
          "maximum_rms; 0 sets no limit. record names a registration record (JSON, "
          "docs/formats/registration-record.md; relative to output_directory) that keeps the "
          "transformations; with transforms_only no image is written and record is needed.\n\n"
          "Returns a dict: 'reference' (a path), 'reference_index' (None if it is not one of the "
          "frames), 'reference_reason', 'reference_stars' (its 'stars', 'median_fwhm', ...), "
          "'frames' (per frame a dict of 'input', 'output', 'status' ('registered', 'failed', "
          "'rejected' or 'not_started'), 'error', 'is_reference', 'stars', 'rejected', "
          "'saturated', 'measured', 'median_fwhm', 'median_elongation', 'background', 'noise', "
          "and for a registered frame 'model', 'matrix' (3 x 3, from reference to frame "
          "coordinates), 'distortion' (None, or a dict of 'nodes', 'largest' (pixels) and "
          "'smoothing'), 'pairs', 'rms_residual', 'rms_without_distortion', 'max_residual' "
          "(pixels), 'shift_x', 'shift_y', 'rotation' (degrees, clockwise), 'scale' and "
          "'mirrored', 'channels' (None, or with align_channels for a colour frame a list of "
          "red, green and blue, each a dict of 'fit' ('shift_and_scale', 'shift' or 'none'), "
          "'shift_x', 'shift_y' (pixels of the frame), 'scale' (about the frame's centre), "
          "'shift_error', 'scale_error', 'stars', 'pairs' and 'rms_residual'), and "
          "'warnings'), 'registered', 'failed', 'rejected', 'record' (a path "
          "or None), 'device' (the name of the GPU device that resampled frames, empty if none "
          "did), 'device_frames' (how many), 'device_note' (why the CPU resampled frames although "
          "a device was given, else empty) and 'warnings' about the whole run, such as stars of "
          "the reference that are undersampled (a median FWHM below 1.6 pixels). A frame "
          "that fails does not stop the others unless stop_on_error. Inputs are never overwritten; "
          "existing results only with overwrite. Raises ProcessError, "
          "ImageIoError or ParameterError for problems of the whole run. Releases the GIL; "
          "progress and Ctrl-C work as for processes.");
    m.def("align_image", &align, py::arg("reference"), py::arg("image"), py::kw_only(),
          py::arg("model") = "projective", py::arg("interpolation") = "lanczos3",
          py::arg("faintest") = 5.0, py::arg("largest") = 16.0, py::arg("minimum_pairs") = 6,
          py::arg("match_radius") = 3.0, py::arg("scale_tolerance") = 0.1,
          py::arg("allow_mirrored") = false, py::arg("distortion") = false,
          py::arg("ringing_limit") = 0.3, py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Aligns image onto reference by their stars, as register_frames aligns a frame onto "
          "its reference, with the same options: for channels or a luminance stacked on their "
          "own. Both are starbench.Image objects or arrays; neither is changed.\n\n"
          "Returns a dict: 'image' (a new starbench.Image on the reference's grid, with the "
          "image's keywords, the reference's world coordinates and HISTORY entries), 'model', "
          "'matrix', 'distortion', 'pairs', 'rms_residual', 'rms_without_distortion', "
          "'max_residual', 'shift_x', 'shift_y', 'rotation', 'scale', 'mirrored' as for "
          "register_frames, 'reference_stars' and 'image_stars' (their 'stars', 'median_fwhm', "
          "...) and 'warnings'. Raises ProcessError when the stars cannot be matched and "
          "ParameterError for options outside their ranges. Releases the GIL; progress and "
          "Ctrl-C work as for processes.");
}

} // namespace starbench::python
