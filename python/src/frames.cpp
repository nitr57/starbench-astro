// SPDX-License-Identifier: GPL-3.0-or-later

// Lists of frames from Python: combining frames into a master, the superbias of a master bias,
// calibrating frames with masters, the defect map of a master dark, cosmetic correction and
// debayering (of frames and of one image). They run with the GIL released and return their reports
// as dicts. See module.cpp for the rules on engine calls, progress and cancellation.

#include "binding.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/defects.h>
#include <starbench/frame_combination.h>
#include <starbench/image_io.h>
#include <starbench/line_pattern.h>
#include <starbench/superbias.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace starbench::python {

// A docstring with the credits of the operation (starbench/credit.h) as its last paragraphs,
// kept for the life of the module.
const char* with_credits(const char* text, const std::vector<Credit>& credits) {
    static std::deque<std::string> kept;
    std::string doc = text;
    for (const Credit& credit : credits) {
        doc += "\n\n" + credit_full_text(credit) + ".";
    }
    return kept.emplace_back(std::move(doc)).c_str();
}

namespace {

std::size_t memory_budget_argument(long long bytes) {
    if (bytes < 1) {
        throw ParameterError("memory_budget", "the memory budget must be at least 1 byte, not " +
                                                  std::to_string(bytes));
    }
    return static_cast<std::size_t>(bytes);
}

template <typename Value, typename Parse>
Value choice_argument(const std::string& text, const char* name, Parse parse, const char* allowed) {
    if (const auto value = parse(text)) {
        return *value;
    }
    throw ParameterError(name, "unknown value '" + text + "'; use " + allowed);
}

DefectNeighbours neighbours_argument(const std::string& text, const char* name) {
    return choice_argument<DefectNeighbours>(text, name, &defect_neighbours_from_identifier,
                                             "'automatic', 'adjacent' or 'cfa'");
}

std::optional<FileFormat> format_argument(const std::optional<std::string>& format) {
    if (!format) {
        return std::nullopt;
    }
    if (*format == "fits") {
        return FileFormat::fits;
    }
    if (*format == "xisf") {
        return FileFormat::xisf;
    }
    throw ParameterError("format",
                         "unknown format '" + *format + "'; use 'fits' or 'xisf' (or None)");
}

SampleFormat sample_format_argument(const std::string& sample_format) {
    if (sample_format == "float32") {
        return SampleFormat::float32;
    }
    if (sample_format == "uint16") {
        return SampleFormat::uint16;
    }
    if (sample_format == "uint32") {
        return SampleFormat::uint32;
    }
    throw ParameterError("sample_format", "unknown sample format '" + sample_format +
                                              "'; use 'float32', 'uint16' or 'uint32'");
}

py::list number_list(const std::vector<double>& values) {
    py::list list;
    for (const double value : values) {
        list.append(value);
    }
    return list;
}

/// Runs an engine call with the GIL released, with progress 0 before and 1 after.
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

py::dict combination_report(const FrameCombinationReport& report) {
    py::list frames;
    for (const CombinedFrame& frame : report.frames) {
        py::dict entry;
        entry["path"] = py::cast(frame.path);
        entry["median"] = number_list(frame.median);
        entry["noise"] = number_list(frame.noise);
        entry["offset"] = number_list(frame.offset);
        entry["scale"] = number_list(frame.scale);
        entry["reference"] = number_list(frame.reference);
        entry["rejected_low"] = frame.rejected_low;
        entry["rejected_high"] = frame.rejected_high;
        frames.append(std::move(entry));
    }
    py::dict result;
    result["rejection"] = std::string(frame_rejection_identifier(report.rejection));
    result["normalisation"] = std::string(frame_normalisation_identifier(report.normalisation));
    result["frames"] = std::move(frames);
    result["rejected_low"] = py::cast(report.rejected_low);
    result["rejected_high"] = py::cast(report.rejected_high);
    result["non_finite_samples"] = report.non_finite_samples;
    result["rows_per_strip"] = report.rows_per_strip;
    result["strip_count"] = report.strip_count;
    result["decoded_frames"] = report.decoded_frames;
    result["device"] = report.device;
    result["device_rows"] = report.device_rows;
    result["device_cpu_pixels"] = report.device_cpu_pixels;
    result["device_note"] = report.device_note;
    result["warnings"] = py::cast(report.warnings);
    return result;
}

py::tuple combine(const std::vector<std::filesystem::path>& frames, const std::string& rejection,
                  const std::string& normalisation, double sigma_low, double sigma_high,
                  long long min_max_low, long long min_max_high, double percentile_low,
                  double percentile_high, const std::optional<std::filesystem::path>& subtract,
                  long long memory_budget,
                  const std::optional<std::filesystem::path>& temporary_directory,
                  const DeviceObject& device_object, long long threads,
                  const ProgressObject& progress, bool cfa_sites, bool large_scale_flats,
                  const std::string& overscan) {
    FrameCombinationOptions options;
    options.cfa_sites = cfa_sites;
    options.overscan = overscan;
    options.large_scale_flats = large_scale_flats;
    options.rejection = choice_argument<FrameRejection>(
        rejection, "rejection", &frame_rejection_from_identifier,
        "'automatic', 'none', 'min_max', 'percentile_clipping', 'sigma_clipping', "
        "'winsorised_sigma_clipping' or 'robust_sigma_clipping'");
    options.normalisation = choice_argument<FrameNormalisation>(
        normalisation, "normalisation", &frame_normalisation_from_identifier,
        "'none', 'multiplicative', 'additive' or 'additive_with_scaling'");
    options.sigma_low = sigma_low;
    options.sigma_high = sigma_high;
    for (const auto& [value, name] :
         {std::pair{min_max_low, "min_max_low"}, std::pair{min_max_high, "min_max_high"}}) {
        if (value < 0) {
            throw ParameterError(name, "the number of samples must be 0 or more, not " +
                                           std::to_string(value));
        }
    }
    options.min_max_low = static_cast<std::size_t>(min_max_low);
    options.min_max_high = static_cast<std::size_t>(min_max_high);
    options.percentile_low = percentile_low;
    options.percentile_high = percentile_high;
    options.subtract = subtract;
    options.memory_budget = memory_budget_argument(memory_budget);
    if (temporary_directory) {
        options.temporary_directory = *temporary_directory;
    }

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call, also if the device object is closed meanwhile, and released before
    // the call is unregistered, so that the interpreter's shutdown finds no device in use.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    FrameCombination result;
    run_engine_call(bridge, [&] { result = combine_frames(frames, options, context); });
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result.image)));
    py::dict report = combination_report(result.report);
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(report));
}

std::string status_text(CalibratedFrame::Status status) {
    switch (status) {
    case CalibratedFrame::Status::calibrated:
        return "calibrated";
    case CalibratedFrame::Status::failed:
        return "failed";
    case CalibratedFrame::Status::skipped:
        return "skipped";
    case CalibratedFrame::Status::kept:
        return "kept";
    case CalibratedFrame::Status::not_started:
        break;
    }
    return "not_started";
}

py::dict defect_counts(const DefectCorrection& defects) {
    py::dict counts;
    counts["hot"] = defects.hot;
    counts["cold"] = defects.cold;
    counts["from_map"] = defects.from_map;
    counts["found"] = defects.found;
    counts["replaced"] = defects.replaced;
    counts["without_neighbours"] = defects.without_neighbours;
    counts["kept_in_stars"] = defects.kept_in_stars;
    const StarWidth& width = defects.star_width;
    if (width.source == StarWidthSource::none) {
        counts["star_width"] = py::none();
        return counts;
    }
    py::dict star_width;
    star_width["fwhm"] = width.fwhm;
    star_width["source"] = std::string(star_width_source_identifier(width.source));
    star_width["measured"] = std::isfinite(width.measured) ? py::object(py::float_(width.measured))
                                                           : py::object(py::none());
    star_width["stars"] = width.stars;
    star_width["text"] = star_width_text(width);
    counts["star_width"] = std::move(star_width);
    return counts;
}

/// What a series found (SeriesDefectReport); None for no series.
py::object series_report(const std::optional<SeriesDefectReport>& series) {
    if (!series) {
        return py::none();
    }
    py::dict report;
    report["frames"] = series->frames;
    report["judged"] = series->judged;
    report["hot"] = series->hot;
    report["cold"] = series->cold;
    if (series->judged) {
        DefectCorrection widths;
        widths.star_width = series->star_width;
        report["star_width"] = defect_counts(widths)["star_width"];
    } else {
        report["star_width"] = py::none();
    }
    report["text"] = series_defects_text(*series);
    return report;
}

/// The warning of the sharpest stars kept, if any, as a list of warnings.
std::vector<std::string> star_width_warnings(const DefectCorrection& defects) {
    if (defects.star_width.warning.empty()) {
        return {};
    }
    return {defects.star_width.warning};
}

CosmeticCorrectionOptions
cosmetic_options(const std::optional<std::filesystem::path>& master_dark, double dark_hot_sigma,
                 double dark_cold_sigma, double dark_hot_share, double dark_cold_share,
                 const std::optional<double>& dark_hot_level, double dark_column_sigma,
                 const std::optional<std::filesystem::path>& defect_map,
                 const std::optional<std::filesystem::path>& defect_list, bool detect,
                 double hot_sigma, double cold_sigma, double star_fwhm, bool cfa_star_test,
                 const std::string& neighbours);
py::dict cosmetic_sources_report(const CosmeticDefects& sources);

/// The sharpest stars to keep: a FWHM in pixels, or 'automatic' (also 0) to choose it for each
/// frame (choose_star_width).
double star_fwhm_argument(const py::object& value, const char* parameter = "star_fwhm") {
    if (py::isinstance<py::str>(value)) {
        if (value.cast<std::string>() == "automatic") {
            return automatic_star_fwhm;
        }
    } else if (!py::isinstance<py::bool_>(value)) {
        try {
            return value.cast<double>();
        } catch (const py::cast_error&) {
        }
    }
    throw ParameterError(parameter, "star_fwhm is a FWHM in pixels or 'automatic'");
}

/// The cosmetic correction within a calibration from a dict of the keyword arguments of
/// cosmetic_correct_frames; master_dark True stands for the calibration's master dark.
std::optional<CosmeticCorrectionOptions>
calibration_cosmetic(const py::object& settings,
                     const std::optional<std::filesystem::path>& calibration_dark) {
    if (settings.is_none()) {
        return std::nullopt;
    }
    if (!py::isinstance<py::dict>(settings)) {
        throw ParameterError("cosmetic_correction",
                             "cosmetic_correction is None or a dict of the arguments of "
                             "cosmetic_correct_frames");
    }
    const auto entries = settings.cast<py::dict>();
    constexpr std::array<const char*, 16> known{"master_dark",
                                                "dark_hot_sigma",
                                                "dark_cold_sigma",
                                                "dark_hot_share",
                                                "dark_cold_share",
                                                "dark_hot_level",
                                                "dark_column_sigma",
                                                "defect_map",
                                                "defect_list",
                                                "detect",
                                                "series",
                                                "hot_sigma",
                                                "cold_sigma",
                                                "star_fwhm",
                                                "cfa_star_test",
                                                "neighbours"};
    for (const auto& item : entries) {
        const auto key = py::str(item.first).cast<std::string>();
        if (std::none_of(known.begin(), known.end(),
                         [&](const char* name) { return key == name; })) {
            throw ParameterError("cosmetic_correction",
                                 "unknown entry '" + key + "' of cosmetic_correction");
        }
    }
    const CosmeticCorrectionOptions defaults;
    const auto get = [&](const char* key, auto fallback) {
        using Value = decltype(fallback);
        if (!entries.contains(key) || entries[key].is_none()) {
            return fallback;
        }
        try {
            return entries[key].template cast<Value>();
        } catch (const py::cast_error&) {
            throw ParameterError("cosmetic_correction", std::string("cosmetic_correction['") + key +
                                                            "'] has the wrong type");
        }
    };
    const auto path_entry = [&](const char* key) -> std::optional<std::filesystem::path> {
        if (!entries.contains(key) || entries[key].is_none()) {
            return std::nullopt;
        }
        try {
            return entries[key].cast<std::filesystem::path>();
        } catch (const py::cast_error&) {
            throw ParameterError("cosmetic_correction",
                                 std::string("cosmetic_correction['") + key + "'] is a path");
        }
    };
    std::optional<std::filesystem::path> dark;
    if (entries.contains("master_dark") && py::isinstance<py::bool_>(entries["master_dark"])) {
        if (entries["master_dark"].cast<bool>()) {
            if (!calibration_dark) {
                throw ParameterError("cosmetic_correction",
                                     "cosmetic_correction['master_dark'] True takes the defects "
                                     "of master_dark, which is not given");
            }
            dark = calibration_dark;
        }
    } else {
        dark = path_entry("master_dark");
    }
    std::optional<double> hot_level;
    if (entries.contains("dark_hot_level") && !entries["dark_hot_level"].is_none()) {
        hot_level = get("dark_hot_level", 0.0);
    }
    CosmeticCorrectionOptions options = cosmetic_options(
        dark, get("dark_hot_sigma", defaults.dark.hot_sigma),
        get("dark_cold_sigma", defaults.dark.cold_sigma),
        get("dark_hot_share", defaults.dark.hot_share),
        get("dark_cold_share", defaults.dark.cold_share), hot_level,
        get("dark_column_sigma", defaults.dark.column_sigma), path_entry("defect_map"),
        path_entry("defect_list"), get("detect", defaults.detect),
        get("hot_sigma", defaults.detection.hot_sigma),
        get("cold_sigma", defaults.detection.cold_sigma),
        entries.contains("star_fwhm") && !entries["star_fwhm"].is_none()
            ? star_fwhm_argument(entries["star_fwhm"], "cosmetic_correction")
            : defaults.detection.star_fwhm,
        get("cfa_star_test", defaults.detection.cfa_star_test),
        get("neighbours", std::string("automatic")));
    options.series = get("series", defaults.series);
    return options;
}

/// The warnings of a frame, then what the integer samples of its files limited (SaveResult::
/// limited of starbench/image_io.h), as a warning that names the files.
py::list frame_warnings(std::vector<std::string> warnings,
                        const std::vector<std::filesystem::path>& files, SampleFormat format,
                        const SampleRangeCount& limited) {
    if (!limited.empty()) {
        std::string names;
        for (const std::filesystem::path& file : files) {
            const std::u8string name = file.filename().u8string();
            names += (names.empty() ? "" : ", ") + std::string(name.begin(), name.end());
        }
        warnings.push_back(stored_range_caution(names, sample_format_name(format), limited));
    }
    return py::cast(warnings);
}

py::dict calibration_report(const CalibrationReport& report, SampleFormat sample_format) {
    py::list frames;
    for (const CalibratedFrame& frame : report.frames) {
        py::dict entry;
        entry["input"] = py::cast(frame.input);
        entry["output"] = py::cast(frame.output);
        entry["status"] = status_text(frame.status);
        entry["error"] = frame.status == CalibratedFrame::Status::failed ||
                                 frame.status == CalibratedFrame::Status::skipped
                             ? py::object(py::str(frame.error))
                             : py::object(py::none());
        const bool calibrated = frame.status == CalibratedFrame::Status::calibrated;
        entry["dark_scaling"] =
            std::string(dark_scaling_identifier(frame.calibration.dark_scaling));
        entry["dark_scale"] = !calibrated || std::isnan(frame.calibration.dark_scale)
                                  ? py::object(py::none())
                                  : py::object(py::float_(frame.calibration.dark_scale));
        entry["dark_scale_error"] =
            !calibrated || std::isnan(frame.calibration.dark_scale_error)
                ? py::object(py::none())
                : py::object(py::float_(frame.calibration.dark_scale_error));
        entry["dark_fits"] = frame.calibration.dark_fits
                                 ? py::object(py::bool_(*frame.calibration.dark_fits))
                                 : py::object(py::none());
        entry["measured_dark_scale"] =
            std::isnan(frame.calibration.measured_dark_scale)
                ? py::object(py::none())
                : py::object(py::float_(frame.calibration.measured_dark_scale));
        entry["measured_dark_scale_error"] =
            std::isnan(frame.calibration.measured_dark_scale_error)
                ? py::object(py::none())
                : py::object(py::float_(frame.calibration.measured_dark_scale_error));
        entry["samples_without_flat"] = frame.calibration.samples_without_flat;
        entry["samples_below_zero"] = frame.calibration.samples_below_zero;
        entry["input_pedestal"] = frame.calibration.input_pedestal;
        entry["output_pedestal"] = frame.calibration.output_pedestal;
        entry["data_number_scale"] = frame.calibration.data_number_scale;
        entry["noise"] = number_list(frame.calibration.noise);
        entry["cfa_pattern"] = frame.calibration.cfa_pattern
                                   ? py::object(py::str(frame.calibration.cfa_pattern->text()))
                                   : py::object(py::none());
        entry["defects"] = defect_counts(frame.calibration.defects);
        entry["warnings"] = frame_warnings(frame.calibration.warnings, {frame.output},
                                           sample_format, frame.limited);
        frames.append(std::move(entry));
    }
    py::dict result;
    result["flat_normalisation"] =
        report.flat_means.empty()
            ? py::object(py::none())
            : py::object(
                  py::str(std::string(flat_normalisation_identifier(report.flat_normalisation))));
    result["flat_means"] = number_list(report.flat_means);
    result["warnings"] = py::cast(report.warnings);
    result["frames"] = std::move(frames);
    result["calibrated"] = report.calibrated;
    result["failed"] = report.failed;
    result["skipped"] = report.skipped;
    result["kept"] = report.kept;
    result["dark_includes_bias"] = report.dark_includes_bias;
    result["dark_bias_evidence"] =
        std::string(dark_bias_evidence_identifier(report.dark_bias_evidence));
    result["cosmetic_sources"] = report.cosmetic_sources
                                     ? py::object(cosmetic_sources_report(*report.cosmetic_sources))
                                     : py::object(py::none());
    result["series"] = series_report(report.series);
    return result;
}

py::dict calibrate(const std::vector<std::filesystem::path>& frames,
                   const std::filesystem::path& output_directory,
                   const std::optional<std::filesystem::path>& master_bias,
                   const std::optional<std::filesystem::path>& master_dark,
                   const std::optional<std::filesystem::path>& master_flat,
                   const std::optional<std::filesystem::path>& master_flat_dark,
                   const py::object& dark_includes_bias,
                   const std::optional<std::string>& dark_scaling,
                   const std::optional<bool>& scale_dark, double optimisation_threshold,
                   std::size_t optimisation_window, const std::optional<std::string>& overscan,
                   const std::string& flat_normalisation, double flat_trim, double minimum_flat,
                   const std::string& input_pedestal, const std::string& input_pedestal_keyword,
                   double input_pedestal_value, const py::object& pedestal, double pedestal_limit,
                   bool clip, bool detect_data_numbers, bool skip_empty_frames, bool measure_noise,
                   const std::optional<std::filesystem::path>& defect_map, bool detect_defects,
                   bool series_defects, double hot_sigma, double cold_sigma,
                   const py::object& star_fwhm, const std::string& defect_neighbours,
                   const py::object& cosmetic_correction, const std::optional<std::string>& format,
                   const std::string& sample_format, const std::string& suffix,
                   const std::optional<std::string>& existing, const std::optional<bool>& overwrite,
                   bool stop_on_error, long long memory_budget, long long threads,
                   const ProgressObject& progress) {
    CalibrationOptions options;
    options.master_bias = master_bias;
    options.master_dark = master_dark;
    options.master_flat = master_flat;
    options.master_flat_dark = master_flat_dark;
    if (py::isinstance<py::str>(dark_includes_bias)) {
        if (dark_includes_bias.cast<std::string>() != "automatic") {
            throw ParameterError("dark_includes_bias", "give True, False or 'automatic'");
        }
        options.detect_dark_bias = true;
    } else if (py::isinstance<py::bool_>(dark_includes_bias)) {
        options.dark_includes_bias = dark_includes_bias.cast<bool>();
    } else {
        throw ParameterError("dark_includes_bias", "give True, False or 'automatic'");
    }
    if (dark_scaling && scale_dark) {
        throw ParameterError("scale_dark", "give dark_scaling or scale_dark, not both");
    }
    if (dark_scaling) {
        options.dark_scaling = choice_argument<DarkScaling>(
            *dark_scaling, "dark_scaling", &dark_scaling_from_identifier,
            "'automatic', 'optimise', 'exposure_time' or 'none'");
    } else if (scale_dark) {
        options.dark_scaling = *scale_dark ? DarkScaling::exposure_time : DarkScaling::none;
    }
    options.dark_optimisation_threshold = optimisation_threshold;
    options.dark_optimisation_window = optimisation_window;
    if (overscan) {
        options.overscan = parse_overscan(*overscan);
    }
    options.flat_normalisation = choice_argument<FlatNormalisation>(
        flat_normalisation, "flat_normalisation", &flat_normalisation_from_identifier,
        "'automatic', 'per_channel', 'per_cfa_colour' or 'per_cfa_site'");
    options.flat_trim = flat_trim;
    options.minimum_flat = minimum_flat;
    options.input_pedestal = choice_argument<InputPedestal>(input_pedestal, "input_pedestal",
                                                            &input_pedestal_from_identifier,
                                                            "'none', 'keyword' or 'literal'");
    options.input_pedestal_keyword = input_pedestal_keyword;
    options.input_pedestal_value = input_pedestal_value;
    if (pedestal.is_none()) {
        // As the command line: where results are cut at 0, a pedestal of 0 would cut the lower
        // half of the noise of a dark background.
        options.output_pedestal_mode = clip ? OutputPedestal::automatic : OutputPedestal::literal;
    } else if (py::isinstance<py::str>(pedestal)) {
        if (pedestal.cast<std::string>() != "automatic") {
            throw ParameterError("pedestal", "a pedestal is a number of data numbers or "
                                             "'automatic'");
        }
        options.output_pedestal_mode = OutputPedestal::automatic;
    } else {
        try {
            options.output_pedestal = pedestal.cast<double>();
        } catch (const py::cast_error&) {
            throw ParameterError("pedestal", "a pedestal is a number of data numbers or "
                                             "'automatic'");
        }
    }
    options.automatic_pedestal_limit = pedestal_limit;
    options.clip = clip;
    options.detect_data_numbers = detect_data_numbers;
    options.skip_empty_frames = skip_empty_frames;
    options.measure_noise = measure_noise;
    options.defect_map = defect_map;
    options.detect_defects = detect_defects;
    options.series_defects = series_defects;
    options.defect_detection.hot_sigma = hot_sigma;
    options.defect_detection.cold_sigma = cold_sigma;
    options.defect_detection.star_fwhm = star_fwhm_argument(star_fwhm);
    options.defect_neighbours = neighbours_argument(defect_neighbours, "defect_neighbours");
    options.cosmetic_correction = calibration_cosmetic(cosmetic_correction, master_dark);

    CalibrationOutput output;
    output.directory = output_directory;
    output.suffix = suffix;
    output.format = format_argument(format);
    output.sample_format = sample_format_argument(sample_format);
    if (existing && overwrite) {
        throw ParameterError("overwrite", "give existing or overwrite, not both");
    }
    if (existing) {
        output.existing = choice_argument<ExistingResults>(*existing, "existing",
                                                           &existing_results_from_identifier,
                                                           "'fail', 'replace' or 'skip'");
    } else if (overwrite) {
        output.existing = *overwrite ? ExistingResults::replace : ExistingResults::fail;
    }
    output.stop_on_error = stop_on_error;
    output.memory_budget = memory_budget_argument(memory_budget);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    CalibrationReport report;
    run_engine_call(bridge, [&] { report = calibrate_frames(frames, options, output, context); });
    py::dict result = calibration_report(report, output.sample_format);
    bridge.report(1.0);
    return result;
}

py::tuple dark_defect_map(const ImageObject& dark_object, double hot_sigma, double cold_sigma,
                          double hot_share, double cold_share, double column_sigma,
                          const std::string& neighbours, const std::string& dark_name,
                          long long threads, const ProgressObject& progress) {
    PyImage& dark = image_argument(dark_object, "make_defect_map");
    DefectMapOptions options;
    options.hot_sigma = hot_sigma;
    options.cold_sigma = cold_sigma;
    options.hot_share = hot_share;
    options.cold_share = cold_share;
    options.column_sigma = column_sigma;
    options.neighbours = neighbours_argument(neighbours, "neighbours");

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    DefectMap result;
    {
        const ImageLock lock(dark);
        run_engine_call(
            bridge, [&] { result = make_defect_map(*dark.storage, options, dark_name, context); });
    }
    const DefectMapReport& report = result.report;
    py::dict entries;
    entries["neighbours"] = std::string(defect_neighbours_identifier(report.neighbours));
    entries["noise"] = number_list(report.noise);
    entries["hot"] = py::cast(report.hot);
    entries["cold"] = py::cast(report.cold);
    entries["hot_columns"] = py::cast(report.hot_columns);
    entries["cold_columns"] = py::cast(report.cold_columns);
    entries["pixels"] = report.pixels;
    entries["warnings"] = py::cast(report.warnings);
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result.image)));
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(entries));
}

py::tuple superbias_of(const ImageObject& bias_object, bool columns, bool rows,
                       const std::string& transform, bool exclude_large_scale, std::size_t layers,
                       double trim, const std::string& bias_name, long long threads,
                       const ProgressObject& progress) {
    PyImage& bias = image_argument(bias_object, "make_superbias");
    SuperbiasOptions options;
    options.columns = columns;
    options.rows = rows;
    options.transform = choice_argument<SuperbiasTransform>(
        transform, "transform", &superbias_transform_from_identifier, "'median' or 'starlet'");
    options.exclude_large_scale = exclude_large_scale;
    options.layers = layers;
    options.trim = trim;
    check_superbias(options);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Superbias result;
    {
        const ImageLock lock(bias);
        run_engine_call(
            bridge, [&] { result = make_superbias(*bias.storage, options, bias_name, context); });
    }
    py::dict entries;
    entries["residual_noise"] = number_list(result.report.residual_noise);
    entries["column_spread"] = number_list(result.report.column_spread);
    entries["row_spread"] = number_list(result.report.row_spread);
    entries["warnings"] = py::cast(result.report.warnings);
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result.image)));
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(entries));
}

// --- Cosmetic correction ---------------------------------------------------------------------

CosmeticCorrectionOptions
cosmetic_options(const std::optional<std::filesystem::path>& master_dark, double dark_hot_sigma,
                 double dark_cold_sigma, double dark_hot_share, double dark_cold_share,
                 const std::optional<double>& dark_hot_level, double dark_column_sigma,
                 const std::optional<std::filesystem::path>& defect_map,
                 const std::optional<std::filesystem::path>& defect_list, bool detect,
                 double hot_sigma, double cold_sigma, double star_fwhm, bool cfa_star_test,
                 const std::string& neighbours) {
    CosmeticCorrectionOptions options;
    options.master_dark = master_dark;
    options.dark.hot_sigma = dark_hot_sigma;
    options.dark.cold_sigma = dark_cold_sigma;
    options.dark.hot_share = dark_hot_share;
    options.dark.cold_share = dark_cold_share;
    options.dark.column_sigma = dark_column_sigma;
    options.dark_hot_level = dark_hot_level;
    options.defect_map = defect_map;
    options.defect_list = defect_list;
    options.detect = detect;
    options.detection.hot_sigma = hot_sigma;
    options.detection.cold_sigma = cold_sigma;
    options.detection.star_fwhm = star_fwhm;
    options.detection.cfa_star_test = cfa_star_test;
    options.neighbours = neighbours_argument(neighbours, "neighbours");
    return options;
}

/// line_pattern of cosmetic_correct_frames and cosmetic_correct_image: None (nothing), True (the
/// defaults) or a dict of the options.
std::optional<LinePatternOptions> line_pattern_argument(const py::object& settings) {
    if (settings.is_none()) {
        return std::nullopt;
    }
    LinePatternOptions options;
    if (py::isinstance<py::bool_>(settings)) {
        if (!settings.cast<bool>()) {
            return std::nullopt;
        }
        return options;
    }
    if (!py::isinstance<py::dict>(settings)) {
        throw ParameterError("line_pattern", "line_pattern is None, True or a dict of 'lines', "
                                             "'partial', 'partial_limit', 'pieces', 'protection', "
                                             "'background_scale' and 'per_colour'");
    }
    const auto entries = settings.cast<py::dict>();
    constexpr std::array<const char*, 7> known{"lines",     "partial",    "partial_limit",
                                               "pieces",    "protection", "background_scale",
                                               "per_colour"};
    for (const auto& item : entries) {
        const auto key = py::str(item.first).cast<std::string>();
        if (std::none_of(known.begin(), known.end(),
                         [&](const char* name) { return key == name; })) {
            throw ParameterError("line_pattern", "unknown entry '" + key + "' of line_pattern");
        }
    }
    const auto get = [&](const char* key, auto fallback) {
        using Value = decltype(fallback);
        if (!entries.contains(key) || entries[key].is_none()) {
            return fallback;
        }
        try {
            return entries[key].template cast<Value>();
        } catch (const py::cast_error&) {
            throw ParameterError("line_pattern",
                                 std::string("line_pattern['") + key + "'] has the wrong type");
        }
    };
    const std::string lines = get("lines", std::string(pattern_lines_identifier(options.lines)));
    const auto found = pattern_lines_from_identifier(lines);
    if (!found) {
        throw ParameterError("line_pattern", "line_pattern['lines'] is 'both', 'rows' or "
                                             "'columns', not '" +
                                                 lines + "'");
    }
    options.lines = *found;
    options.partial = get("partial", options.partial);
    options.partial_limit = get("partial_limit", options.partial_limit);
    const long long pieces = get("pieces", static_cast<long long>(options.pieces));
    if (pieces < 1) {
        throw ParameterError("line_pattern", "line_pattern['pieces'] is 1 to 16");
    }
    options.pieces = static_cast<std::size_t>(pieces);
    options.protection = get("protection", options.protection);
    options.background_scale = get("background_scale", options.background_scale);
    options.per_cfa_place = get("per_colour", options.per_cfa_place);
    check_line_pattern(options);
    return options;
}

/// What was found of the line pattern of a frame or image.
py::dict line_pattern_report(const LinePatternReport& report) {
    py::list planes;
    for (const LinePatternPlane& plane : report.planes) {
        py::dict entry;
        entry["channel"] = plane.channel;
        entry["place"] = plane.place ? py::object(py::int_(*plane.place)) : py::object(py::none());
        entry["noise_before"] = plane.noise_before;
        entry["noise_after"] = plane.noise_after;
        entry["rows_found"] = plane.rows_found;
        entry["columns_found"] = plane.columns_found;
        entry["row_rms"] = plane.row_rms;
        entry["column_rms"] = plane.column_rms;
        entry["partial_lines"] = plane.partial_lines;
        entry["object_share"] = plane.object_share;
        planes.append(std::move(entry));
    }
    py::dict result;
    result["summary"] = line_pattern_summary(report);
    result["changed"] = report.changed();
    result["planes"] = std::move(planes);
    result["warnings"] = py::cast(report.warnings);
    return result;
}

py::dict cosmetic_sources_report(const CosmeticDefects& sources) {
    py::dict result;
    result["dark_hot"] = sources.dark_hot;
    result["dark_cold"] = sources.dark_cold;
    result["dark_columns"] = sources.dark_columns;
    result["from_map"] = sources.from_map;
    result["listed"] = sources.listed;
    result["warnings"] = py::cast(sources.warnings);
    return result;
}

std::string cosmetic_status_text(CosmeticFrame::Status status) {
    switch (status) {
    case CosmeticFrame::Status::corrected:
        return "corrected";
    case CosmeticFrame::Status::failed:
        return "failed";
    case CosmeticFrame::Status::not_started:
        break;
    }
    return "not_started";
}

py::dict
cosmetic_frames(const std::vector<std::filesystem::path>& frames,
                const std::filesystem::path& output_directory,
                const std::optional<std::filesystem::path>& master_dark, double dark_hot_sigma,
                double dark_cold_sigma, double dark_hot_share, double dark_cold_share,
                const std::optional<double>& dark_hot_level, double dark_column_sigma,
                const std::optional<std::filesystem::path>& defect_map,
                const std::optional<std::filesystem::path>& defect_list, bool detect, bool series,
                double hot_sigma, double cold_sigma, const py::object& star_fwhm,
                bool cfa_star_test, const std::string& neighbours, const py::object& line_pattern,
                const std::optional<std::string>& format, const std::string& sample_format,
                const std::string& suffix, bool overwrite, bool stop_on_error,
                long long memory_budget, long long threads, const ProgressObject& progress) {
    CosmeticCorrectionOptions options = cosmetic_options(
        master_dark, dark_hot_sigma, dark_cold_sigma, dark_hot_share, dark_cold_share,
        dark_hot_level, dark_column_sigma, defect_map, defect_list, detect, hot_sigma, cold_sigma,
        star_fwhm_argument(star_fwhm), cfa_star_test, neighbours);
    options.series = series;
    options.line_pattern = line_pattern_argument(line_pattern);
    CosmeticOutput output;
    output.directory = output_directory;
    output.suffix = suffix;
    output.format = format_argument(format);
    output.sample_format = sample_format_argument(sample_format);
    output.overwrite = overwrite;
    output.stop_on_error = stop_on_error;
    output.memory_budget = memory_budget_argument(memory_budget);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    CosmeticReport report;
    run_engine_call(bridge,
                    [&] { report = cosmetic_correct_frames(frames, options, output, context); });
    py::list entries;
    for (const CosmeticFrame& frame : report.frames) {
        py::dict entry;
        entry["input"] = py::cast(frame.input);
        entry["output"] = py::cast(frame.output);
        entry["status"] = cosmetic_status_text(frame.status);
        entry["error"] = frame.status == CosmeticFrame::Status::failed
                             ? py::object(py::str(frame.error))
                             : py::object(py::none());
        entry["neighbours"] = frame.status == CosmeticFrame::Status::corrected
                                  ? py::object(py::str(std::string(
                                        defect_neighbours_identifier(frame.correction.neighbours))))
                                  : py::object(py::none());
        entry["defects"] = defect_counts(frame.correction.defects);
        entry["line_pattern"] =
            frame.correction.line_pattern
                ? py::object(line_pattern_report(*frame.correction.line_pattern))
                : py::object(py::none());
        entry["warnings"] = frame_warnings(star_width_warnings(frame.correction.defects),
                                           {frame.output}, output.sample_format, frame.limited);
        entries.append(std::move(entry));
    }
    py::dict result;
    result["sources"] = cosmetic_sources_report(report.sources);
    result["series"] = series_report(report.series);
    result["frames"] = std::move(entries);
    result["corrected"] = report.corrected;
    result["failed"] = report.failed;
    bridge.report(1.0);
    return result;
}

py::tuple cosmetic_image(const ImageObject& image_object,
                         const std::optional<std::filesystem::path>& master_dark,
                         double dark_hot_sigma, double dark_cold_sigma, double dark_hot_share,
                         double dark_cold_share, const std::optional<double>& dark_hot_level,
                         double dark_column_sigma,
                         const std::optional<std::filesystem::path>& defect_map,
                         const std::optional<std::filesystem::path>& defect_list, bool detect,
                         double hot_sigma, double cold_sigma, const py::object& star_fwhm,
                         bool cfa_star_test, const std::string& neighbours,
                         const py::object& line_pattern, long long threads,
                         const ProgressObject& progress) {
    PyImage& source = image_argument(image_object, "cosmetic_correct_image");
    CosmeticCorrectionOptions options = cosmetic_options(
        master_dark, dark_hot_sigma, dark_cold_sigma, dark_hot_share, dark_cold_share,
        dark_hot_level, dark_column_sigma, defect_map, defect_list, detect, hot_sigma, cold_sigma,
        star_fwhm_argument(star_fwhm), cfa_star_test, neighbours);
    options.line_pattern = line_pattern_argument(line_pattern);
    check_cosmetic_sources(options);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    CosmeticDefects sources;
    CosmeticCorrection correction;
    {
        const ImageLock lock(source);
        run_engine_call(bridge, [&] {
            result = *source.storage;
            sources = cosmetic_defects(options, result.width(), result.height(), result.channels(),
                                       context.part(0.0, 0.2));
            correction =
                cosmetic_correct_image(result, sources.map.empty() ? nullptr : &sources.map,
                                       options, nullptr, context.part(0.2, 1.0));
        });
    }
    py::dict report;
    report["neighbours"] = std::string(defect_neighbours_identifier(correction.neighbours));
    report["defects"] = defect_counts(correction.defects);
    report["warnings"] = star_width_warnings(correction.defects);
    report["sources"] = cosmetic_sources_report(sources);
    report["line_pattern"] = correction.line_pattern
                                 ? py::object(line_pattern_report(*correction.line_pattern))
                                 : py::object(py::none());
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result)));
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(report));
}

// --- Debayering ------------------------------------------------------------------------------

std::optional<CfaPattern> pattern_argument(const std::optional<std::string>& pattern) {
    if (!pattern) {
        return std::nullopt;
    }
    if (auto parsed = parse_cfa_pattern(*pattern)) {
        return parsed;
    }
    throw ParameterError("pattern", "unknown pattern '" + *pattern +
                                        "'; use 'RGGB', 'BGGR', 'GRBG' or 'GBRG' (or None)");
}

DebayerMethod method_argument(const std::string& method) {
    return choice_argument<DebayerMethod>(method, "method", &debayer_method_from_identifier,
                                          "'superpixel', 'bilinear', 'vng' or 'rcd'");
}

std::string pattern_source_text(Debayering::PatternSource source) {
    switch (source) {
    case Debayering::PatternSource::bayerpat:
        return "bayerpat";
    case Debayering::PatternSource::xisf:
        return "xisf";
    case Debayering::PatternSource::given:
        break;
    }
    return "given";
}

void add_debayering(py::dict& entry, const Debayering& debayering, bool done) {
    entry["method"] = std::string(debayer_method_identifier(debayering.method));
    entry["pattern"] =
        done ? py::object(py::str(debayering.pattern.text())) : py::object(py::none());
    entry["pattern_source"] =
        done ? py::object(py::str(pattern_source_text(debayering.pattern_source)))
             : py::object(py::none());
    entry["non_finite_samples"] = debayering.non_finite;
    entry["noise"] = number_list(debayering.noise);
    entry["warnings"] = py::cast(debayering.warnings);
}

std::string debayer_status_text(DebayeredFrame::Status status) {
    switch (status) {
    case DebayeredFrame::Status::debayered:
        return "debayered";
    case DebayeredFrame::Status::failed:
        return "failed";
    case DebayeredFrame::Status::not_started:
        break;
    }
    return "not_started";
}

py::dict debayer_frame_list(const std::vector<std::filesystem::path>& frames,
                            const std::filesystem::path& output_directory,
                            const std::string& method, const std::optional<std::string>& pattern,
                            bool measure_noise, const std::string& output_kind,
                            const std::optional<std::string>& format,
                            const std::string& sample_format, const std::string& suffix,
                            bool overwrite, bool stop_on_error, long long memory_budget,
                            long long threads, const ProgressObject& progress) {
    DebayerOptions options;
    options.method = method_argument(method);
    options.pattern = pattern_argument(pattern);
    options.measure_noise = measure_noise;
    DebayerOutput output;
    output.directory = output_directory;
    output.suffix = suffix;
    output.kind = choice_argument<DebayerOutputKind>(
        output_kind, "output", &debayer_output_from_identifier, "'colour', 'channels' or 'both'");
    output.format = format_argument(format);
    output.sample_format = sample_format_argument(sample_format);
    output.overwrite = overwrite;
    output.stop_on_error = stop_on_error;
    output.memory_budget = memory_budget_argument(memory_budget);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    DebayerReport report;
    run_engine_call(bridge, [&] { report = debayer_frames(frames, options, output, context); });
    py::list entries;
    for (const DebayeredFrame& frame : report.frames) {
        py::dict entry;
        entry["input"] = py::cast(frame.input);
        entry["outputs"] = py::cast(frame.outputs);
        entry["status"] = debayer_status_text(frame.status);
        entry["error"] = frame.status == DebayeredFrame::Status::failed
                             ? py::object(py::str(frame.error))
                             : py::object(py::none());
        add_debayering(entry, frame.debayering, frame.status == DebayeredFrame::Status::debayered);
        entry["warnings"] = frame_warnings(frame.debayering.warnings, frame.outputs,
                                           output.sample_format, frame.limited);
        entries.append(std::move(entry));
    }
    py::dict result;
    result["frames"] = std::move(entries);
    result["debayered"] = report.debayered;
    result["failed"] = report.failed;
    bridge.report(1.0);
    return result;
}

py::tuple debayer_one_image(const ImageObject& image_object, const std::string& method,
                            const std::optional<std::string>& pattern, bool measure_noise,
                            long long threads, const ProgressObject& progress) {
    PyImage& source = image_argument(image_object, "debayer_image");
    const DebayerMethod chosen = method_argument(method);
    const std::optional<CfaPattern> given = pattern_argument(pattern);

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    Debayering debayering;
    {
        const ImageLock lock(source);
        run_engine_call(bridge, [&] {
            const auto [found, found_source] = debayer_pattern(*source.storage, given, "the image");
            debayering.pattern_source = found_source;
            result =
                debayer_image(*source.storage, found, chosen, debayering, measure_noise, context);
        });
    }
    py::dict report;
    add_debayering(report, debayering, true);
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result)));
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(report));
}

} // namespace

void register_frames(py::module_& m) {
    m.def(
        "combine_frames", &combine, py::arg("frames"), py::kw_only(),
        py::arg("rejection") = "automatic", py::arg("normalisation") = "none",
        py::arg("sigma_low") = 4.0, py::arg("sigma_high") = 3.0, py::arg("min_max_low") = 1,
        py::arg("min_max_high") = 1, py::arg("percentile_low") = default_percentile_low,
        py::arg("percentile_high") = default_percentile_high, py::arg("subtract") = py::none(),
        py::arg("memory_budget") = static_cast<long long>(default_frame_memory_budget()),
        py::arg("temporary_directory") = py::none(), py::arg("device") = py::none(),
        py::arg("threads") = 0, py::arg("progress") = py::none(), py::arg("cfa_sites") = true,
        py::arg("large_scale_flats") = false, py::arg("overscan") = "",
        "Combines image files of equal size and channel count into one image, such as a master "
        "bias, dark or flat: the mean of every pixel over the frames, after normalisation and "
        "with outlying samples rejected. With multiplicative normalisation, cfa_sites matches "
        "each Bayer site separately and large_scale_flats expands rejected areas on the CPU. "
        "overscan takes the rectangle text of calibrate_frames and corrects each frame before "
        "subtraction. "
        "Returns (image, report).\n\n"
        "frames is a sequence of paths (str or os.PathLike). rejection is 'automatic' (by the "
        "number of frames: 'none' for 1 or 2, for 3 to 5 'percentile_clipping', or 'min_max' with "
        "normalisation 'none', "
        "'robust_sigma_clipping' for 6 to 9, 'winsorised_sigma_clipping' from 10), 'none', "
        "'min_max' (leaves out the min_max_low lowest and min_max_high highest samples of each "
        "pixel), 'percentile_clipping' (one pass: leaves out samples more than percentile_low "
        "times the median below it or percentile_high times it above it, as integrate_frames' "
        "percentile_clipping, but where every sample would go none does; the limits follow the "
        "level of the frames, not their noise, and "
        "suit frames far above 0, such as flats), 'sigma_clipping' "
        "(iterated, samples more than sigma_low or sigma_high standard deviations from the "
        "median, as integrate_frames' sigma_clipping), 'robust_sigma_clipping' (the same with "
        "1.4826 times the median absolute deviation as the spread) or "
        "'winsorised_sigma_clipping' (robust winsorised sigma clipping: integrate_frames' "
        "'robust_winsorised_sigma_clipping', not its 'winsorised_sigma_clipping'). "
        "normalisation is 'none' (bias, darks), "
        "'multiplicative' (flats: scaled to the first frame's median), 'additive' or "
        "'additive_with_scaling'. subtract is a master subtracted from every frame first, such "
        "as a master bias for flats. The frames are read in strips of rows that fit into "
        "memory_budget bytes (by default a quarter of the installed memory, at least 2 GiB and at "
        "most 32 GiB); the result does not depend on it or on threads. Frames whose rows "
        "cannot be read directly (compressed XISF, TIFF) are decoded once to temporary files in "
        "temporary_directory (the system's by default), removed at the end.\n\n"
        "device (a GpuDevice, or None for the CPU) rejects and combines the samples there, as "
        "for integrate_frames, while the CPU's threads take a share of the rows; the image and "
        "the report are the same, bit for bit, as on the CPU. A device that cannot compute "
        "them exactly leaves the work to the CPU, and one that fails during the run leaves it "
        "the rest; the report's 'device_note' says so. Reading and the statistics of the "
        "frames run on the CPU.\n\n"
        "The image is 32-bit floating point with the first frame's keywords, NCOMBINE and "
        "HISTORY entries. The report is a dict: 'rejection' and 'normalisation' (the methods "
        "used), 'frames' (per frame a dict of 'path', lists per channel or Bayer position "
        "'median', 'noise' "
        "(1.4826 x MAD), 'offset', 'scale' and 'reference' (a sample v becomes (v - offset) x "
        "scale + reference), and 'rejected_low' and 'rejected_high'), per-channel lists "
        "'rejected_low' and 'rejected_high', 'non_finite_samples', 'rows_per_strip', "
        "'strip_count', 'decoded_frames', 'device', 'device_rows', 'device_cpu_pixels' and "
        "'device_note' (as for integrate_frames) and 'warnings' (frames listed twice, exposure, "
        "temperature, gain, offset or binning that differ from the first frame's).\n\n"
        "Raises ImageIoError for a file that cannot be read, ProcessError for frames of "
        "different sizes or that cannot be normalised, ParameterError for invalid options. "
        "Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def(
        "calibrate_frames", &calibrate, py::arg("frames"), py::arg("output_directory"),
        py::kw_only(), py::arg("master_bias") = py::none(), py::arg("master_dark") = py::none(),
        py::arg("master_flat") = py::none(), py::arg("master_flat_dark") = py::none(),
        py::arg("dark_includes_bias") = py::bool_(true), py::arg("dark_scaling") = py::none(),
        py::arg("scale_dark") = py::none(), py::arg("optimisation_threshold") = 3.0,
        py::arg("optimisation_window") = 0, py::arg("overscan") = py::none(),
        py::arg("flat_normalisation") = "automatic", py::arg("flat_trim") = 0.05,
        py::arg("minimum_flat") = 0.005, py::arg("input_pedestal") = "keyword",
        py::arg("input_pedestal_keyword") = "PEDESTAL", py::arg("input_pedestal_value") = 0.0,
        py::arg("pedestal") = py::none(), py::arg("pedestal_limit") = 1e-4, py::arg("clip") = true,
        py::arg("detect_data_numbers") = true, py::arg("skip_empty_frames") = true,
        py::arg("measure_noise") = true, py::arg("defect_map") = py::none(),
        py::arg("detect_defects") = false, py::arg("series_defects") = false,
        py::arg("hot_sigma") = 5.0, py::arg("cold_sigma") = 5.0, py::arg("star_fwhm") = "automatic",
        py::arg("defect_neighbours") = "automatic", py::arg("cosmetic_correction") = py::none(),
        py::arg("format") = py::none(), py::arg("sample_format") = "float32",
        py::arg("suffix") = "_calibrated", py::arg("existing") = py::none(),
        py::arg("overwrite") = py::none(), py::arg("stop_on_error") = false,
        py::arg("memory_budget") = static_cast<long long>(default_calibration_memory_budget()),
        py::arg("threads") = 0, py::arg("progress") = py::none(),
        with_credits(
            "Calibrates image files with master frames and writes each result into "
            "output_directory (made if needed), named after its input with the suffix and the "
            "extension of format ('fits' or 'xisf'; None for the input's if it is one of them, "
            "else FITS), in sample_format ('float32', or 'uint16' or 'uint32', which limit the "
            "results to 0 to 1) with the input's keywords and HISTORY entries.\n\n"
            "Every input, frames and masters, first loses its pedestal: input_pedestal 'keyword' "
            "(the absolute value of the keyword input_pedestal_keyword, in 16-bit data numbers; a "
            "value whose comment says 'units of the samples' is in those units, as earlier "
            "versions wrote it), 'literal' "
            "(input_pedestal_value data numbers) or 'none'. Inputs in data numbers rather than 0 "
            "to "
            "1 are taken back to 0 to 1 (detect_data_numbers); empty frames, whose samples all "
            "have one value, are skipped (skip_empty_frames).\n\n"
            "The result is (frame - bias - dark) / (flat / mean of the flat) + pedestal. "
            "master_dark is taken to contain the bias and is subtracted as it is "
            "(dark_includes_bias); with dark_includes_bias=False the master bias is subtracted as "
            "well; 'automatic' decides it from the masters: no bias where the dark's HISTORY says "
            "a master was subtracted when it was made, else, with master_bias, whether the dark's "
            "median lies above half the bias's, else True. dark_scaling says how the dark current "
            "is fitted to each light: 'automatic' (the default, also for None) subtracts a dark "
            "that fits the light as it is (exposures within 1 %, temperatures within 1 degree, the "
            "same gain, where both headers record them) and optimises one that does not; for a "
            "dark that fits it measures the factor all the same ('measured_dark_scale'), if there "
            "is a master bias or the dark is free of the bias, and warns "
            "where it lies more than three standard errors and more than 0.1 from 1. 'optimise' "
            "finds for each light the factor that leaves the least noise, "
            "measured on the pixels whose dark current lies more than optimisation_threshold "
            "standard deviations above its median, within the central square of "
            "optimisation_window pixels (0 for the whole frame), each less the median of its "
            "neighbours in the light and in the dark, so that stars, nebulae, gradients and "
            "vignetting do not move it; pixels in stars and outliers are left out. A factor "
            "whose standard error exceeds both 5 % of it and 0.025 is not used: the dark is then "
            "subtracted as "
            "it is, with a warning. A dark that contains the bias "
            "needs master_bias for this, without it the dark is subtracted as it is. "
            "'exposure_time' scales by the ratio of the dark times (DARKTIME, else DIT, else "
            "EXPTIME or EXPOSURE where no TEXPTIME is given), which needs master_bias for a dark "
            "that contains the bias; 'none' "
            "subtracts it as it is. scale_dark, read only without dark_scaling, stands for "
            "'exposure_time' (True) or 'none' (False). overscan, for sensors with covered areas, "
            "is "
            "the image area as 'x,y,width,height' followed by up to four regions 'source > "
            "target', "
            "separated by semicolons: the median of each source is subtracted from its target and "
            "the frames are cut to the image area, after the input pedestal; masters of the image "
            "area's size count as corrected already. The "
            "flat must be free of bias and dark signal, or master_flat_dark is subtracted from it "
            "first; it is scaled to a mean of 1 per channel, per CFA colour (red, green, blue, the "
            "greens together) or per place of the 2 x 2 cell (flat_normalisation 'automatic', "
            "'per_channel', 'per_cfa_colour' or 'per_cfa_site'), by its mean trimmed by flat_trim "
            "at each end. Where the scaled flat is below minimum_flat the result is NaN. pedestal "
            "is added in data numbers and recorded as PEDESTAL; 'automatic' gives each frame the "
            "smallest whole number that leaves at most pedestal_limit of its samples below 0 (at "
            "most 1000). None (the default) is 'automatic', and 0 with clip=False, as on the "
            "command line. clip (True by default) limits the results to 0 to 1; False keeps "
            "values below 0 and above 1. measure_noise writes the noise of each "
            "channel as NOISE00, NOISE01, ...\n\n"
            "Defective pixels are replaced in the calibrated frame, before clip, by the median of "
            "their neighbours that are finite and not defects (NaN if there is none), when "
            "defect_map names a defect map (see make_defect_map; its marked pixels are replaced in "
            "every frame, but for hot pixels that lie in stars and are not sharper than star_fwhm "
            "allows) or detect_defects is True: then pixels more than hot_sigma noise units "
            "above the median of their neighbours and sharper than a star whose core has the FWHM "
            "star_fwhm (in pixels) can be, and pixels more than cold_sigma units below it and "
            "below "
            "the darker quarter of the pixels around, are found in each frame. star_fwhm "
            "'automatic' (the default, also 0) chooses it for each frame: 0.8 x the median FWHM "
            "of its stars along their shortest axis, at most 2; 1 with fewer than 10 stars; for "
            "raw data of a colour filter array, which is not measured, 2 where defects are found "
            "with the test across the colours and 1 otherwise. A value set by hand above the "
            "width the stars measure gets a warning. defect_neighbours "
            "is "
            "'adjacent' (the eight "
            "adjacent pixels), 'cfa' (the eight of the same colour, two pixels away, for raw data "
            "of a colour filter array) or 'automatic' (cfa for a single-channel frame "
            "whose BAYERPAT names a Bayer pattern). series_defects True finds the defects that "
            "recur in the frames as well: "
            "every frame is calibrated once more before, levelled and divided by its noise, and "
            "the average of the frames is judged as one frame is, with hot_sigma, cold_sigma and "
            "star_fwhm in its own noise; a pixel found there that stands above (or below) its "
            "neighbours in nine of ten of the frames with a value there is replaced in every "
            "frame as a pixel of the defect map is. It finds hot pixels too faint for the test "
            "of a single frame (in raw colour data one brighter than hot_sigma in a frame, or one "
            "the other colours may carry, is kept) and needs at least 8 frames to calibrate (fewer "
            "find nothing). All three are off by default.\n\n"
            "cosmetic_correction (None by default) does the work of cosmetic_correct_frames within "
            "the calibration: a dict of its keyword arguments from master_dark to neighbours, with "
            "the same defaults (series included); master_dark True takes the defects of the "
            "calibration's master dark as it was loaded. It is applied after the bias, dark, flat "
            "and a fixed pedestal and before an automatic pedestal is chosen, the noise measured "
            "and clip, and takes the place of defect_map, detect_defects and series_defects; the "
            "counts go to each frame's 'defects'.\n\n"
            "Returns a dict: 'flat_normalisation' (None without a flat), 'flat_means', 'warnings', "
            "'frames' (per frame a dict of 'input', 'output', 'status' ('calibrated', 'failed', "
            "'skipped', 'kept' or 'not_started'), 'error', 'dark_scale' (None without a dark or a "
            "result), 'dark_scale_error' (the standard error of an optimised factor, also of one "
            "too uncertain to use; None otherwise), "
            "'dark_scaling' (how it was found: 'optimise', 'exposure_time' or 'none'), "
            "'dark_fits' (with 'automatic': whether the dark was taken as fitting the light, else "
            "None), 'measured_dark_scale' and 'measured_dark_scale_error' (with 'automatic' and "
            "a dark that fits: the factor measured but not applied, else None), "
            "'samples_without_flat', 'samples_below_zero', 'input_pedestal' and 'output_pedestal' "
            "(data numbers), 'data_number_scale', 'noise', 'cfa_pattern', "
            "'defects' (a dict of 'hot', 'cold', 'from_map', 'found', "
            "'replaced', 'without_neighbours', 'kept_in_stars' and 'star_width': the sharpest "
            "stars kept, None where nothing was judged by them, else a dict of 'fwhm', 'source' "
            "('given', 'measured', 'too_few_stars' or 'raw_colour'), 'measured' (the stars' "
            "width, None where not measured), 'stars' and 'text') and 'warnings' (settings that "
            "differ from the masters', too many defects found, star_fwhm set above the stars' "
            "width, samples outside 0 to 1 that an integer sample_format limited in the "
            "result)), "
            "'calibrated', 'failed', 'skipped', 'kept', 'dark_includes_bias' and "
            "'dark_bias_evidence' (what decided it: 'given', 'header' or 'medians') and "
            "'cosmetic_sources' (None without "
            "cosmetic_correction, else as 'sources' of cosmetic_correct_frames) and 'series' (as "
            "in cosmetic_correct_frames; None without series_defects or the cosmetic "
            "correction's series). A frame that fails does not stop the others unless "
            "stop_on_error; with a series, a frame that fails in its pass stops it, the frames "
            "that joined the series before are calibrated and the others are 'not_started'. "
            "Inputs are never overwritten. existing says what becomes of a frame "
            "whose result exists: 'fail' (the default), 'replace', or 'skip', which keeps the "
            "result and reports the frame as 'kept' without reading it; overwrite=True stands "
            "for 'replace'. "
            "Several frames are calibrated at once as memory_budget bytes allow (by default a "
            "quarter of the installed memory, at least 2 GiB and at most 32 GiB); the results do "
            "not "
            "depend on it or on threads. "
            "Raises ProcessError, ImageIoError or ParameterError for problems of the whole run, "
            "before any frame is read. Releases the GIL; progress and Ctrl-C work as for "
            "processes.",
            cosmetic_correction_credits()));
    m.def("make_superbias", &superbias_of, py::arg("bias"), py::kw_only(),
          py::arg("columns") = true, py::arg("rows") = false, py::arg("transform") = "median",
          py::arg("exclude_large_scale") = true, py::arg("layers") = 7, py::arg("trim") = 0.2,
          py::arg("bias_name") = "", py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Models the fixed pattern of a master bias (an Image) without its random noise and "
          "returns (superbias, report); save it with save_image and give its path to "
          "calibrate_frames as master_bias. Per channel: the large-scale structure is what "
          "remains after the multiscale transform (transform 'median', robust to hot pixels, or "
          "'starlet') removes layers (1 to 10) layers of scales 1, 2, 4, ... pixels; the pattern "
          "of the columns (columns) is the mean of each column of the master less the large "
          "scale, trimmed by trim (0 to 0.4) at each end; with rows, the pattern of the rows of "
          "what remains follows the same way; the superbias is the large scale plus the "
          "patterns. exclude_large_scale=False takes the means of the master as it is and leaves "
          "the large scale out. At least one of columns and rows is needed; fewer layers suit "
          "small sensors and masters of many frames.\n\n"
          "The image keeps the master's keywords but its noise keywords, with BIASMODL "
          "'superbias', BIASSRC (bias_name, when given) and HISTORY entries. The report is a dict "
          "of per-channel lists 'residual_noise' (1.4826 x MAD of the master less the model: the "
          "noise left out), 'column_spread' and 'row_spread' (the standard deviations of the "
          "patterns; 0 for one not modelled), and 'warnings' (columns or rows of the master "
          "without any value, which stay NaN). Raises ParameterError for invalid options. "
          "Releases the GIL; threads, progress and Ctrl-C work as for processes.");
    m.def("make_defect_map", &dark_defect_map, py::arg("dark"), py::kw_only(),
          py::arg("hot_sigma") = 20.0, py::arg("cold_sigma") = 20.0, py::arg("hot_share") = 0.0,
          py::arg("cold_share") = 0.0, py::arg("column_sigma") = 5.0,
          py::arg("neighbours") = "automatic", py::arg("dark_name") = "", py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Finds the defective pixels of a master dark (an Image) and returns (map, report). The "
          "map is an Image of the dark's size, 1 for hot pixels, 0.5 for cold ones and 0 "
          "elsewhere, with the keywords IMAGETYP, DEFHOT and DEFCOLD and HISTORY entries that "
          "name dark_name; save it with save_image and give its path to calibrate_frames as "
          "defect_map.\n\n"
          "Each pixel is compared with the median of its neighbours (neighbours as "
          "defect_neighbours of calibrate_frames); the differences, freed of the patterns of rows "
          "and columns, are measured in units of the local noise (1.4826 x MAD in tiles of 64 x "
          "64). Pixels more than hot_sigma units above are hot, more than cold_sigma below cold "
          "(0 leaves a test out); hot_share and cold_share add the worst share of the pixels "
          "(such as 0.001 for 0.1 %). Columns whose median lies more than column_sigma robust "
          "standard deviations from those of their neighbouring columns, compared with all "
          "columns, are defective in their whole height (0: every column counts as pattern).\n\n"
          "The report is a dict of 'neighbours', per-channel lists 'noise', 'hot', 'cold', "
          "'hot_columns' and 'cold_columns', 'pixels' (per channel) and 'warnings' (a map that "
          "marks more than 1 % of the pixels). Raises ParameterError for invalid limits. "
          "Releases the GIL; threads, progress and Ctrl-C work as for processes.");
    m.def(
        "cosmetic_correct_frames", &cosmetic_frames, py::arg("frames"), py::arg("output_directory"),
        py::kw_only(), py::arg("master_dark") = py::none(), py::arg("dark_hot_sigma") = 20.0,
        py::arg("dark_cold_sigma") = 20.0, py::arg("dark_hot_share") = 0.0,
        py::arg("dark_cold_share") = 0.0, py::arg("dark_hot_level") = py::none(),
        py::arg("dark_column_sigma") = 5.0, py::arg("defect_map") = py::none(),
        py::arg("defect_list") = py::none(), py::arg("detect") = true, py::arg("series") = true,
        py::arg("hot_sigma") = 5.0, py::arg("cold_sigma") = 5.0, py::arg("star_fwhm") = "automatic",
        py::arg("cfa_star_test") = true, py::arg("neighbours") = "automatic",
        py::arg("line_pattern") = py::none(), py::arg("format") = py::none(),
        py::arg("sample_format") = "float32", py::arg("suffix") = "_cc",
        py::arg("overwrite") = false, py::arg("stop_on_error") = false,
        py::arg("memory_budget") = static_cast<long long>(default_calibration_memory_budget()),
        py::arg("threads") = 0, py::arg("progress") = py::none(),
        with_credits(
            "Replaces the defective pixels of image files (hot, cold and dead pixels, defective "
            "columns and rows) by the median of their neighbours that are finite and not defects "
            "themselves (NaN if there is none) and writes each result into output_directory "
            "(made if needed), named after its input with the suffix; format, sample_format, "
            "overwrite, stop_on_error, memory_budget and threads work as for calibrate_frames. "
            "Use it on calibrated frames, before debayer_frames.\n\n"
            "The defects come from any of: master_dark (pixels more than dark_hot_sigma noise "
            "units above the median of their neighbours are hot, more than dark_cold_sigma below "
            "cold, the worst dark_hot_share and dark_cold_share of the pixels as well, every "
            "sample above dark_hot_level (0 to 1) when it is given, and columns more than "
            "dark_column_sigma robust deviations from the others in their whole height; see "
            "make_defect_map); defect_map (a map of the frames' size, as make_defect_map makes "
            "it); defect_list (a text file with one defect per line: 'pixel X Y', 'column X', "
            "'column X FIRST LAST', 'row Y' or 'row Y FIRST LAST', counted from 0 at the top "
            "left pixel, text after # ignored; listed pixels are always replaced); and, with "
            "detect, each frame itself: pixels more than hot_sigma noise units above the median "
            "of their neighbours and sharper than a star whose core has the FWHM star_fwhm (in "
            "pixels), and pixels more than cold_sigma units below it and below the darker "
            "quarter of the pixels around. star_fwhm 'automatic' (the default, also 0) chooses it "
            "for each frame as calibrate_frames says. Hot pixels of the dark or map that lie in "
            "stars are kept unless they are too sharp for star_fwhm. neighbours is 'adjacent', "
            "'cfa' (same "
            "colour, two pixels away) or 'automatic' (cfa for a single-channel frame "
            "whose BAYERPAT names a Bayer pattern). In raw colour data cfa_star_test also keeps a "
            "pixel as part of a star "
            "when the pixels of the other colours next to it carry the star's light on both "
            "axes.\n\n"
            "series (True by default) also finds the defects that recur in the frames: each "
            "frame is read once more before, levelled and divided by its noise, and the average "
            "of the frames is judged as one frame is, with hot_sigma, cold_sigma, star_fwhm and "
            "cfa_star_test in its own noise; a pixel found there that stands above (or below) "
            "its neighbours in nine of ten of the frames with a value there is replaced in every "
            "frame with the defects of the sources. It finds hot pixels too faint for the test "
            "of a single frame (in raw colour data one brighter than hot_sigma in a frame, or one "
            "the other colours may carry, is kept) and needs at least 8 frames: with fewer it "
            "finds "
            "nothing. A frame of another size or CFA pattern than the first fails; with "
            "stop_on_error it stops the series' pass, the frames before it are corrected and "
            "those after it are 'not_started'.\n\n"
            "line_pattern (None by default) removes after the defects the line pattern of each "
            "frame, as the process line_pattern_removal does: an offset of each row and column "
            "measured against the sky beside it. True takes the defaults; a dict may give "
            "'lines' ('both', 'rows' or 'columns'), 'partial', 'partial_limit', 'pieces', "
            "'protection', 'background_scale' and 'per_colour' as the process's parameters. "
            "The noise keywords NOISEnn are measured again.\n\n"
            "Returns a dict: 'sources' (a dict of 'dark_hot', 'dark_cold', 'dark_columns', "
            "'from_map', 'listed' and 'warnings'), 'series' (None with series False, else a dict "
            "of 'frames', 'judged' (False below 8 frames), 'hot', 'cold', 'star_width' (as in "
            "'defects', for the average; None where not judged) and 'text'), 'frames' (per "
            "frame a dict of 'input', 'output', 'status' ('corrected', 'failed' or "
            "'not_started'), 'error', 'neighbours', 'defects', as in calibrate_frames, "
            "'line_pattern': None without it, else a dict "
            "of 'summary', 'changed', 'planes' (per channel or colour: 'channel', 'place', "
            "'noise_before', 'noise_after', 'rows_found', 'columns_found', 'row_rms', "
            "'column_rms', 'partial_lines', 'object_share') and 'warnings', and 'warnings' "
            "(star_fwhm set above the stars' width, samples outside 0 to 1 that an integer "
            "sample_format limited in the result)), "
            "'corrected' and 'failed'. Raises "
            "ProcessError (such as for nothing to correct), ImageIoError or ParameterError for "
            "problems of the whole run, before any frame is read. Releases the GIL; progress and "
            "Ctrl-C work as for processes.",
            cosmetic_correction_credits()));
    m.def("cosmetic_correct_image", &cosmetic_image, py::arg("image"), py::kw_only(),
          py::arg("master_dark") = py::none(), py::arg("dark_hot_sigma") = 20.0,
          py::arg("dark_cold_sigma") = 20.0, py::arg("dark_hot_share") = 0.0,
          py::arg("dark_cold_share") = 0.0, py::arg("dark_hot_level") = py::none(),
          py::arg("dark_column_sigma") = 5.0, py::arg("defect_map") = py::none(),
          py::arg("defect_list") = py::none(), py::arg("detect") = true, py::arg("hot_sigma") = 5.0,
          py::arg("cold_sigma") = 5.0, py::arg("star_fwhm") = "automatic",
          py::arg("cfa_star_test") = true, py::arg("neighbours") = "automatic",
          py::arg("line_pattern") = py::none(), py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          with_credits(
              "Cosmetic correction of one Image, with the options of cosmetic_correct_frames; "
              "returns (corrected image, report), the image given is not changed. The report is a "
              "dict of 'neighbours', 'defects', 'warnings', 'sources' and 'line_pattern' as in "
              "cosmetic_correct_frames. "
              "Releases the GIL; threads, progress and Ctrl-C work as for processes.",
              cosmetic_correction_credits()));
    m.def("debayer_frames", &debayer_frame_list, py::arg("frames"), py::arg("output_directory"),
          py::kw_only(), py::arg("method") = "rcd", py::arg("pattern") = py::none(),
          py::arg("measure_noise") = true, py::arg("output") = "colour",
          py::arg("format") = py::none(), py::arg("sample_format") = "float32",
          py::arg("suffix") = "_debayered", py::arg("overwrite") = false,
          py::arg("stop_on_error") = false,
          py::arg("memory_budget") = static_cast<long long>(default_calibration_memory_budget()),
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          with_credits(
              "Makes the raw frames of a one-shot colour camera (one channel in which each pixel "
              "saw one colour of a Bayer pattern) into colour images and writes each result into "
              "output_directory (made if needed), named after its input with the suffix; format, "
              "sample_format, overwrite, stop_on_error, memory_budget and threads work as for "
              "calibrate_frames.\n\n"
              "method is 'rcd' (ratio corrected demosaicing: sharp, with round stars and the "
              "fewest colour fringes), 'vng' (variable number of gradients), 'bilinear' (soft, "
              "with colour fringes at stars) or 'superpixel' (each cell of 2 x 2 pixels becomes "
              "one pixel; the astrometric solution is removed and the pixel size doubled). pattern "
              "is the pattern of the top left pixel ('RGGB', 'BGGR', 'GRBG' or 'GBRG'); None reads "
              "it from each frame: the colour filter array of an XISF file, else BAYERPAT moved by "
              "XBAYROFF and YBAYROFF and by the row order of a FITS file stored bottom up. X-Trans "
              "patterns are refused. output is 'colour' (one colour image), 'channels' (the red, "
              "green and blue channels as three files with _R, _G and _B after the suffix) or "
              "'both'. measure_noise writes the noise of each colour, measured on its own samples, "
              "as NOISE00 to NOISE02, and the PSF signal of the colour image as PSFFLX00 and the "
              "keywords beside it. A pixel whose sample is NaN is NaN in every channel; with "
              "superpixel a colour is NaN only where no sample of it in the cell has a value.\n\n"
              "Returns a dict: 'frames' (per frame a dict of 'input', 'outputs', 'status' "
              "('debayered', 'failed' or 'not_started'), 'error', 'method', 'pattern', "
              "'pattern_source' ('given', 'bayerpat' or 'xisf'), 'non_finite_samples', 'noise' and "
              "'warnings', with samples outside 0 to 1 that an integer sample_format limited in "
              "the files), 'debayered' and 'failed'. A frame without a pattern or with several "
              "channels fails with a message. Raises ProcessError or ParameterError for problems "
              "of the whole run, before any frame is read. Releases the GIL; progress and Ctrl-C "
              "work as for processes.",
              debayer_credits()));
    m.def("debayer_image", &debayer_one_image, py::arg("image"), py::kw_only(),
          py::arg("method") = "rcd", py::arg("pattern") = py::none(),
          py::arg("measure_noise") = true, py::arg("threads") = 0, py::arg("progress") = py::none(),
          with_credits(
              "Debayers one Image with the options of debayer_frames (pattern None reads BAYERPAT, "
              "XBAYROFF and YBAYROFF of its keywords) and returns (colour image, report); the "
              "image given is not changed. The report is a dict of 'method', 'pattern', "
              "'pattern_source', 'non_finite_samples', 'noise' and 'warnings'. Raises ProcessError "
              "for an image that is not a raw mosaic or has no pattern. Releases the GIL; threads, "
              "progress and Ctrl-C work as for processes.",
              debayer_credits()));
}

} // namespace starbench::python
