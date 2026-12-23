// SPDX-License-Identifier: GPL-3.0-or-later

// Channels from Python: colour images from one-channel images (with presets, a mix or colours,
// or as the components of a colour space), the replacement of the lightness, LRGB Combination
// with its images (starbench/lrgb_combine.h), taking colour images apart (starbench/channels.h),
// and the two lines of a dual-band image (starbench/dual_band.h), Pixel Math with other images
// (starbench/pixel_math_images.h), Continuum Subtraction with the continuum images given as
// images (starbench/continuum.h), and Add Narrowband with its source
// (starbench/narrowband_colour.h). The images given are copied before the GIL is released, so no
// image lock is held while the engine works; every function returns new images. See module.cpp for
// the rules on engine calls, progress and cancellation.

#include "binding.h"

#include <starbench/channels.h>
#include <starbench/continuum.h>
#include <starbench/dual_band.h>
#include <starbench/lrgb_combine.h>
#include <starbench/narrowband_colour.h>
#include <starbench/pixel_math_images.h>
#include <starbench/process.h>

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <any>
#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace starbench::python {

namespace {

/// Runs an engine call with the GIL released, with progress 0 before.
template <typename Work> void run_channel_call(ProgressBridge& bridge, const Work& work) {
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

py::object image_object(Image image) {
    return py::cast(std::make_unique<PyImage>(std::move(image)));
}

ChannelFilter filter_argument(const std::string& text) {
    if (const auto filter = channel_filter_from_identifier(text)) {
        return *filter;
    }
    if (const auto filter = recognise_channel_filter(text)) {
        return *filter;
    }
    std::string allowed;
    for (const ChannelFilterInfo& info : channel_filters()) {
        allowed += (allowed.empty() ? "'" : ", '") + std::string(info.identifier) + "'";
    }
    throw ParameterError("filters", "unknown filter '" + text + "'; use " + allowed);
}

ColourSpace space_argument(const std::string& text) {
    if (const auto space = colour_space_from_identifier(text)) {
        return *space;
    }
    std::string allowed;
    for (const ColourSpaceInfo& info : colour_spaces()) {
        allowed += (allowed.empty() ? "'" : ", '") + std::string(info.identifier) + "'";
    }
    throw ParameterError("space", "unknown colour space '" + text + "'; use " + allowed);
}

// The parts of a colour go by position (ChannelColour: hue, strength, then the third part): one
// of them is called as the process Saturation is, which the package's own code never names (a new
// process needs no Python code, test_processes.py).

/// A colour given to Python: a hue (a number), or a tuple (hue, strength[, saturation]).
ChannelColour colour_argument(const py::handle& object) {
    if (py::isinstance<py::float_>(object) || py::isinstance<py::int_>(object)) {
        return ChannelColour{.hue = object.cast<double>()};
    }
    const auto values = object.cast<std::vector<double>>();
    if (values.empty() || values.size() > 3) {
        throw ParameterError("colours", "give each colour as a hue or as (hue, strength) or "
                                        "(hue, strength, saturation)");
    }
    const ChannelColour defaults;
    [[maybe_unused]] const auto& [default_hue, default_strength, default_purity] = defaults;
    return ChannelColour{values[0], values.size() > 1 ? values[1] : default_strength,
                         values.size() > 2 ? values[2] : default_purity};
}

/// A colour as Python gets it: the tuple (hue, strength, saturation).
py::tuple colour_tuple(const ChannelColour& colour) {
    const auto& [hue, strength, purity] = colour;
    return py::make_tuple(hue, strength, purity);
}

py::object combine(const py::sequence& source_objects, const py::object& weights_object,
                   const py::object& colours_object,
                   const std::optional<std::string>& preset_identifier,
                   const std::optional<std::vector<std::optional<std::string>>>& filter_texts,
                   const std::optional<std::vector<std::string>>& names,
                   const std::string& space_text, long long threads,
                   const ProgressObject& progress) {
    const ColourSpace space = space_argument(space_text);
    const std::size_t count = py::len(source_objects);
    if (filter_texts && filter_texts->size() != count) {
        throw ParameterError("filters", "give one filter (or None) per source");
    }
    if (names && names->size() != count) {
        throw ParameterError("names", "give one name per source");
    }
    std::vector<Image> images;
    images.reserve(count);
    for (const py::handle& object : source_objects) {
        images.push_back(image_value(object));
    }
    std::vector<ChannelSource> sources;
    std::vector<ChannelFilter> filters;
    for (std::size_t i = 0; i < count; ++i) {
        std::optional<ChannelFilter> filter;
        if (filter_texts && (*filter_texts)[i]) {
            filter = filter_argument(*(*filter_texts)[i]);
        } else {
            filter = header_channel_filter(images[i].metadata());
        }
        sources.push_back({&images[i], names ? (*names)[i] : "image " + std::to_string(i + 1),
                           filter.value_or(ChannelFilter::other)});
        filters.push_back(sources.back().filter);
    }
    ChannelMix mix;
    const int ways = static_cast<int>(preset_identifier.has_value()) +
                     static_cast<int>(!weights_object.is_none()) +
                     static_cast<int>(!colours_object.is_none());
    if (ways > 1) {
        throw ParameterError("give one of preset, weights and colours, not several");
    }
    if (!colours_object.is_none() && space != ColourSpace::rgb) {
        throw ParameterError("colours", "colours mix in the space 'rgb' only; in '" + space_text +
                                            "' give one source per component");
    }
    if (preset_identifier && space != ColourSpace::rgb) {
        throw ParameterError("preset", "presets map filters to red, green and blue and apply to "
                                       "the space 'rgb' only; in '" +
                                           space_text + "' give one source per component");
    }
    if (preset_identifier) {
        const ChannelPreset* preset = find_channel_preset(*preset_identifier);
        if (preset == nullptr) {
            throw ParameterError("preset", "unknown preset '" + *preset_identifier + "'");
        }
        mix = preset_channel_mix(*preset, filters);
    } else if (!colours_object.is_none()) {
        const auto list = colours_object.cast<py::sequence>();
        if (py::len(list) != count) {
            throw ParameterError("colours", "give one colour per source");
        }
        std::vector<ChannelColour> colours;
        for (std::size_t i = 0; i < count; ++i) {
            colours.push_back(colour_argument(list[i]));
            if (std::string problem = channel_colour_problem(colours.back(), sources[i].name);
                !problem.empty()) {
                throw ParameterError("colours", problem);
            }
        }
        mix = colour_channel_mix(colours);
    } else if (!weights_object.is_none()) {
        const auto rows = weights_object.cast<std::vector<std::vector<double>>>();
        if (rows.size() != colour_channel_count) {
            throw ParameterError("weights", "give three rows of weights, one per channel or "
                                            "component");
        }
        for (std::size_t c = 0; c < colour_channel_count; ++c) {
            mix.weights[c] = rows[c];
        }
    } else {
        if (count != colour_channel_count) {
            throw ParameterError("weights", "without weights or a preset, give three sources, "
                                            "one per channel or component");
        }
        mix = plain_channel_mix();
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    run_channel_call(bridge, [&] { result = combine_channels(sources, mix, space, context); });
    py::object image = image_object(std::move(result));
    bridge.report(1.0);
    return image;
}

py::object replace(const SamplesObject& colour_object, const SamplesObject& luminance_object,
                   double strength, const std::string& colour_name,
                   const std::string& luminance_name, long long threads,
                   const ProgressObject& progress) {
    const Image colour = image_value(colour_object);
    const Image luminance = image_value(luminance_object);
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    run_channel_call(bridge, [&] {
        result =
            replace_lightness(colour, colour_name, luminance, luminance_name, strength, context);
    });
    py::object image = image_object(std::move(result));
    bridge.report(1.0);
    return image;
}

py::object lrgb(const py::object& red, const py::object& green, const py::object& blue,
                const py::object& luminance, const py::object& colour, const py::dict& parameters,
                const py::dict& names, long long threads, const ProgressObject& progress) {
    const Process& process = *find_process(lrgb_process_identifier);
    // The parameters that name the images, with the images and the names they get by default.
    struct Given {
        std::string_view parameter;
        const py::object* image;
        const char* name;
    };
    const std::array<Given, 4> given{{{lrgb_luminance_parameter, &luminance, "L"},
                                      {lrgb_red_parameter, &red, "R"},
                                      {lrgb_green_parameter, &green, "G"},
                                      {lrgb_blue_parameter, &blue, "B"}}};
    for (const Given& entry : given) {
        const std::string identifier(entry.parameter);
        if (parameters.contains(py::str(identifier))) {
            throw ParameterError(identifier, "give the image as " + identifier +
                                                 "=..., not among the parameters");
        }
    }
    for (const auto& [key, value] : names) {
        const auto role = key.cast<std::string>();
        if (std::none_of(given.begin(), given.end(),
                         [&](const Given& entry) { return entry.parameter == role; })) {
            throw ParameterError("names", "unknown role '" + role +
                                              "' in names; use 'luminance', 'red', 'green' or "
                                              "'blue'");
        }
    }
    // The images are copied before the GIL is released; the parameters name them.
    // A copy: the caller's dictionary (or the shared default) stays as it is.
    py::dict values;
    for (const auto& [key, value] : parameters) {
        values[key] = value;
    }
    auto images = std::make_shared<std::map<std::string, std::shared_ptr<const Image>>>();
    std::vector<NamedImageSize> sizes;
    for (const Given& entry : given) {
        if (entry.image->is_none()) {
            continue;
        }
        const std::string identifier(entry.parameter);
        const py::str key(identifier);
        const std::string name = names.contains(key) ? names[key].cast<std::string>() : entry.name;
        if (name.empty() || images->contains(name)) {
            throw ParameterError("names", "give each image a name of its own");
        }
        auto image = std::make_shared<const Image>(image_value(*entry.image));
        sizes.push_back(NamedImageSize{
            .name = name, .size = {image->width(), image->height(), image->channels()}});
        images->emplace(name, std::move(image));
        values[key] = name;
    }
    const ParameterSet set = parameter_set(process, values);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    std::optional<Image> target;
    if (!colour.is_none()) {
        target = image_value(colour);
    } else if (const std::string problem = lrgb_new_image_problem(set, sizes); !problem.empty()) {
        throw ParameterError("images", problem);
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.images = [images](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = images->find(std::string(name));
        return found == images->end() ? nullptr : found->second;
    };
    Image result;
    run_channel_call(bridge, [&] {
        if (target) {
            process.apply(*target, set, context);
            result = std::move(*target);
        } else {
            result = lrgb_combine(set, context);
        }
    });
    py::object image = image_object(std::move(result));
    bridge.report(1.0);
    return image;
}

/// Pixel Math with the images an expression names, given by name; see the docstring.
py::object pixel_math_images(const SamplesObject& image_object_in, const std::string& expression,
                             const py::dict& images, bool new_image, long long threads,
                             const ProgressObject& progress) {
    const Process& process = *find_process(pixel_math_identifier);
    py::dict values;
    values["expression"] = expression;
    const ParameterSet set = parameter_set(process, values);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    // The images are copied before the GIL is released.
    Image target = image_value(image_object_in);
    auto read =
        std::make_shared<std::map<std::string, std::shared_ptr<const Image>, std::less<>>>();
    for (const auto& [key, value] : images) {
        if (!py::isinstance<py::str>(key)) {
            throw ParameterError("images", "the keys of images are the names the expression "
                                           "writes in image(\"...\")");
        }
        read->emplace(key.cast<std::string>(), std::make_shared<const Image>(image_value(value)));
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.images = [read](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = read->find(name);
        return found == read->end() ? nullptr : found->second;
    };
    // What the result holds outside 0 to 1, as a UserWarning once the result is made.
    std::vector<std::string> warnings;
    collect_warnings(context, warnings);
    Image result;
    run_channel_call(bridge, [&] {
        if (new_image) {
            result = pixel_math_new_image(target, set, context);
        } else {
            process.apply(target, set, context);
            result = std::move(target);
        }
    });
    py::object made = image_object(std::move(result));
    bridge.report(1.0);
    raise_warnings(warnings);
    return made;
}

/// The process continuum_subtraction with the continuum images given by name in a dict; see the
/// docstring of subtract_continuum.
py::dict subtract_continuum(const SamplesObject& image_object_in, const py::dict& images,
                            long long threads, const ProgressObject& progress,
                            const py::kwargs& parameters) {
    const Process& process = *find_process(continuum_subtraction_identifier);
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    // The images are copied before the GIL is released.
    Image target = image_value(image_object_in);
    auto read =
        std::make_shared<std::map<std::string, std::shared_ptr<const Image>, std::less<>>>();
    for (const auto& [key, value] : images) {
        if (!py::isinstance<py::str>(key)) {
            throw ParameterError("images", "the keys of images are the names that continuum, "
                                           "starless_narrowband and the like give");
        }
        read->emplace(key.cast<std::string>(), std::make_shared<const Image>(image_value(value)));
    }
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.images = [read](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = read->find(name);
        return found == read->end() ? nullptr : found->second;
    };
    std::vector<std::string> messages;
    std::vector<std::string> cautions;
    context.messages = [&messages](std::string_view text) { messages.emplace_back(text); };
    context.cautions = [&cautions](std::string_view text) { cautions.emplace_back(text); };
    std::shared_ptr<const ContinuumSubtraction> found;
    context.findings = [&found](const std::any& findings) {
        if (const auto* result =
                std::any_cast<std::shared_ptr<const ContinuumSubtraction>>(&findings)) {
            found = *result;
        }
    };
    ParameterSet settled = set;
    run_channel_call(bridge, [&] {
        // As a document does: the weights measured and settled, then applied as given.
        if (process.needs_images(set)) {
            settled = process.settle(target, set, context.part(0.0, 0.5)).parameters;
        }
        process.apply(target, settled, context.part(0.5, 1.0));
    });
    py::dict result;
    result["image"] = image_object(std::move(target));
    py::dict values;
    for (const ParameterDeclaration& parameter : process.declaration().parameters) {
        values[py::str(parameter.identifier)] =
            parameter_value_object(settled.value(parameter.identifier));
    }
    result["parameters"] = values;
    if (found) {
        const ContinuumReport& report = found->report;
        constexpr std::array<const char*, 3> colours{"red", "green", "blue"};
        py::list candidates;
        for (const ContinuumCandidate& candidate : report.candidates) {
            py::dict entry;
            entry["image"] = candidate.image;
            entry["channel"] = candidate.channels == 1 ? "grey" : colours.at(candidate.channel);
            entry["label"] = continuum_candidate_label(candidate);
            entry["weight"] = candidate.weight;
            entry["weight_error"] = candidate.weight_error;
            entry["share"] = candidate.share;
            candidates.append(entry);
        }
        result["candidates"] = candidates;
        py::dict stars;
        stars["measured"] = report.stars.size();
        stars["used"] = report.used;
        stars["rejected"] = report.rejected;
        stars["faint"] = report.faint;
        stars["saturated"] = report.saturated;
        stars["blended"] = report.blended;
        stars["edge"] = report.edge;
        stars["not_found"] = report.not_found;
        stars["not_positive"] = report.not_positive;
        result["stars"] = stars;
        result["scatter"] = report.scatter;
        result["intrinsic_scatter"] = report.intrinsic_scatter;
        result["narrowband_fwhm"] = report.narrowband_fwhm;
        py::list alignment;
        for (const ContinuumAlignment& entry : report.alignment) {
            py::dict item;
            item["image"] = entry.image;
            item["matched"] = entry.matched;
            item["shift_x"] = entry.shift_x;
            item["shift_y"] = entry.shift_y;
            item["spread"] = entry.spread;
            item["fwhm"] = entry.fwhm;
            alignment.append(item);
        }
        result["alignment"] = alignment;
        result["narrowband_blur"] = found->narrowband_blur;
        result["blur"] = found->blur;
        result["line_share"] = found->line_share;
    } else {
        result["candidates"] = py::none();
    }
    result["messages"] = messages;
    result["cautions"] = cautions;
    bridge.report(1.0);
    return result;
}

py::tuple split(const SamplesObject& colour_object, const std::string& name,
                const std::string& space_text, long long threads, const ProgressObject& progress) {
    const ColourSpace space = space_argument(space_text);
    const Image colour = image_value(colour_object);
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    std::vector<Image> channels;
    run_channel_call(bridge, [&] { channels = split_channels(colour, name, space, context); });
    py::list images;
    for (Image& channel : channels) {
        images.append(image_object(std::move(channel)));
    }
    bridge.report(1.0);
    return py::tuple(images);
}

py::object extract(const SamplesObject& colour_object, const std::string& kind_text,
                   const std::string& name, long long threads, const ProgressObject& progress) {
    const auto kind = luminance_kind_from_identifier(kind_text);
    if (!kind) {
        throw ParameterError("kind",
                             "unknown kind '" + kind_text + "'; use 'lightness' or 'luminance'");
    }
    const Image colour = image_value(colour_object);
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    Image result;
    run_channel_call(bridge, [&] { result = extract_luminance(colour, name, *kind, context); });
    py::object image = image_object(std::move(result));
    bridge.report(1.0);
    return image;
}

/// Three values as a Python list.
py::list three(const std::array<double, 3>& values) {
    py::list list;
    for (const double value : values) {
        list.append(value);
    }
    return list;
}

py::dict separate(const SamplesObject& colour_object, const std::string& name, long long threads,
                  const ProgressObject& progress, const py::kwargs& parameters) {
    const Process& process = *find_process(dual_band_identifier);
    const ParameterSet set = parameter_set(process, parameters);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    const Image colour = image_value(colour_object);
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    const ExecutionContext context = execution_context(call_settings, call, bridge);
    std::optional<DualBandSeparation> separated;
    run_channel_call(bridge, [&] { separated = separate_dual_band(colour, name, set, context); });
    const DualBandSolution& solution = separated->solution;
    py::dict result;
    result["h_alpha"] = image_object(std::move(separated->h_alpha));
    result["oiii"] = image_object(std::move(separated->oiii));
    py::list matrix;
    for (const auto& row : solution.matrix.response) {
        matrix.append(py::make_tuple(row[0], row[1]));
    }
    result["matrix"] = matrix;
    result["background"] = three(solution.background);
    result["pixel_noise"] = three(solution.pixel_noise);
    result["noise"] = three(solution.noise);
    result["noise_scale"] = solution.noise_scale;
    result["correlation"] = three(solution.correlation);
    result["weights"] = three(solution.weights);
    result["solve"] = py::make_tuple(three(solution.solve[0]), three(solution.solve[1]));
    result["result_noise"] = py::make_tuple(solution.result_noise[0], solution.result_noise[1]);
    result["amplification"] = py::make_tuple(solution.amplification[0], solution.amplification[1]);
    result["continuum_amplification"] =
        solution.continuum_amplification ? py::object(py::float_(*solution.continuum_amplification))
                                         : py::object(py::none());
    result["pedestal"] = solution.pedestal;
    result["warnings"] = solution.warnings;
    result["messages"] = dual_band_report(solution);
    bridge.report(1.0);
    return result;
}

/// Add Narrowband with its source; see the docstring.
py::object add_narrowband_image(const SamplesObject& image_object_in,
                                const SamplesObject& source_object, double hue, double strength,
                                const std::string& blend, const std::string& background,
                                double purity, const std::string& name, long long threads,
                                const ProgressObject& progress) {
    const Process& process = *find_process(add_narrowband_identifier);
    if (name.empty()) {
        throw ParameterError("name", "give the source a name");
    }
    py::dict values;
    values[py::str(std::string(add_narrowband_source_parameter))] = name;
    values["hue"] = hue;
    values["strength"] = strength;
    values["blend"] = blend;
    values["background"] = background;
    values[py::str(std::string(add_narrowband_saturation_parameter))] = purity;
    const ParameterSet set = parameter_set(process, values);
    if (const auto problem = process.check(set)) {
        throw ParameterError(*problem);
    }
    // The images are copied before the GIL is released.
    Image target = image_value(image_object_in);
    auto source = std::make_shared<const Image>(image_value(source_object));
    const CallOptions call_settings = call_options(threads, progress);
    EngineCall call;
    ProgressBridge bridge(call_settings.progress, call);
    ExecutionContext context = execution_context(call_settings, call, bridge);
    context.images = [source, name](std::string_view wanted) -> std::shared_ptr<const Image> {
        return wanted == name ? source : nullptr;
    };
    run_channel_call(bridge, [&] { process.apply(target, set, context); });
    py::object made = image_object(std::move(target));
    bridge.report(1.0);
    return made;
}

py::tuple colour_weights(double hue, double strength, double purity) {
    const ChannelColour colour{hue, strength, purity};
    if (std::string problem = channel_colour_problem(colour, "the colour"); !problem.empty()) {
        throw ParameterError("colour", problem);
    }
    const auto weights = channel_colour_weights(colour);
    return py::make_tuple(weights[0], weights[1], weights[2]);
}

py::object colour_of_weights(double red, double green, double blue) {
    const auto colour = channel_colour_of_weights({red, green, blue});
    if (!colour) {
        return py::none();
    }
    return colour_tuple(*colour);
}

py::list presets() {
    py::list list;
    for (const ChannelPreset& preset : channel_presets()) {
        py::dict entry;
        entry["identifier"] = std::string(preset.identifier);
        entry["label"] = std::string(preset.label);
        py::list channels;
        for (const auto& terms : preset.channels) {
            py::list channel;
            for (const ChannelPresetTerm& term : terms) {
                channel.append(py::make_tuple(
                    std::string(channel_filter_info(term.filter).identifier), term.weight));
            }
            channels.append(channel);
        }
        entry["channels"] = channels;
        py::list filters;
        for (const ChannelFilter filter : preset.filters()) {
            filters.append(std::string(channel_filter_info(filter).identifier));
        }
        entry["filters"] = filters;
        // The colour of each filter, as (hue, strength, saturation): the preset as colours.
        py::dict colours;
        const std::vector<ChannelFilter> used = preset.filters();
        const std::vector<ChannelColour> found = preset_channel_colours(preset, used);
        for (std::size_t i = 0; i < used.size(); ++i) {
            colours[py::str(std::string(channel_filter_info(used[i]).identifier))] =
                colour_tuple(found[i]);
        }
        entry["colours"] = colours;
        list.append(entry);
    }
    return list;
}

py::list spaces() {
    py::list list;
    for (const ColourSpaceInfo& info : colour_spaces()) {
        py::dict entry;
        entry["identifier"] = std::string(info.identifier);
        entry["label"] = std::string(info.label);
        py::list components;
        for (const ColourComponentInfo& component : info.components) {
            py::dict item;
            item["identifier"] = std::string(component.identifier);
            item["label"] = std::string(component.label);
            item["suffix"] = std::string(component.suffix);
            item["range"] = std::string(component.range);
            components.append(item);
        }
        entry["components"] = components;
        entry["lightness_component"] = info.lightness_component
                                           ? py::object(py::int_(*info.lightness_component))
                                           : py::object(py::none());
        list.append(entry);
    }
    return list;
}

py::object image_filter(const SamplesObject& image_object_or_array) {
    const Image image = image_value(image_object_or_array);
    const auto filter = header_channel_filter(image.metadata());
    return filter ? py::object(py::str(std::string(channel_filter_info(*filter).identifier)))
                  : py::object(py::none());
}

} // namespace

void register_channels(py::module_& m) {
    m.def("combine_channels", &combine, py::arg("sources"), py::kw_only(),
          py::arg("weights") = py::none(), py::arg("colours") = py::none(),
          py::arg("preset") = py::none(), py::arg("filters") = py::none(),
          py::arg("names") = py::none(), py::arg("space") = "rgb", py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Makes a colour image from one-channel images of the same size (starbench.Image or "
          "arrays of shape (height, width)), such as the registered stacks of a monochrome "
          "camera. Returns a new Image; the sources are copied and stay as they are.\n\n"
          "Without weights or preset, sources are red, green and blue, each channel a copy of "
          "its source, bit for bit. weights gives three rows (red, green, blue) of one weight per "
          "source: each channel is the weighted sum of the sources, in double precision, rounded "
          "once; the weights are used as they stand (not normalised), and 0 leaves a source out. "
          "colours gives each source a colour instead: a hue in degrees (0 red, 60 yellow, 120 "
          "green, 180 cyan, 240 blue, 300 magenta), or a tuple (hue, strength) or (hue, "
          "strength, saturation); its weights are strength (1) times the pure colour of the hue, "
          "mixed towards white by a saturation below 1 (colour_weights). "
          "preset names a common palette (channel_presets(): 'rgb', 'sho', 'hso', 'hoo', "
          "'h_ho_o', 'hs_o_o'); each source's filter is the one given in filters (identifiers "
          "such as 'h_alpha', 'o_iii', 's_ii', 'red', or names such as 'Ha'; None to take the "
          "header's), or else the FILTER keyword of its header. names name the sources in "
          "messages and in the HISTORY entries of the result ('image 1', ... by default).\n\n"
          "space names the colour space whose components the sources are (colour_spaces()): "
          "'rgb' (the default), 'hsv', 'hsi', 'xyz', 'lab' or 'lch'. In a space other than "
          "'rgb' the three sources are its components in order, each a sample from 0 to 1: a hue "
          "as a fraction of the full turn (taken modulo 1); HSV and HSI saturation, value and "
          "intensity as they are; X/Xn, Y/Yn, Z/Zn relative to the white; L*/100, "
          "0.5 + a*/256, 0.5 + b*/256, C*/200. The result is the sRGB-encoded colour image "
          "they describe (sRGB primaries, D65 white); colours outside 0 to 1 move towards the "
          "grey of their luminance, losing saturation, never luminance; a component that is "
          "not finite makes the pixel NaN. There a preset is refused, and weights must give "
          "each component one source with the weight 1.\n\n"
          "The result's header: the astrometric solution when the solutions of the sources "
          "that have one agree within half a pixel (or only some sources have one, all of the "
          "same size), the keywords on which the sources that contribute agree, without FILTER "
          "and NCOMBINE, and HISTORY entries with every channel's sources and weights. Raises "
          "ProcessError for sources of different sizes (naming them: register them onto each "
          "other first) or with other than one channel, and ParameterError for weights that do "
          "not fit (a row of another length, a weight that is not finite, a channel without any "
          "weight other than 0) or a preset whose filters are missing or doubled. Releases the "
          "GIL; progress "
          "and Ctrl-C work as for processes.");
    m.def("replace_lightness", &replace, py::arg("colour"), py::arg("luminance"),
          py::arg("strength") = lightness_strength_default, py::kw_only(),
          py::arg("colour_name") = "the colour image",
          py::arg("luminance_name") = "the luminance image", py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Transfers lightness from a mono frame to a colour image of the same "
          "size, in CIE L*a*b*: each pixel's L* becomes (1 - strength) L* + strength L* of the "
          "luminance image, its a* and b* stay. The samples are taken as sRGB-encoded "
          "(stretched) values with the sRGB primaries and D65 white; meant for stretched images. "
          "Colours that would leave the range of the pixel lose saturation, never lightness. A "
          "pixel with a sample that is not finite becomes NaN. Returns a new Image with the "
          "keywords on which both images agree (the astrometric solution when theirs agree, or "
          "only one has one), the colour image's ICC profile and a HISTORY entry. Raises "
          "ProcessError for images that do not fit and ParameterError for a strength outside 0 "
          "to 1.");
    m.def("lrgb_combine", &lrgb, py::kw_only(), py::arg("red") = py::none(),
          py::arg("green") = py::none(), py::arg("blue") = py::none(),
          py::arg("luminance") = py::none(), py::arg("colour") = py::none(),
          py::arg("parameters") = py::dict(), py::arg("names") = py::dict(), py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "LRGB Combination with its images: gives a colour image the lightness of a "
          "one-channel luminance image and the colour of one-channel red, green and blue images, "
          "all of the same size. With colour, that colour image is changed (a copy is returned): "
          "a channel or the luminance not given is its own. Without colour a new image is made "
          "from red, green and blue (all three needed) and the luminance if given, with the "
          "keywords of the first image and a HISTORY entry. parameters holds the settings of "
          "the process 'lrgb_combination' by identifier (such as {'lightness': 0.4}) other "
          "than the images, which are given here; names the names of the images by role "
          "('luminance', 'red', 'green', 'blue'; by default L, R, G and B) for the messages and "
          "the HISTORY entry. Returns a new Image. Raises ProcessError for images "
          "that do not fit (another size, more than one channel) and ParameterError for "
          "settings that do not. Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def("pixel_math_images", &pixel_math_images, py::arg("image"), py::arg("expression"),
          py::arg("images") = py::dict(), py::kw_only(), py::arg("new_image") = false,
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Pixel Math with other images: computes the expression on image, where "
          "image(\"name\") reads the image that images (a dict) gives under that name, "
          "image(\"name\", r) one of its channels and median(image(\"name\")) its "
          "statistics; every image must have the width and height of image. A grey image gives "
          "its one channel to every channel. Without new_image the result has the channels of "
          "image; with new_image=True it has as many as by_channel gives values (one for a grey, "
          "three for a colour image), otherwise the most channels among image and the images "
          "read without naming a channel, so that three grey images make a colour image. image "
          "stays as it is: a new Image is returned. Raises ParameterError for a mistake in the "
          "expression and ProcessError for a name that images lacks, an image of another size "
          "and channels that do not fit, with the messages of the program. A result with "
          "samples outside 0 to 1, or with infinite samples or samples without a value that the "
          "expression made, is returned as it is, with a UserWarning that gives the counts. "
          "Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def("subtract_continuum", &subtract_continuum, py::arg("image"),
          py::arg("images") = py::dict(), py::kw_only(), py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "Takes the continuum out of a linear one-channel narrowband image with the process "
          "continuum_subtraction: images (a dict) gives the continuum images, and the starless "
          "images where star_removal='given', under the names that the keyword arguments "
          "continuum, second_continuum, third_continuum, starless_narrowband, "
          "starless_continuum and the like give; the other keyword arguments are the process's "
          "parameters as well (process('continuum_subtraction') describes them). As in a "
          "document, the weights are measured from the stars and settled into given ones first, "
          "then applied; star_removal='starnet' or 'starxterminator' runs that program on the "
          "narrowband image and on each continuum image with a weight above 0 in the same call. "
          "image stays as it is. Returns a dict: image (the result, a new Image), parameters "
          "(those of continuum_subtraction with the weights given: subtract_continuum(image, "
          "images, **parameters) repeats the result bit for bit without measuring), candidates "
          "(per candidate a dict with image, channel 'grey', 'red', 'green' or 'blue', label, "
          "weight, weight_error and share of the stars' continuum; None with given weights), "
          "stars (counts: measured, used, rejected, faint, saturated, blended, edge, not_found, "
          "not_positive), scatter, intrinsic_scatter, narrowband_fwhm, alignment (per continuum "
          "image: image, matched, shift_x, shift_y, spread, fwhm), narrowband_blur, blur, "
          "line_share, messages and cautions (what the process reports). Raises ProcessError "
          "where the process refuses (too few stars, images not registered, a star removal "
          "that is not set up) and ParameterError for unknown or wrong parameters. Releases the "
          "GIL; progress and Ctrl-C work as for processes.");
    m.def("split_channels", &split, py::arg("image"), py::kw_only(), py::arg("name") = "the image",
          py::arg("space") = "rgb", py::arg("threads") = 0, py::arg("progress") = py::none(),
          "The red, green and blue channels of a colour image as a tuple of three one-channel "
          "Images, each a copy of its channel bit for bit, with the image's keywords and a "
          "HISTORY entry that names the channel and the image (name). With space 'hsv', 'hsi', "
          "'xyz', 'lab' or 'lch' the tuple holds the components of that colour space instead, "
          "each a sample from 0 to 1 as combine_channels takes them (colour_spaces() states the "
          "mapping of each); a pixel with a sample that is not finite is NaN in all three. "
          "Combining them in the same space gives an image with samples from 0 to 1 back within "
          "about 5e-6. Raises ProcessError for an image without three channels.");
    m.def("extract_luminance", &extract, py::arg("image"), py::arg("kind") = "lightness",
          py::kw_only(), py::arg("name") = "the image", py::arg("threads") = 0,
          py::arg("progress") = py::none(),
          "The brightness of a colour image as a new one-channel Image. kind 'lightness': the "
          "grey of the same CIE L* as each pixel, the samples taken as stretched (sRGB-encoded) "
          "values, for stretched images and what replace_lightness puts back; 'luminance': "
          "0.2126 R + 0.7152 G + 0.0722 B of the samples as they are (ITU-R BT.709), for linear "
          "images. Raises ProcessError for an image without three channels.");
    m.def("separate_dual_band", &separate, py::arg("image"), py::kw_only(),
          py::arg("name") = "the image", py::arg("threads") = 0, py::arg("progress") = py::none(),
          "Separates H-alpha and O III in a linear colour image taken through a dual-band filter, "
          "as the process dual_band_separation does, and returns them as two one-channel Images "
          "instead of one colour image. The keyword arguments are the parameters of "
          "dual_band_separation (process('dual_band_separation') describes them): matrix "
          "'coefficients' (the default; red_ha ... blue_oiii, by default each line in its own "
          "channels), 'filter_bands' (the bands ha_centre, ha_width, oiii_centre, oiii_width) "
          "or 'filter_curve' (filter_curve), both with the camera: camera 'not_known', 'colour' "
          "(colour_sensor, such as 'spcc.sony_imx571', and glass) or 'curves' (sensor, "
          "red_filter, green_filter, blue_filter and glass; naming these without camera means "
          "it); and balmer_decrement, pedestal, ceiling. Each image has the colour image's "
          "keywords "
          "and astrometric solution, FILTER 'Ha' or 'OIII' and a HISTORY entry that names the "
          "image (name). Returns a dict: h_alpha, oiii, matrix (the response of red, green and "
          "blue to each line as three (H-alpha, O III) tuples, largest 1), background, "
          "pixel_noise, noise (that of blocks of noise_scale pixels, from which the weights "
          "come), noise_scale, correlation (red and green, red and blue, green and blue), "
          "weights, solve (the factors of red, green and blue for H-alpha and for O III), "
          "result_noise, amplification (of the noise, against one line alone), "
          "continuum_amplification (None for coefficients), pedestal, warnings and messages "
          "(the report of the process). Raises ProcessError for an image without three "
          "channels and for a matrix that cannot tell the lines apart, and ParameterError for "
          "unknown or wrong parameters.");
    m.def("add_narrowband_image", &add_narrowband_image, py::arg("image"), py::arg("source"),
          py::kw_only(), py::arg("hue") = 0.0, py::arg("strength") = 1.0, py::arg("blend") = "add",
          py::arg("background") = "measured",
          py::arg(add_narrowband_saturation_parameter.data()) = 1.0, py::arg("name") = "source",
          py::arg("threads") = 0, py::arg("progress") = py::none(),
          "The process add_narrowband with its source: colours the one-channel image source by "
          "hue (degrees: 0 red, 180 cyan, 210 the blue-green of O III) and strength, as "
          "combine_channels colours a source, and puts it into the colour image image of the "
          "same width and height. blend 'add' (the default, for linear images) adds it to "
          "the channels, 'screen' (for stretched images) screens it in without going beyond "
          "white, 'lighten' takes it only where it is brighter. background 'measured' (the "
          "default) takes the source's sky level, a clipped median, off first; 'none' takes the "
          "source as it is. saturation below 1 mixes the colour towards white. name names the "
          "source in messages. image stays as it is: a new Image is returned. Raises "
          "ProcessError for a source of another size or with more than one channel, or an image "
          "without three channels, and ParameterError for settings that are not allowed. "
          "Releases the GIL; progress and Ctrl-C work as for processes.");
    m.def("colour_weights", &colour_weights, py::arg("hue"), py::arg("strength") = 1.0,
          py::arg(add_narrowband_saturation_parameter.data()) = 1.0,
          "The weights (red, green, blue) of a colour as combine_channels and "
          "add_narrowband_image use it: strength times the colour of the hexcone of HSV at the "
          "value 1 with this hue in degrees and saturation, (1, 0, 0) for 0, (0, 1, 1) for 180, "
          "(1, 0.5, 0) for 30. Raises ParameterError for a hue that is not finite, a negative "
          "strength or a saturation outside 0 to 1.");
    m.def("colour_of_weights", &colour_of_weights, py::arg("red"), py::arg("green"),
          py::arg("blue"),
          "The colour (hue, strength, saturation) whose weights colour_weights gives as these; "
          "None for a negative weight or one that is not finite, which no colour has.");
    m.def("channel_presets", &presets,
          "The presets of combine_channels as a list of dicts: 'identifier', 'label', "
          "'channels' (for red, green and blue a list of (filter, weight) tuples), "
          "'filters' (the filters it needs, in order) and 'colours' (a dict: for each of these "
          "filters its colour as a (hue, strength, saturation) tuple).");
    m.def(
        "channel_filters",
        [] {
            py::list list;
            for (const ChannelFilterInfo& info : channel_filters()) {
                list.append(py::make_tuple(std::string(info.identifier), std::string(info.label)));
            }
            return list;
        },
        "The filters combine_channels tells sources apart by, as (identifier, label) tuples.");
    m.def("colour_spaces", &spaces,
          "The colour spaces of combine_channels and split_channels as a list of dicts: "
          "'identifier', 'label', 'components' (three dicts of 'identifier', 'label', 'suffix' "
          "for the names of split images, and 'range', how the component maps to 0 to 1) and "
          "'lightness_component' (the index of the component that is the lightness or "
          "luminance itself, or None).");
    m.def("image_filter", &image_filter, py::arg("image"),
          "The filter the header of an image records (the keyword FILTER, recognised as "
          "combine_channels recognises it), as its identifier, or None.");
}

} // namespace starbench::python
