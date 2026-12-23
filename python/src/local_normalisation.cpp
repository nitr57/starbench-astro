// SPDX-License-Identifier: GPL-3.0-or-later

// Local normalisation of registered frames from Python (starbench/local_normalisation.h): making
// the data of the frames, reading and applying them, and the star signal of a frame. Engine
// calls run with the GIL released; see module.cpp for the rules on progress and cancellation.

#include "binding.h"

#include <starbench/local_normalisation.h>

#include <pybind11/numpy.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

std::size_t count_argument(long long value, const char* name) {
    if (value < 0) {
        throw ParameterError(name, "must be 0 or more, not " + std::to_string(value));
    }
    return static_cast<std::size_t>(value);
}

py::list number_list(const std::vector<double>& values) {
    py::list list;
    for (const double value : values) {
        list.append(value);
    }
    return list;
}

StarSignalOptions star_options(double growth, long long most_stars, double saturation_level,
                               bool saturation_relative) {
    StarSignalOptions options;
    options.growth = growth;
    options.most_stars = count_argument(most_stars, "most_stars");
    options.saturation_level = saturation_level;
    options.saturation_relative = saturation_relative;
    return options;
}

std::string status_text(NormalisationStatus status) {
    switch (status) {
    case NormalisationStatus::normalised:
        return "normalised";
    case NormalisationStatus::invalid:
        return "invalid";
    case NormalisationStatus::failed:
        break;
    }
    return "failed";
}

py::object path_or_none(const std::filesystem::path& path) {
    return path.empty() ? py::object(py::none()) : py::cast(path);
}

py::dict data_dict(const LocalNormalisationData& data) {
    py::list channels;
    for (std::size_t c = 0; c < data.channels; ++c) {
        py::array_t<double> offsets(
            {static_cast<py::ssize_t>(data.rows), static_cast<py::ssize_t>(data.columns)});
        auto view = offsets.mutable_unchecked<2>();
        for (std::size_t row = 0; row < data.rows; ++row) {
            for (std::size_t column = 0; column < data.columns; ++column) {
                view(static_cast<py::ssize_t>(row), static_cast<py::ssize_t>(column)) =
                    data.offsets[c][row * data.columns + column];
            }
        }
        py::dict channel;
        channel["brightness"] = data.brightness[c];
        channel["brightness_slope"] = py::make_tuple(data.slope_x(c), data.slope_y(c));
        channel["brightness_change"] = data.brightness_change(c);
        channel["bias"] = data.bias[c];
        channel["stars"] = data.stars[c];
        channel["offsets"] = std::move(offsets);
        channels.append(std::move(channel));
    }
    py::dict entries;
    entries["frame"] = data.frame;
    entries["width"] = data.width;
    entries["height"] = data.height;
    entries["frame_fingerprint"] = data.frame_fingerprint;
    entries["reference"] = data.reference;
    entries["reference_identity"] = data.reference_identity;
    entries["scale"] = data.scale;
    entries["samples_per_scale"] = data.samples_per_scale;
    entries["valid"] = data.valid;
    entries["invalid_reason"] = data.invalid_reason;
    entries["program_version"] = data.program_version;
    entries["channels"] = std::move(channels);
    return entries;
}

py::dict report_dict(const LocalNormalisationReport& report) {
    py::list frames;
    for (const NormalisedFrame& frame : report.frames) {
        py::dict entry;
        entry["path"] = py::cast(frame.path);
        entry["status"] = status_text(frame.status);
        entry["message"] = frame.message;
        entry["weight"] = frame.weight;
        entry["brightness"] = number_list(frame.brightness);
        entry["brightness_change"] = number_list(frame.brightness_change);
        entry["stars"] = py::cast(frame.stars);
        entry["aperture_correction"] = number_list(frame.aperture_correction);
        entry["aperture_correction_error"] = number_list(frame.aperture_correction_error);
        entry["aperture_corrected"] = py::cast(frame.aperture_corrected);
        entry["offset_low"] = number_list(frame.offset_low);
        entry["offset_median"] = number_list(frame.offset_median);
        entry["offset_high"] = number_list(frame.offset_high);
        entry["outliers"] = number_list(frame.outliers);
        entry["data_file"] = path_or_none(frame.data_file);
        entry["normalised_file"] = path_or_none(frame.normalised_file);
        entry["warnings"] = py::cast(frame.warnings);
        frames.append(std::move(entry));
    }
    py::dict entries;
    entries["scale"] = report.scale;
    entries["grid"] = py::make_tuple(report.columns, report.rows);
    entries["reference"] = report.reference;
    entries["reference_identity"] = report.reference_identity;
    entries["reference_frames"] = py::cast(report.reference_frames);
    entries["reference_file"] = path_or_none(report.reference_file);
    entries["reference_stars"] = report.reference_stars;
    entries["device"] = report.device;
    entries["device_rows"] = report.device_rows;
    entries["device_cpu_pixels"] = report.device_cpu_pixels;
    entries["device_note"] = report.device_note;
    entries["frames"] = std::move(frames);
    entries["normalised"] = report.normalised;
    entries["invalid"] = report.invalid;
    entries["failed"] = report.failed;
    entries["warnings"] = py::cast(report.warnings);
    return entries;
}

template <typename Value, typename Parse>
Value choice_argument(const std::string& text, const char* name, Parse parse,
                      const std::vector<std::string_view>& allowed) {
    if (const auto value = parse(text)) {
        return *value;
    }
    std::string names;
    for (std::size_t i = 0; i < allowed.size(); ++i) {
        names += (i == 0 ? "'" : (i + 1 == allowed.size() ? " or '" : ", '")) +
                 std::string(allowed[i]) + "'";
    }
    throw ParameterError(name, "unknown value '" + text + "'; use " + names);
}

// The arguments of normalise_frames_locally beyond the frames, in the order of the signature.
struct NormaliseArguments {
    double scale;
    long long samples_per_scale;
    bool match_brightness;
    bool outlier_rejection;
    double frame_threshold;
    double reference_threshold;
    double lowest_usable;
    double highest_usable;
    long long hot_pixel_radius;
    long long fill_spacing;
    double faintest_star_snr;
    double rejection_limit;
    double growth;
    long long most_stars;
    double saturation_level;
    long long least_stars;
    std::string unmeasured_scale;
    py::object reference;
    long long reference_frames;
    std::string reference_criterion;
    std::optional<std::filesystem::path> reference_output;
    bool normalised_frames;
    std::string normalised_suffix;
    bool truncate;
    bool overwrite;
    long long memory_budget;
    std::optional<std::filesystem::path> temporary_directory;
};

LocalNormalisationOptions normalise_options(const NormaliseArguments& a) {
    LocalNormalisationOptions options;
    options.scale = a.scale;
    options.samples_per_scale = count_argument(a.samples_per_scale, "samples_per_scale");
    options.match_brightness = a.match_brightness;
    options.outlier_rejection = a.outlier_rejection;
    options.frame_threshold = a.frame_threshold;
    options.reference_threshold = a.reference_threshold;
    options.lowest_usable = a.lowest_usable;
    options.highest_usable = a.highest_usable;
    options.hot_pixel_radius = count_argument(a.hot_pixel_radius, "hot_pixel_radius");
    options.fill_spacing = count_argument(a.fill_spacing, "fill_spacing");
    options.faintest_star_snr = a.faintest_star_snr;
    options.rejection_limit = a.rejection_limit;
    options.stars = star_options(a.growth, a.most_stars, a.saturation_level, true);
    options.least_stars = count_argument(a.least_stars, "least_stars");
    options.unmeasured_scale =
        choice_argument<UnmeasuredScale>(a.unmeasured_scale, "unmeasured_scale",
                                         &unmeasured_scale_from, unmeasured_scale_identifiers());
    std::optional<NormalisationReference> kind;
    if (py::isinstance<py::str>(a.reference)) {
        kind = normalisation_reference_from(a.reference.cast<std::string>());
    }
    if (kind && *kind != NormalisationReference::file) {
        options.reference = *kind;
    } else {
        options.reference = NormalisationReference::file;
        options.reference_file = a.reference.cast<std::filesystem::path>();
    }
    options.reference_frames = count_argument(a.reference_frames, "reference_frames");
    options.reference_criterion = choice_argument<ReferenceCriterion>(
        a.reference_criterion, "reference_criterion", &reference_criterion_from,
        reference_criterion_identifiers());
    if (a.reference_output) {
        options.reference_output = *a.reference_output;
    }
    options.write_normalised_frames = a.normalised_frames;
    options.normalised_suffix = a.normalised_suffix;
    options.truncate = a.truncate;
    options.overwrite = a.overwrite;
    if (a.memory_budget < 1) {
        throw ParameterError("memory_budget", "the memory budget must be at least 1 byte, not " +
                                                  std::to_string(a.memory_budget));
    }
    options.memory_budget = static_cast<std::size_t>(a.memory_budget);
    if (a.temporary_directory) {
        options.temporary_directory = *a.temporary_directory;
    }
    return options;
}

py::dict
normalise(const std::vector<std::filesystem::path>& frames,
          const std::filesystem::path& output_directory, double scale, long long samples_per_scale,
          bool match_brightness, bool outlier_rejection, double frame_threshold,
          double reference_threshold, double lowest_usable, double highest_usable,
          long long hot_pixel_radius, long long fill_spacing, double faintest_star_snr,
          double rejection_limit, double growth, long long most_stars, double saturation_level,
          long long least_stars, const std::string& unmeasured_scale, const py::object& reference,
          long long reference_frames, const std::string& reference_criterion,
          const std::optional<std::filesystem::path>& reference_output, bool normalised_frames,
          const std::string& normalised_suffix, bool truncate, bool overwrite,
          long long memory_budget, const std::optional<std::filesystem::path>& temporary_directory,
          const DeviceObject& device_object, long long threads, const ProgressObject& progress) {
    LocalNormalisationOptions options = normalise_options({scale,
                                                           samples_per_scale,
                                                           match_brightness,
                                                           outlier_rejection,
                                                           frame_threshold,
                                                           reference_threshold,
                                                           lowest_usable,
                                                           highest_usable,
                                                           hot_pixel_radius,
                                                           fill_spacing,
                                                           faintest_star_snr,
                                                           rejection_limit,
                                                           growth,
                                                           most_stars,
                                                           saturation_level,
                                                           least_stars,
                                                           unmeasured_scale,
                                                           reference,
                                                           reference_frames,
                                                           reference_criterion,
                                                           reference_output,
                                                           normalised_frames,
                                                           normalised_suffix,
                                                           truncate,
                                                           overwrite,
                                                           memory_budget,
                                                           temporary_directory});
    options.output_directory = output_directory;
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call, also if the device object is closed meanwhile, and released before
    // the call is unregistered, so that the interpreter's shutdown finds no device in use.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    LocalNormalisationReport report;
    run_engine_call(bridge,
                    [&] { report = compute_local_normalisation(frames, options, context); });
    py::dict entries = report_dict(report);
    bridge.report(1.0);
    return entries;
}

py::dict star_signal(const ImageObject& source, double growth, long long most_stars,
                     double saturation_level, bool saturation_relative, long long threads,
                     const ProgressObject& progress) {
    const StarSignalOptions options =
        star_options(growth, most_stars, saturation_level, saturation_relative);
    const CallOptions call_settings = call_options(threads, progress);
    const Image image = image_value(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    StarSignal signal;
    run_engine_call(bridge, [&] { signal = measure_star_signal(image, options, context); });
    py::dict entries;
    entries["weight"] = number_list(signal.weight);
    entries["flux_sum"] = number_list(signal.flux_sum);
    entries["mean_flux_sum"] = number_list(signal.mean_flux_sum);
    entries["noise"] = number_list(signal.noise);
    entries["background"] = number_list(signal.background);
    entries["stars"] = signal.stars;
    bridge.report(1.0);
    return entries;
}

py::dict load_data(const std::filesystem::path& path) {
    LocalNormalisationData data;
    {
        const py::gil_scoped_release release;
        data = load_local_normalisation(path);
    }
    return data_dict(data);
}

py::object apply_data(const ImageObject& source, const std::filesystem::path& data_file,
                      bool truncate, long long threads, const ProgressObject& progress) {
    const CallOptions call_settings = call_options(threads, progress);
    const Image image = image_value(source);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    run_engine_call(bridge, [&] {
        const LocalNormalisationData data = load_local_normalisation(data_file);
        result = apply_local_normalisation(image, data, truncate, context);
    });
    py::object normalised = py::cast(std::make_unique<PyImage>(std::move(result)));
    bridge.report(1.0);
    return normalised;
}

} // namespace

void register_local_normalisation(py::module_& m) {
    const LocalNormalisationOptions defaults;
    m.def("normalise_frames_locally", &normalise, py::arg("frames"), py::arg("output_directory"),
          py::kw_only(), py::arg("scale") = defaults.scale,
          py::arg("samples_per_scale") = defaults.samples_per_scale,
          py::arg("match_brightness") = true, py::arg("outlier_rejection") = true,
          py::arg("frame_threshold") = defaults.frame_threshold,
          py::arg("reference_threshold") = defaults.reference_threshold,
          py::arg("lowest_usable") = defaults.lowest_usable,
          py::arg("highest_usable") = defaults.highest_usable,
          py::arg("hot_pixel_radius") = defaults.hot_pixel_radius,
          py::arg("fill_spacing") = defaults.fill_spacing,
          py::arg("faintest_star_snr") = defaults.faintest_star_snr,
          py::arg("rejection_limit") = defaults.rejection_limit,
          py::arg("growth") = defaults.stars.growth,
          py::arg("most_stars") = defaults.stars.most_stars,
          py::arg("saturation_level") = defaults.stars.saturation_level,
          py::arg("least_stars") = defaults.least_stars, py::arg("unmeasured_scale") = "skip",
          py::arg("reference") = "best_frames",
          py::arg("reference_frames") = defaults.reference_frames,
          py::arg("reference_criterion") = "star_signal", py::arg("reference_output") = py::none(),
          py::arg("normalised_frames") = false,
          py::arg("normalised_suffix") = defaults.normalised_suffix, py::arg("truncate") = true,
          py::arg("overwrite") = false,
          py::arg("memory_budget") = static_cast<long long>(defaults.memory_budget),
          py::arg("temporary_directory") = py::none(), py::arg("device") = py::none(),
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Normalises registered image files of equal size locally to a reference: per frame and "
          "channel a map v' = k(x, y) (v - C) + B(x, y), written as <name>.sbnorm into "
          "output_directory for integrate_frames(local_normalisation=...). k is the robust mean "
          "ratio of the fluxes of the stars both images show (1 without match_brightness), or a "
          "plane fitted robustly to those ratios where they change across the frame by more "
          "than their scatter allows, as under a gradient of transparency; B, "
          "held on a grid of nodes and interpolated by a cubic B-spline, matches the frame's "
          "structures larger than scale pixels (snapped to 32, 48, 64, 96, ..., 8192) to the "
          "reference's. Returns the report.\n\n"
          "reference is 'best_frames' (an integration of the best frames, a third of them, at "
          "least 3, at most reference_frames), 'best_frame' or the path of an image; "
          "reference_criterion ranks the frames: 'star_signal' (the default; the light of the "
          "stars and how concentrated it is, against the noise and the background), "
          "'psf_signal_weight' (the PSF signal weight of integrate_frames' weights; slower) or "
          "'stars' (the number of stars); reference_output saves it. samples_per_scale nodes per "
          "scale length; "
          "samples at or below lowest_usable or at or above highest_usable take no part. With "
          "outlier_rejection, structures that stand frame_threshold noise widths above the "
          "frame's background where the reference stands less than reference_threshold above "
          "its own are left out, unless a median filter of hot_pixel_radius removes them; the "
          "background is sampled every fill_spacing pixels. Stars below faintest_star_snr and "
          "ratios removed by robust Chauvenet rejection (rejection_limit) do not count for k; "
          "the aperture is growth times half the full width at a tenth of the maximum (k is "
          "corrected for the light outside it as single stars measured in 2.5 FWHM show), at "
          "most most_stars of the brightest, none above saturation_level times the brightest "
          "sample. A "
          "frame with fewer than least_stars ratios: unmeasured_scale 'skip' (no data), "
          "'mark_invalid' (data that integration leaves out) or 'offsets_only' (k = 1). "
          "normalised_frames also writes each frame normalised, named with normalised_suffix, "
          "limited to 0 to 1 with truncate. device (a GpuDevice, or None for the CPU) combines "
          "the reference of 'best_frames' there; everything else runs on the CPU, and the data "
          "are the same, bit for bit. memory_budget (by default a quarter of the installed "
          "memory, at least 2 GiB and at most 32 GiB), temporary_directory and threads work as "
          "for combine_frames; the results do not depend on them.\n\n"
          "The report is a dict: 'scale', 'grid' (columns, rows), 'reference' (a description), "
          "'reference_identity', 'reference_frames' (indices), 'reference_file', "
          "'reference_stars', 'device', 'device_rows', 'device_cpu_pixels' and 'device_note' (of "
          "the integration of the reference, as integrate_frames gives them), 'normalised', "
          "'invalid', 'failed', 'warnings' and 'frames' (per "
          "frame 'path', 'status' ('normalised', 'invalid' or 'failed'), 'message', 'weight' "
          "(the measure of reference_criterion, 1 for the best), per-channel lists 'brightness' (k "
          "at the middle of the "
          "frame), 'brightness_change' (how much k changes across the frame, corner to corner, "
          "as a share of k; 0 where it is the same everywhere), 'stars', "
          "'offset_low', 'offset_median', 'offset_high', 'outliers' (share of samples left "
          "out), 'data_file', 'normalised_file' and 'warnings').\n\n"
          "A frame that fails is reported and the others go on. Raises ParameterError for "
          "invalid options, ProcessError for frames that cannot be normalised together or a "
          "reference that cannot be made. Releases the GIL; progress and Ctrl-C work as for "
          "processes.");
    const StarSignalOptions star_defaults;
    m.def("measure_star_signal", &star_signal, py::arg("image"), py::kw_only(),
          py::arg("growth") = star_defaults.growth,
          py::arg("most_stars") = star_defaults.most_stars,
          py::arg("saturation_level") = star_defaults.saturation_level,
          py::arg("saturation_relative") = star_defaults.saturation_relative,
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "The star signal of a frame, the weight by which normalise_frames_locally ranks frames "
          "of one target: per channel (sum of the stars' fluxes) x (sum of flux / aperture "
          "area) / (noise x max(background, noise)). saturation_level is a sample value, or with "
          "saturation_relative a fraction of the brightest sample. Returns a dict of "
          "per-channel lists 'weight', 'flux_sum', 'mean_flux_sum', 'noise', 'background', and "
          "'stars'. Releases the GIL.");
    m.def("load_local_normalisation", &load_data, py::arg("path"),
          "Reads a file of local normalisation data (.sbnorm). Returns a dict: 'frame', "
          "'width', 'height', 'frame_fingerprint' (a digest of samples of the frame, by which "
          "integrate_frames warns of a frame whose samples have changed; empty in files of a "
          "format before 2.1), 'reference', 'reference_identity', 'scale', "
          "'samples_per_scale', 'valid', 'invalid_reason', 'program_version' and 'channels' "
          "(per channel 'brightness' (k at the middle of the frame), 'brightness_slope' (its "
          "change per pixel along x and y, (0, 0) in files of format 1), 'brightness_change' (the "
          "change across the frame as a share of k), 'bias', 'stars' and 'offsets', a numpy "
          "array (rows, columns) of the nodes). Raises ProcessError for a file that cannot be "
          "read.");
    m.def("apply_local_normalisation", &apply_data, py::arg("image"), py::arg("data"),
          py::kw_only(), py::arg("truncate") = true, py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "The image normalised by the local normalisation data in the file data: every finite "
          "sample v other than 0 becomes k(x, y) (v - C) + B(x, y), limited to 0 to 1 with "
          "truncate. Returns a new Image. Raises ProcessError for data of another size. Releases "
          "the GIL.");
    m.def(
        "local_normalisation_path",
        [](const std::filesystem::path& frame, const std::optional<std::filesystem::path>& folder) {
            return local_normalisation_path(frame, folder.value_or(std::filesystem::path{}));
        },
        py::arg("frame"), py::arg("folder") = py::none(),
        "Where the local normalisation data of a frame are kept: <folder>/<the frame's name "
        "without extension>.sbnorm, beside the frame without folder.");
}

} // namespace starbench::python
