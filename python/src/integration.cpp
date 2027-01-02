// SPDX-License-Identifier: GPL-3.0-or-later

// Integration of registered frames and drizzle integration of a registration record from Python
// (starbench/integration.h, starbench/drizzle.h): runs with the GIL released and returns the
// result with its report as a dict. See module.cpp for the rules on
// engine calls, progress and cancellation.

#include "binding.h"

#include <starbench/common_area.h>
#include <starbench/drizzle.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>
#include <pybind11/stl/filesystem.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

py::tuple rectangle_tuple(const PixelRectangle& r) {
    return py::make_tuple(r.x, r.y, r.width, r.height);
}

/// The area all frames cover of a report as a dict (starbench/common_area.h).
py::dict common_area_dict(const CommonArea& area, bool cropped) {
    py::list limiting;
    for (const LimitingFrame& frame : area.limiting) {
        py::list sides;
        for (const auto& [on, name] :
             {std::pair{frame.left, "left"}, std::pair{frame.top, "top"},
              std::pair{frame.right, "right"}, std::pair{frame.bottom, "bottom"}}) {
            if (on) {
                sides.append(name);
            }
        }
        py::dict entry;
        entry["frame"] = frame.frame;
        entry["pixels"] = frame.pixels;
        entry["sides"] = std::move(sides);
        limiting.append(std::move(entry));
    }
    py::dict entries;
    entries["found"] = area.found();
    entries["rectangle"] = rectangle_tuple(area.rectangle);
    entries["frames"] = area.frames;
    entries["required"] = area.required;
    entries["share"] = area.share;
    entries["kept_share"] = area.kept_share();
    entries["limiting"] = std::move(limiting);
    entries["cropped"] = cropped;
    return entries;
}

py::dict crop_area_of(const py::handle& image) {
    const Image copy = image_value(image);
    CropArea area;
    {
        const py::gil_scoped_release release;
        area = crop_area(copy);
    }
    py::dict entries;
    entries["usable"] = area.usable();
    entries["rectangle"] = rectangle_tuple(area.rectangle);
    entries["source"] = area.source == CropAreaSource::record ? "record" : "samples";
    entries["refusal"] = area.refusal;
    entries["frames"] = area.record ? py::cast(area.record->frames) : py::none();
    entries["required"] = area.record ? py::cast(area.record->required) : py::none();
    entries["share"] = area.record ? py::cast(area.record->share) : py::none();
    py::object border = py::none();
    if (area.samples) {
        border = py::str(area.samples->border == EmptyBorder::not_a_number ? "not_a_number"
                         : area.samples->border == EmptyBorder::zero       ? "zero"
                                                                           : "none");
    }
    entries["border"] = std::move(border);
    py::dict parameters;
    if (area.usable()) {
        parameters["mode"] = "rectangle";
        parameters["left"] = area.rectangle.x;
        parameters["top"] = area.rectangle.y;
        parameters["width"] = area.rectangle.width;
        parameters["height"] = area.rectangle.height;
    }
    entries["parameters"] = std::move(parameters);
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

std::string noise_source_text(NoiseSource source) {
    switch (source) {
    case NoiseSource::keyword:
        return "keyword";
    case NoiseSource::measured:
        return "measured";
    case NoiseSource::none:
        break;
    }
    return "none";
}

py::object image_or_none(std::optional<Image>& image) {
    if (!image) {
        return py::none();
    }
    return py::cast(std::make_unique<PyImage>(std::move(*image)));
}

py::dict integration_report(Integration& result) {
    const IntegrationReport& report = result.report;
    const IntegrationOptions& options = report.options;
    py::list frames;
    for (const IntegratedFrame& frame : report.frames) {
        py::dict entry;
        entry["path"] = py::cast(frame.path);
        entry["included"] = frame.included;
        entry["location"] = number_list(frame.location);
        entry["scale"] = number_list(frame.scale);
        entry["noise"] = number_list(frame.noise);
        entry["noise_source"] = noise_source_text(frame.noise_source);
        entry["weight"] = number_list(frame.weight);
        entry["psf_signal_source"] = noise_source_text(frame.psf_signal_source);
        entry["psf_signal_weight"] = number_list(frame.psf_signal_weight);
        entry["psf_snr"] = number_list(frame.psf_snr);
        entry["sensor_excess"] = number_list(frame.sensor_excess);
        entry["rejection_offset"] = number_list(frame.rejection_offset);
        entry["rejection_scale"] = number_list(frame.rejection_scale);
        entry["rejection_reference"] = number_list(frame.rejection_reference);
        entry["output_offset"] = number_list(frame.output_offset);
        entry["output_scale"] = number_list(frame.output_scale);
        entry["output_reference"] = number_list(frame.output_reference);
        entry["rejected_low"] = py::cast(frame.rejected_low);
        entry["rejected_high"] = py::cast(frame.rejected_high);
        entry["range_low"] = py::cast(frame.range_low);
        entry["range_high"] = py::cast(frame.range_high);
        entry["invalid_local_normalisation"] = frame.invalid_local_normalisation;
        entry["weight_overshoot"] = frame.weight_overshoot;
        frames.append(std::move(entry));
    }
    py::dict entries;
    entries["combination"] = std::string(identifier(options.combination));
    entries["normalisation"] = std::string(identifier(options.output_normalisation));
    entries["rejection_normalisation"] = std::string(identifier(options.rejection_normalisation));
    entries["scale_estimator"] = std::string(identifier(options.scale_estimator));
    entries["weights"] = std::string(identifier(options.weighting));
    entries["weight_overshoot"] = std::string(identifier(options.weight_overshoot));
    entries["rejection"] = std::string(identifier(options.rejection));
    entries["sensor_gain"] = options.sensor_gain;
    entries["sensor_gain_from_header"] = options.sensor_gain_from_header;
    entries["sensor_read_noise"] = options.sensor_read_noise;
    entries["reference"] = report.reference;
    entries["local_rejection"] = report.local_rejection;
    entries["local_output"] = report.local_output;
    entries["local_reference"] = report.local_reference;
    entries["included"] = report.included;
    entries["region"] =
        py::make_tuple(report.region.x, report.region.y, report.region.width, report.region.height);
    entries["frames"] = std::move(frames);
    entries["rejected_low"] = py::cast(report.rejected_low);
    entries["rejected_high"] = py::cast(report.rejected_high);
    entries["range_low"] = py::cast(report.range_low);
    entries["range_high"] = py::cast(report.range_high);
    entries["all_rejected_pixels"] = py::cast(report.all_rejected_pixels);
    entries["non_finite_samples"] = report.non_finite_samples;
    entries["location"] = number_list(report.location);
    entries["scale"] = number_list(report.scale);
    entries["noise"] = number_list(report.noise);
    entries["measured_noise"] = number_list(report.measured_noise);
    entries["noise_reduction"] = number_list(report.noise_reduction);
    entries["rows_per_strip"] = report.rows_per_strip;
    entries["strip_count"] = report.strip_count;
    entries["strip_bytes"] = report.strip_bytes;
    entries["decoded_frames"] = report.decoded_frames;
    entries["device"] = report.device;
    entries["device_rows"] = report.device_rows;
    entries["device_cpu_pixels"] = report.device_cpu_pixels;
    entries["device_note"] = report.device_note;
    entries["warnings"] = py::cast(report.warnings);
    entries["common_area"] = common_area_dict(report.common_area, report.cropped_to_common_area);
    entries["low_rejection_map"] = image_or_none(result.low_rejection_map);
    entries["high_rejection_map"] = image_or_none(result.high_rejection_map);
    return entries;
}

py::tuple integrate(
    const std::vector<std::filesystem::path>& frames, const std::string& combination,
    const std::string& normalisation, const std::string& rejection_normalisation,
    const std::string& scale_estimator, const std::string& weights,
    const std::string& weight_keyword, const std::string& weight_formula, double minimum_weight,
    const std::string& weight_overshoot, double weight_overshoot_limit, const py::object& reference,
    const std::string& rejection, double sigma_low, double sigma_high, long long min_max_low,
    long long min_max_high, double percentile_low, double percentile_high, bool clip_low,
    bool clip_high, double sensor_gain, bool sensor_gain_from_header, double sensor_read_noise,
    double sensor_scale_noise, double sensor_full_scale, double winsorisation_cutoff,
    double linear_fit_low, double linear_fit_high, double esd_outliers, double esd_significance,
    double esd_low_relaxation, const std::string& large_scale,
    const std::pair<long long, long long>& large_scale_layers,
    const std::pair<long long, long long>& large_scale_growth, std::optional<double> range_low,
    std::optional<double> range_high, bool rejection_maps, bool map_range_rejection,
    bool evaluate_noise, double common_area_share, bool crop_to_common_area,
    const std::optional<std::tuple<long long, long long, long long, long long>>& region,
    const py::object& local_normalisation, bool local_rejection, bool local_output,
    bool local_fallback, long long memory_budget,
    const std::optional<std::filesystem::path>& temporary_directory,
    const DeviceObject& device_object, long long threads, const ProgressObject& progress) {
    IntegrationOptions options;
    options.combination = choice_argument<IntegrationCombination>(
        combination, "combination", &integration_combination_from,
        integration_combination_identifiers());
    options.output_normalisation = choice_argument<IntegrationNormalisation>(
        normalisation, "normalisation", &integration_normalisation_from,
        integration_normalisation_identifiers());
    options.rejection_normalisation = choice_argument<IntegrationNormalisation>(
        rejection_normalisation, "rejection_normalisation", &integration_normalisation_from,
        integration_normalisation_identifiers());
    options.scale_estimator = choice_argument<ScaleEstimator>(
        scale_estimator, "scale_estimator", &scale_estimator_from, scale_estimator_identifiers());
    options.weighting = choice_argument<IntegrationWeighting>(
        weights, "weights", &integration_weighting_from, integration_weighting_identifiers());
    options.weight_keyword = weight_keyword;
    options.weight_formula = weight_formula;
    options.minimum_weight = minimum_weight;
    options.weight_overshoot =
        choice_argument<WeightOvershoot>(weight_overshoot, "weight_overshoot",
                                         &weight_overshoot_from, weight_overshoot_identifiers());
    options.weight_overshoot_limit = weight_overshoot_limit;
    if (py::isinstance<py::str>(reference)) {
        if (reference.cast<std::string>() != "best") {
            throw ParameterError("reference", "use the index of a frame or 'best'");
        }
        options.reference_highest_weight = true;
    } else {
        options.reference_frame = count_argument(reference.cast<long long>(), "reference");
    }
    options.rejection = choice_argument<IntegrationRejection>(
        rejection, "rejection", &integration_rejection_from, integration_rejection_identifiers());
    options.sigma_low = sigma_low;
    options.sigma_high = sigma_high;
    options.min_max_low = count_argument(min_max_low, "min_max_low");
    options.min_max_high = count_argument(min_max_high, "min_max_high");
    options.percentile_low = percentile_low;
    options.percentile_high = percentile_high;
    options.clip_low = clip_low;
    options.clip_high = clip_high;
    options.sensor_gain = sensor_gain;
    options.sensor_gain_from_header = sensor_gain_from_header;
    options.sensor_read_noise = sensor_read_noise;
    options.sensor_scale_noise = sensor_scale_noise;
    options.sensor_full_scale = sensor_full_scale;
    options.winsorisation_cutoff = winsorisation_cutoff;
    options.linear_fit_low = linear_fit_low;
    options.linear_fit_high = linear_fit_high;
    options.esd_outliers = esd_outliers;
    options.esd_significance = esd_significance;
    options.esd_low_relaxation = esd_low_relaxation;
    if (large_scale != "none" && large_scale != "low" && large_scale != "high" &&
        large_scale != "both") {
        throw ParameterError("large_scale",
                             "'" + large_scale + "' is not 'none', 'low', 'high' or 'both'");
    }
    options.large_scale_low = large_scale == "low" || large_scale == "both";
    options.large_scale_high = large_scale == "high" || large_scale == "both";
    const auto layer_count = [](long long value, const char* name) {
        if (value < 0) {
            throw ParameterError(name, std::to_string(value) + " is negative");
        }
        return static_cast<std::size_t>(value);
    };
    options.large_scale_low_layers = layer_count(large_scale_layers.first, "large_scale_layers");
    options.large_scale_high_layers = layer_count(large_scale_layers.second, "large_scale_layers");
    options.large_scale_low_growth = layer_count(large_scale_growth.first, "large_scale_growth");
    options.large_scale_high_growth = layer_count(large_scale_growth.second, "large_scale_growth");
    options.range_low = range_low.has_value();
    options.range_low_limit = range_low.value_or(0.0);
    options.range_high = range_high.has_value();
    options.range_high_limit = range_high.value_or(1.0);
    options.rejection_maps = rejection_maps;
    options.map_range_rejection = map_range_rejection;
    options.evaluate_noise = evaluate_noise;
    options.common_area_share = common_area_share;
    options.crop_to_common_area = crop_to_common_area;
    if (region) {
        const auto& [x, y, width, height] = *region;
        options.region =
            IntegrationRegion{count_argument(x, "region"), count_argument(y, "region"),
                              count_argument(width, "region"), count_argument(height, "region")};
    }
    if (memory_budget < 1) {
        throw ParameterError("memory_budget", "the memory budget must be at least 1 byte, not " +
                                                  std::to_string(memory_budget));
    }
    options.memory_budget = static_cast<std::size_t>(memory_budget);
    if (temporary_directory) {
        options.temporary_directory = *temporary_directory;
    }
    options.local_rejection = local_rejection;
    options.local_output = local_output;
    options.local_fallback = local_fallback;
    if (py::isinstance<py::bool_>(local_normalisation)) {
        if (local_normalisation.cast<bool>()) {
            options.local_normalisation = find_local_normalisation(frames);
        }
    } else if (!local_normalisation.is_none()) {
        options.local_normalisation =
            find_local_normalisation(frames, local_normalisation.cast<std::filesystem::path>());
    } else if (options.output_normalisation == IntegrationNormalisation::local ||
               options.rejection_normalisation == IntegrationNormalisation::local) {
        options.local_normalisation = find_local_normalisation(frames);
    }

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call, also if the device object is closed meanwhile, and released before
    // the call is unregistered, so that the interpreter's shutdown finds no device in use.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    // A caution (such as noise measured on resampled frames) goes with the warnings.
    std::vector<std::string> cautions;
    context.cautions = [&cautions](std::string_view message) { cautions.emplace_back(message); };
    Integration result;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        result = integrate_frames(frames, options, context);
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    for (std::string& caution : cautions) {
        result.report.warnings.push_back(std::move(caution));
    }
    py::dict report = integration_report(result);
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result.image)));
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(report));
}

py::dict drizzle_report(Drizzle& result) {
    const DrizzleReport& report = result.report;
    const DrizzleOptions& options = report.options;
    py::list frames;
    for (const DrizzledFrame& frame : report.frames) {
        py::dict entry;
        entry["recorded"] = py::cast(frame.recorded);
        entry["path"] = py::cast(frame.path);
        entry["is_reference"] = frame.is_reference;
        entry["included"] = frame.included;
        entry["reason"] = frame.reason;
        entry["mosaic"] = frame.mosaic;
        entry["pattern"] = frame.pattern;
        entry["location"] = number_list(frame.location);
        entry["scale"] = number_list(frame.scale);
        entry["noise"] = number_list(frame.noise);
        entry["noise_source"] = noise_source_text(frame.noise_source);
        entry["weight"] = number_list(frame.weight);
        entry["output_offset"] = number_list(frame.output_offset);
        entry["output_scale"] = number_list(frame.output_scale);
        entry["output_reference"] = number_list(frame.output_reference);
        entry["rejected_low"] = py::cast(frame.rejected_low);
        entry["rejected_high"] = py::cast(frame.rejected_high);
        entry["unusable_samples"] = frame.unusable_samples;
        entry["dropped_samples"] = frame.dropped_samples;
        frames.append(std::move(entry));
    }
    py::dict entries;
    entries["scale"] = options.scale;
    entries["drop_shrink"] = options.drop_shrink;
    entries["kernel"] = std::string(identifier(options.kernel));
    entries["normalisation"] = std::string(identifier(options.integration.output_normalisation));
    entries["weights"] = std::string(identifier(options.integration.weighting));
    entries["weight_overshoot"] = std::string(identifier(options.integration.weight_overshoot));
    entries["rejection"] = std::string(identifier(options.integration.rejection));
    entries["sensor_gain"] = options.integration.sensor_gain;
    entries["sensor_gain_from_header"] = options.integration.sensor_gain_from_header;
    entries["sensor_read_noise"] = options.integration.sensor_read_noise;
    entries["reference_path"] = py::cast(report.reference_path);
    entries["reference_image"] = report.reference_image;
    entries["reference_width"] = report.reference_width;
    entries["reference_height"] = report.reference_height;
    entries["reference"] = report.reference;
    entries["included"] = report.included;
    entries["colour_mosaic"] = report.colour_mosaic;
    entries["width"] = report.width;
    entries["height"] = report.height;
    entries["channels"] = report.channels;
    entries["frames"] = std::move(frames);
    entries["empty_pixels"] = py::cast(report.empty_pixels);
    entries["empty_share"] = number_list(report.empty_share);
    entries["median_weight"] = number_list(report.median_weight);
    entries["rejected_low"] = py::cast(report.rejected_low);
    entries["rejected_high"] = py::cast(report.rejected_high);
    entries["first_pass"] = report.first_pass;
    entries["rejection_fwhm"] = std::isfinite(report.rejection_fwhm)
                                    ? py::object(py::float_(report.rejection_fwhm))
                                    : py::object(py::none());
    entries["temporary_bytes"] = report.temporary_bytes;
    entries["device"] = report.device;
    entries["device_rows"] = report.device_rows;
    entries["device_cpu_pixels"] = report.device_cpu_pixels;
    entries["device_note"] = report.device_note;
    entries["common_area"] = common_area_dict(report.common_area, report.cropped_to_common_area);
    entries["warnings"] = py::cast(report.warnings);
    return entries;
}

py::tuple drizzle(
    const std::filesystem::path& record, double scale, double drop_shrink,
    const std::string& kernel, const std::string& normalisation,
    const std::string& rejection_normalisation, const std::string& scale_estimator,
    const std::string& reference, const std::string& weights, const std::string& weight_keyword,
    const std::string& weight_formula, double minimum_weight, const std::string& weight_overshoot,
    double weight_overshoot_limit, const std::string& rejection, double sigma_low,
    double sigma_high, double winsorisation_cutoff, double linear_fit_low, double linear_fit_high,
    double esd_outliers, double esd_significance, double esd_low_relaxation, long long min_max_low,
    long long min_max_high, double percentile_low, double percentile_high, bool clip_low,
    bool clip_high, double sensor_gain, bool sensor_gain_from_header, double sensor_read_noise,
    double sensor_scale_noise, double sensor_full_scale, std::optional<double> range_low,
    std::optional<double> range_high, double rejection_tolerance, bool grow_rejection,
    bool weight_map, double common_area_share, bool crop_to_common_area, long long memory_budget,
    const std::optional<std::filesystem::path>& temporary_directory,
    const DeviceObject& device_object, long long threads, const ProgressObject& progress) {
    DrizzleOptions options;
    options.scale = scale;
    options.drop_shrink = drop_shrink;
    options.kernel = choice_argument<DrizzleKernel>(kernel, "kernel", &drizzle_kernel_from,
                                                    drizzle_kernel_identifiers());
    options.rejection_tolerance = rejection_tolerance;
    options.grow_rejection = grow_rejection;
    options.weight_map = weight_map;
    IntegrationOptions& integration = options.integration;
    integration.output_normalisation = choice_argument<IntegrationNormalisation>(
        normalisation, "normalisation", &integration_normalisation_from,
        integration_normalisation_identifiers());
    integration.rejection_normalisation = choice_argument<IntegrationNormalisation>(
        rejection_normalisation, "rejection_normalisation", &integration_normalisation_from,
        integration_normalisation_identifiers());
    integration.scale_estimator = choice_argument<ScaleEstimator>(
        scale_estimator, "scale_estimator", &scale_estimator_from, scale_estimator_identifiers());
    if (reference != "record" && reference != "best") {
        throw ParameterError("reference",
                             "unknown value '" + reference + "'; use 'record' or 'best'");
    }
    integration.reference_highest_weight = reference == "best";
    integration.weighting = choice_argument<IntegrationWeighting>(
        weights, "weights", &integration_weighting_from, integration_weighting_identifiers());
    integration.weight_keyword = weight_keyword;
    integration.weight_formula = weight_formula;
    integration.minimum_weight = minimum_weight;
    integration.weight_overshoot =
        choice_argument<WeightOvershoot>(weight_overshoot, "weight_overshoot",
                                         &weight_overshoot_from, weight_overshoot_identifiers());
    integration.weight_overshoot_limit = weight_overshoot_limit;
    integration.rejection = choice_argument<IntegrationRejection>(
        rejection, "rejection", &integration_rejection_from, integration_rejection_identifiers());
    integration.sigma_low = sigma_low;
    integration.sigma_high = sigma_high;
    integration.winsorisation_cutoff = winsorisation_cutoff;
    integration.linear_fit_low = linear_fit_low;
    integration.linear_fit_high = linear_fit_high;
    integration.esd_outliers = esd_outliers;
    integration.esd_significance = esd_significance;
    integration.esd_low_relaxation = esd_low_relaxation;
    integration.min_max_low = count_argument(min_max_low, "min_max_low");
    integration.min_max_high = count_argument(min_max_high, "min_max_high");
    integration.percentile_low = percentile_low;
    integration.percentile_high = percentile_high;
    integration.clip_low = clip_low;
    integration.clip_high = clip_high;
    integration.sensor_gain = sensor_gain;
    integration.sensor_gain_from_header = sensor_gain_from_header;
    integration.sensor_read_noise = sensor_read_noise;
    integration.sensor_scale_noise = sensor_scale_noise;
    integration.sensor_full_scale = sensor_full_scale;
    integration.range_low = range_low.has_value();
    integration.range_low_limit = range_low.value_or(0.0);
    integration.range_high = range_high.has_value();
    integration.range_high_limit = range_high.value_or(1.0);
    integration.common_area_share = common_area_share;
    integration.crop_to_common_area = crop_to_common_area;
    if (memory_budget < 1) {
        throw ParameterError("memory_budget", "the memory budget must be at least 1 byte, not " +
                                                  std::to_string(memory_budget));
    }
    integration.memory_budget = static_cast<std::size_t>(memory_budget);
    if (temporary_directory) {
        integration.temporary_directory = *temporary_directory;
    }

    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    // Kept for the whole call and released before it is unregistered, as in integrate.
    const std::shared_ptr<GpuDevice> device = device_argument(device_object);
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.gpu.device = device.get();
    Drizzle result;
    bridge.report(0.0);
    try {
        const py::gil_scoped_release release;
        result = drizzle_frames(record, options, context);
    } catch (...) {
        bridge.rethrow_kept_exception();
        throw;
    }
    bridge.rethrow_kept_exception();
    py::dict report = drizzle_report(result);
    py::object image = py::cast(std::make_unique<PyImage>(std::move(result.image)));
    py::object weight_image = image_or_none(result.weight_map);
    bridge.report(1.0);
    return py::make_tuple(std::move(image), std::move(weight_image), std::move(report));
}

} // namespace

void register_integration(py::module_& m) {
    const IntegrationOptions defaults;
    m.def(
        "integrate_frames", &integrate, py::arg("frames"), py::kw_only(),
        py::arg("combination") = "average", py::arg("normalisation") = "additive_with_scaling",
        py::arg("rejection_normalisation") = "additive_with_scaling",
        py::arg("scale_estimator") = "biweight_midvariance", py::arg("weights") = "noise",
        py::arg("weight_keyword") = "",
        py::arg("weight_formula") = IntegrationOptions{}.weight_formula,
        py::arg("minimum_weight") = defaults.minimum_weight, py::arg("weight_overshoot") = "none",
        py::arg("weight_overshoot_limit") = defaults.weight_overshoot_limit,
        py::arg("reference") = 0, py::arg("rejection") = "winsorised_sigma_clipping",
        py::arg("sigma_low") = defaults.sigma_low, py::arg("sigma_high") = defaults.sigma_high,
        py::arg("min_max_low") = 1, py::arg("min_max_high") = 1,
        py::arg("percentile_low") = defaults.percentile_low,
        py::arg("percentile_high") = defaults.percentile_high, py::arg("clip_low") = true,
        py::arg("clip_high") = true, py::arg("sensor_gain") = defaults.sensor_gain,
        py::arg("sensor_gain_from_header") = defaults.sensor_gain_from_header,
        py::arg("sensor_read_noise") = defaults.sensor_read_noise,
        py::arg("sensor_scale_noise") = defaults.sensor_scale_noise,
        py::arg("sensor_full_scale") = defaults.sensor_full_scale,
        py::arg("winsorisation_cutoff") = defaults.winsorisation_cutoff,
        py::arg("linear_fit_low") = defaults.linear_fit_low,
        py::arg("linear_fit_high") = defaults.linear_fit_high,
        py::arg("esd_outliers") = defaults.esd_outliers,
        py::arg("esd_significance") = defaults.esd_significance,
        py::arg("esd_low_relaxation") = defaults.esd_low_relaxation,
        py::arg("large_scale") = "none",
        py::arg("large_scale_layers") = std::pair<long long, long long>(
            static_cast<long long>(defaults.large_scale_low_layers),
            static_cast<long long>(defaults.large_scale_high_layers)),
        py::arg("large_scale_growth") = std::pair<long long, long long>(
            static_cast<long long>(defaults.large_scale_low_growth),
            static_cast<long long>(defaults.large_scale_high_growth)),
        py::arg("range_low") = defaults.range_low_limit, py::arg("range_high") = py::none(),
        py::arg("rejection_maps") = true, py::arg("map_range_rejection") = true,
        py::arg("evaluate_noise") = true, py::arg("common_area_share") = defaults.common_area_share,
        py::arg("crop_to_common_area") = false, py::arg("region") = py::none(),
        py::arg("local_normalisation") = py::none(), py::arg("local_rejection") = true,
        py::arg("local_output") = true, py::arg("local_fallback") = false,
        py::arg("memory_budget") = static_cast<long long>(default_frame_memory_budget()),
        py::arg("temporary_directory") = py::none(), py::arg("device") = py::none(),
        py::arg("threads") = 0, py::arg("progress") = py::none(),
        with_credits(
            "Integrates registered image files of equal size and channel count into one image: "
            "each frame normalised to the reference frame, outlying samples of every pixel "
            "rejected, the rest combined with the frames' weights. Returns (image, report).\n\n"
            "combination is 'average' (weighted), 'median', 'minimum' or 'maximum'. normalisation "
            "(of the samples combined) and rejection_normalisation (of those the rejection judges) "
            "are 'none', 'additive', 'multiplicative', 'additive_with_scaling' or "
            "'multiplicative_with_scaling' (k v m0 / m, k the ratio of the scales), by the median "
            "and the scale of each channel against the reference frame, or 'local' (the frames' "
            "local normalisation data, from local_normalisation or else beside the frames); "
            "scale_estimator is 'mad', "
            "'average_absolute_deviation' or 'biweight_midvariance' (the default). weights is "
            "'noise' (inverse "
            "variance 1 / (k sigma)^2), 'snr' (scale^2 / sigma^2), 'psf_signal' (the light of the "
            "stars inside their fitted profiles times its concentration, over the noise and the "
            "background spread), 'psf_snr' (the stars' light squared over the noise squared), "
            "'exposure_time', 'keyword' (the "
            "number in weight_keyword), 'formula' (weight_formula), 'stored' or 'none'; the noise "
            "sigma comes from the keywords NOISE00, "
            "NOISE01, ..., the PSF signal from PSFFLX00, ... (calibration writes them for mono "
            "frames, debayering for colour frames), and both are measured where they are missing "
            "(on registered frames less exactly; the report's warnings then say so). Frames whose "
            "weight is below "
            "minimum_weight of the highest are left out; a reference among them gives its place to "
            "the frame of the highest weight, and a frame of more than 3 times the median weight "
            "is named in the warnings. weight_overshoot 'median' or 'leave_out' protects against "
            "a weight that overshoots, above weight_overshoot_limit (10) times the upper "
            "quartile of the weights in a channel (from four frames with a weight): the frame "
            "counts with the median weight, or is left out; 'none' (the default) keeps every "
            "weight; such frames are marked 'weight_overshoot' in the report and named in its "
            "warnings. reference is the index of the reference "
            "frame or 'best' for the frame of the highest weight.\n\n"
            "rejection is 'none', 'min_max' (min_max_low, min_max_high), "
            "'percentile_clipping' "
            "(percentile_low, percentile_high: fractions of the median), 'sigma_clipping', "
            "'winsorised_sigma_clipping' (the default; both with sigma_low, sigma_high: the "
            "median and standard deviation of the stack), 'averaged_sigma_clipping' (sigma_low, "
            "sigma_high; "
            "the spread of a sensor that counts photons, a factor times the square root of the "
            "median, the factor measured on each image row of all frames; for few frames), "
            "'sensor_noise_clipping' "
            "(the noise model of the sensor: sensor_gain in e-/DN, or with "
            "sensor_gain_from_header EGAIN of the frames, which also limits the read noise to what "
            "the noise measured on them allows (the report's 'sensor_gain' and 'sensor_read_noise' "
            "are those used, and 'sensor_gain_from_header' says whether EGAIN gave the gain); "
            "sensor_read_noise in e-, "
            "sensor_scale_noise, sensor_full_scale the data numbers of a sample of 1; in each "
            "frame's own units, scaled to the noise measured on each frame (the frames' "
            "'sensor_excess') and at least the spread of the stack; it assumes the normalisation "
            "brings the frames' signal to one level), "
            "'robust_sigma_clipping' or 'robust_winsorised_sigma_clipping' (those of "
            "combine_frames: the median absolute deviation as the spread), "
            "'linear_fit_clipping' (linear_fit_low, linear_fit_high: limits in spreads below and "
            "above a straight line fitted to the sorted samples, the spread twice their mean "
            "absolute deviation from it; from 5 frames) or 'generalised_esd' (the generalised "
            "extreme Studentised deviate test: up to esd_outliers of the samples at significance "
            "esd_significance, deviations below the mean divided by esd_low_relaxation). "
            "large_scale ('none', 'low', 'high' or 'both') rejects, after the pixel rejection, the "
            "samples around large areas a frame lost on that side (a trail, a cloud): each frame's "
            "map of rejected samples is smoothed by the first large_scale_layers (low, high; 2, 2) "
            "starlet layers, where it reaches 1/2 the area is large and grows by "
            "large_scale_growth (low, high; 2, 2) times 2^(layers - 1) pixels; an isolated "
            "rejected "
            "pixel is not grown; the frames are then read twice. "
            "winsorised_sigma_clipping first leaves out samples more than "
            "winsorisation_cutoff deviations from the median (0 for none). clip_low and clip_high "
            "allow rejection below and above the centre. range_low and range_high (None for off) "
            "leave out samples at or below, at or above them before anything else. region "
            "(x, y, width, height) integrates only a rectangle, with the frames' statistics of the "
            "whole frames. The area all frames cover, the largest upright rectangle where at least "
            "common_area_share of the frames combined (rounded to whole frames) have data at every "
            "pixel, is found from the first and last sample with data in every row of every frame "
            "and recorded in the image's header (CAREAX, CAREAY, CAREAW, CAREAH, CAREANX, CAREANY, "
            "CAREAFRM, CAREAREQ, CAREASHR) for crop_area; crop_to_common_area crops the image and "
            "the maps to it. local_normalisation (True for the files beside the frames, or a "
            "folder) "
            "takes the frames' local normalisation data (normalise_frames_locally): each frame is "
            "brought to their reference pixel by pixel for the rejection (local_rejection) and the "
            "result (local_output); a frame without data is an error unless local_fallback, which "
            "normalises every frame globally then, and frames whose data are marked invalid are "
            "left out. memory_budget, temporary_directory and threads work as for "
            "combine_frames; the result does not depend on them.\n\n"
            "device (a GpuDevice, or None for the CPU) rejects and combines the samples there, "
            "while the CPU's threads take a share of the rows; the result, the maps and the report "
            "are the same, bit for bit, as on the CPU. A device that cannot compute them exactly "
            "(without 64-bit floating point, with too little memory) leaves the work to the CPU, "
            "and one that fails during the run leaves it the rest; the report's 'device_note' says "
            "so. Reading, the statistics, the noise and the weights run on the CPU.\n\n"
            "The image is 32-bit floating point with the reference frame's keywords, NCOMBINE, "
            "NOISE00.. (the noise propagated from the frames' noise, weights, normalisation and "
            "kept samples; for the median times sqrt(pi / 2); for the minimum and the maximum the "
            "measured one), MNOISE00.. (measured on the result, which reads low after resampling) "
            "and HISTORY entries. The rejection maps count the samples the range rejection left "
            "out "
            "unless map_range_rejection is False. The report is a dict: the methods "
            "('combination', "
            "'normalisation', 'rejection_normalisation', 'scale_estimator', 'weights', "
            "'weight_overshoot', 'rejection'), 'reference', 'local_rejection', 'local_output', "
            "'local_reference', 'included', 'region', 'frames' (per frame a dict of 'path', "
            "'included', 'invalid_local_normalisation', 'weight_overshoot', per-channel lists "
            "'location', 'scale', 'noise', "
            "'weight', "
            "'rejection_offset', 'rejection_scale', 'rejection_reference', 'output_offset', "
            "'output_scale', 'output_reference' (a sample v becomes (v - offset) x scale + "
            "reference), 'rejected_low', 'rejected_high', 'range_low', 'range_high', and "
            "'noise_source' ('keyword', 'measured' or 'none'), 'psf_signal_source' (the same for "
            "the PSF signal) and per-channel lists 'psf_signal_weight' and 'psf_snr' (empty "
            "without the PSF signal)), per-channel lists 'rejected_low', "
            "'rejected_high', 'range_low', 'range_high', 'all_rejected_pixels', 'location', "
            "'scale', 'noise', 'measured_noise' and 'noise_reduction' of the result, "
            "'non_finite_samples', "
            "'rows_per_strip', 'strip_count', 'strip_bytes', 'decoded_frames', 'device' (the "
            "name of the GPU device that combined rows, empty if none did), 'device_rows' (the "
            "rows it combined), 'device_cpu_pixels' (pixels of those rows computed on the CPU, "
            "where the device's arithmetic would not give the CPU's bits), 'device_note' (why the "
            "CPU combined all rows or the rest of them, or empty), 'common_area' (a dict of "
            "'found', "
            "'rectangle' (x, y, width, height), 'frames', 'required', 'share', 'kept_share' (of "
            "the "
            "stack's pixels), 'cropped' and 'limiting': the frames that limit it most, each a dict "
            "of 'frame' (its index), 'pixels' (of the border it lacks) and 'sides'), 'warnings', "
            "and "
            "'low_rejection_map' and 'high_rejection_map' (Images of the fraction of the frames "
            "rejected at each pixel, or None without rejection_maps).\n\n"
            "Raises ImageIoError for a file that cannot be read, ProcessError for frames of "
            "different sizes or that cannot be normalised or weighted, ParameterError for invalid "
            "options. Releases the GIL; progress and Ctrl-C work as for processes.",
            common_area_credits()));
    const DrizzleOptions drizzle_defaults;
    m.def(
        "drizzle_frames", &drizzle, py::arg("record"), py::kw_only(),
        py::arg("scale") = drizzle_defaults.scale,
        py::arg("drop_shrink") = drizzle_defaults.drop_shrink, py::arg("kernel") = "square",
        py::arg("normalisation") = "additive_with_scaling",
        py::arg("rejection_normalisation") = "additive_with_scaling",
        py::arg("scale_estimator") = "mad", py::arg("reference") = "record",
        py::arg("weights") = "noise", py::arg("weight_keyword") = "",
        py::arg("weight_formula") = IntegrationOptions{}.weight_formula,
        py::arg("minimum_weight") = defaults.minimum_weight, py::arg("weight_overshoot") = "none",
        py::arg("weight_overshoot_limit") = defaults.weight_overshoot_limit,
        py::arg("rejection") = "winsorised_sigma_clipping",
        py::arg("sigma_low") = defaults.sigma_low, py::arg("sigma_high") = defaults.sigma_high,
        py::arg("winsorisation_cutoff") = defaults.winsorisation_cutoff,
        py::arg("linear_fit_low") = defaults.linear_fit_low,
        py::arg("linear_fit_high") = defaults.linear_fit_high,
        py::arg("esd_outliers") = defaults.esd_outliers,
        py::arg("esd_significance") = defaults.esd_significance,
        py::arg("esd_low_relaxation") = defaults.esd_low_relaxation, py::arg("min_max_low") = 1,
        py::arg("min_max_high") = 1, py::arg("percentile_low") = defaults.percentile_low,
        py::arg("percentile_high") = defaults.percentile_high, py::arg("clip_low") = true,
        py::arg("clip_high") = true, py::arg("sensor_gain") = defaults.sensor_gain,
        py::arg("sensor_gain_from_header") = defaults.sensor_gain_from_header,
        py::arg("sensor_read_noise") = defaults.sensor_read_noise,
        py::arg("sensor_scale_noise") = defaults.sensor_scale_noise,
        py::arg("sensor_full_scale") = defaults.sensor_full_scale,
        py::arg("range_low") = defaults.range_low_limit, py::arg("range_high") = py::none(),
        py::arg("rejection_tolerance") = drizzle_defaults.rejection_tolerance,
        py::arg("grow_rejection") = true, py::arg("weight_map") = true,
        py::arg("common_area_share") = defaults.common_area_share,
        py::arg("crop_to_common_area") = false,
        py::arg("memory_budget") = static_cast<long long>(default_frame_memory_budget()),
        py::arg("temporary_directory") = py::none(), py::arg("device") = py::none(),
        py::arg("threads") = 0, py::arg("progress") = py::none(),
        with_credits(
            "Drizzles the frames of a registration record (the JSON file register_frames writes "
            "with record=...) onto a grid finer than the reference's, without interpolation: every "
            "pixel of a frame is shrunk about its centre to a drop, mapped through the frame's "
            "transformation and added to the output pixels it covers by the area they share, times "
            "the frame's weight; the result is the sum divided by the sum of the weights. Returns "
            "(image, weight_map, report); weight_map is None without weight_map=True.\n\n"
            "scale is the output pixels per reference pixel (1 to 4), drop_shrink the side of a "
            "drop in frame pixels (above 0 to 1), kernel 'square' (the exact overlap), 'point', "
            "'gaussian' or 'circular' (a disc of the square drop's area, its exact overlap). Raw "
            "frames of a colour sensor (BAYERPAT) are drizzled colour by colour "
            "from their mosaic into three channels. The normalisation, weights and rejection "
            "options are those of integrate_frames (weight_overshoot and weight_overshoot_limit "
            "included); reference is the frame the others are normalised to and weighed against, "
            "'record' (the record's reference frame) or 'best' (the frame of the highest weight). "
            "The rejection compares every sample with the integration of the frames "
            "registered by interpolation, mapped back into the frame, allowing rejection_tolerance "
            "times what the shape of that integration allows there: its change across the "
            "sample's pixel plus its curvature times the larger of a pixel's area and the stars' "
            "variance (from the median FWHM the record gives), so that the cores of undersampled "
            "stars and of stars whose FWHM varies by 30 % from frame to frame stay; the limits are "
            "at least those of the spread of the samples that integration kept, so that groups of "
            "frames it keeps (the two sides of a meridian flip) stay too; with "
            "grow_rejection the neighbours of a rejected sample beyond half their limits go too. "
            "It needs 3 frames. sigma_low and sigma_high limit that comparison, whatever the "
            "method; winsorisation_cutoff, linear_fit_low, linear_fit_high, esd_outliers, "
            "esd_significance and esd_low_relaxation, like the limits of the other methods, act "
            "when that integration is made. device (a GpuDevice, or None for the CPU) combines "
            "that integration there; the drops run on the CPU, and the result is the same, bit "
            "for bit. memory_budget, temporary_directory and threads work as for "
            "integrate_frames; the result does not depend on them. The area all frames cover is "
            "found from the frames' transformations (an output pixel counts for a frame where its "
            "centre lies within the frame's drops) and recorded as by integrate_frames; "
            "common_area_share and crop_to_common_area work as there, the weight map cropped "
            "alike.\n\n"
            "The image is 32-bit floating point with the reference frame's keywords, its "
            "astrometric solution and pixel size scaled to the grid, NCOMBINE and HISTORY entries; "
            "pixels no drop reached are NaN. The report is a dict: 'scale', 'drop_shrink', "
            "'kernel', 'normalisation', 'weights', 'weight_overshoot', 'rejection', "
            "'sensor_gain', 'sensor_gain_from_header' and 'sensor_read_noise' (as in the report of "
            "integrate_frames), 'reference_path', "
            "'reference_image' (the open image of a program that was the reference, else empty), "
            "'reference_width', 'reference_height', 'reference' (the index of the frame the others "
            "are normalised to), 'included', 'colour_mosaic', 'width', 'height', 'channels', "
            "'frames' (per frame of the record a dict of 'recorded', 'path', 'is_reference', "
            "'included', 'reason' (why it was left out), 'mosaic', 'pattern', per-channel lists "
            "'location', 'scale', 'noise', 'weight', 'output_offset', 'output_scale', "
            "'output_reference', 'rejected_low', 'rejected_high', and 'noise_source', "
            "'unusable_samples', 'dropped_samples'), per-channel lists 'empty_pixels', "
            "'empty_share', 'median_weight', 'rejected_low' and 'rejected_high', 'first_pass', "
            "'rejection_fwhm' (the median FWHM of the frames' stars in pixels that scales the "
            "rejection's curvature term; None without rejection or where the record has none), "
            "'temporary_bytes', 'device', 'device_rows', 'device_cpu_pixels' and 'device_note' (of "
            "the integration for the rejection, as integrate_frames gives them), 'common_area' (as "
            "integrate_frames gives it, the frames by their "
            "index in 'frames') and 'warnings'.\n\n"
            "Raises ImageIoError for a record that cannot be read, ProcessError when no frame can "
            "be drizzled, ParameterError for invalid options. Releases the GIL; progress and "
            "Ctrl-C work as for processes.",
            drizzle_credits()));
    m.def("crop_area", &crop_area_of, py::arg("image"),
          "The rectangle to crop a stack to the area all its frames cover, as a dict: "
          "'rectangle' (x, y, width, height), 'source' ('record' where the header records the "
          "area, as integrate_frames and drizzle_frames write it for the image's size, else "
          "'samples'), 'usable', 'refusal' (why no rectangle can be given, else empty), "
          "'frames', 'required' and 'share' of the record (None without one), 'border' (for "
          "the samples: 'not_a_number' for NaN or infinite samples at the edge, as a mosaic of "
          "join_fields leaves them, 'zero' for a border of exact zeros, 'none' where every "
          "pixel at the edge holds a value; None with a record) and 'parameters', crop's "
          "parameters for that rectangle (empty unless usable):\n\n"
          "    area = starbench.crop_area(stack)\n"
          "    if area['usable']:\n"
          "        starbench.apply(stack, 'crop', **area['parameters'])\n\n"
          "For the samples it is the largest rectangle whose pixels all hold values, holes of "
          "up to 64 pixels inside kept. A border of zeros is taken only where the picture holds "
          "almost no zero of its own; otherwise 'refusal' says so.");
}

} // namespace starbench::python
