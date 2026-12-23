// SPDX-License-Identifier: GPL-3.0-or-later

// The description of a camera by the questions its owner can answer
// (processes/camera_description.h).

#include "processes/camera_description.h"

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

constexpr std::array<std::string_view, 3> channel_names{"red", "green", "blue"};

std::string folded(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

/// The wavelengths in nanometres, as a help text writes them.
std::string nanometres(double value) { return shortest_real_text(std::round(value)); }

/// Where the curves of a model come from and what they cover.
std::string model_help(std::string source, double first, double last) {
    if (!source.empty() && source.back() != '.') {
        source += '.';
    }
    return source + (source.empty() ? "" : " ") + "Its curves cover " + nanometres(first) + " to " +
           nanometres(last) + " nm.";
}

/// The ranges all three curves cover.
std::pair<double, double> covered(const std::array<const Curve*, 3>& curves) {
    double first = 0.0;
    double last = longest_curve_wavelength;
    for (const Curve* curve : curves) {
        first = std::max(first, curve->first_wavelength());
        last = std::min(last, curve->last_wavelength());
    }
    return {first, last};
}

} // namespace

std::optional<std::pair<std::string, std::size_t>> imported_channel(std::string_view identifier) {
    for (std::size_t c = 0; c < 3; ++c) {
        const std::string_view name = channel_names[c];
        if (identifier.size() > name.size() + 1 && identifier.ends_with(name)) {
            const char separator = identifier[identifier.size() - name.size() - 1];
            if (separator == '_' || separator == '.' || separator == '-') {
                return std::pair{
                    std::string(identifier.substr(0, identifier.size() - name.size() - 1)), c};
            }
        }
    }
    return std::nullopt;
}

ChoiceOption not_known_camera_option() {
    return ChoiceOption{.identifier = camera_not_known,
                        .label = "Not known",
                        .help = "The camera is not known: each channel takes the ideal band "
                                "(blue 400 to 500 nm, green 500 to 600 nm, red 600 to 700 nm) "
                                "with a flat efficiency, a rough start."};
}

ChoiceOption colour_camera_option() {
    return ChoiceOption{.identifier = camera_colour,
                        .label = "Colour camera",
                        .help = "A one-shot colour camera: its sensor stands for the curves of "
                                "its red, green and blue pixels."};
}

ChoiceOption mono_camera_option() {
    return ChoiceOption{.identifier = camera_mono,
                        .label = "Mono camera with filters",
                        .help = "A mono camera that took red, green and blue through three "
                                "filters: the sensor's efficiency and the filters' curves, or "
                                "narrowband lines."};
}

std::vector<ColourSensorModel> colour_sensor_models() {
    std::vector<ColourSensorModel> models;
    {
        const std::array<Curve, 3> ideal = ideal_bands();
        models.push_back(ColourSensorModel{
            .identifier = ideal_colour_sensor,
            .label = "Not known: ideal bands",
            .group = {},
            .help = "The ideal bands of red (600 to 700 nm), green (500 to 600 nm) and blue "
                    "(400 to 500 nm), for a sensor whose curves are not known.",
            .channels = {ideal[0].identifier(), ideal[1].identifier(), ideal[2].identifier()},
            .first_wavelength = 400.0,
            .last_wavelength = 700.0});
    }
    // The channels of the collections' colour sensors by file, and imported filter curves by the
    // model their identifiers name.
    struct Found {
        std::array<std::optional<Curve>, 3> channels;
        bool imported = false;
    };
    std::map<std::string, Found> found;
    std::vector<std::string> order;
    for_each_available_curve([&](const Curve& curve) {
        if (curve.kind() != CurveKind::filter) {
            return;
        }
        const std::optional<CollectionEntry>& entry = curve.info().collection;
        std::string model;
        std::size_t channel = 3;
        bool imported = false;
        if (entry) {
            if (entry->type != CollectionCurveType::colour_sensor) {
                return;
            }
            const auto name = std::find(channel_names.begin(), channel_names.end(),
                                        std::string_view(entry->channel));
            const std::size_t dot = curve.identifier().rfind('.');
            if (name == channel_names.end() || dot == std::string::npos) {
                return;
            }
            channel = static_cast<std::size_t>(name - channel_names.begin());
            model = curve.identifier().substr(0, dot);
        } else {
            const bool is_built_in =
                std::any_of(builtin_curves().begin(), builtin_curves().end(),
                            [&](const Curve& b) { return b.identifier() == curve.identifier(); });
            const auto parts = imported_channel(curve.identifier());
            // A curve imported as a filter lacks the sensor's efficiency.
            if (is_built_in || !parts || curve.info().response == CurveResponse::filter) {
                return;
            }
            model = parts->first;
            channel = parts->second;
            imported = true;
        }
        auto [place, added] = found.try_emplace(model);
        if (added) {
            order.push_back(model);
            place->second.imported = imported;
        }
        if (place->second.imported == imported && !place->second.channels[channel]) {
            place->second.channels[channel] = curve;
        }
    });
    std::vector<ColourSensorModel> imported;
    std::vector<std::pair<std::tuple<std::string, std::string>, ColourSensorModel>> collected;
    for (const std::string& model : order) {
        const Found& item = found.at(model);
        if (!item.channels[0] || !item.channels[1] || !item.channels[2]) {
            continue;
        }
        const auto [first, last] =
            covered({&*item.channels[0], &*item.channels[1], &*item.channels[2]});
        ColourSensorModel entry{.identifier = model,
                                .label = {},
                                .group = {},
                                .help = {},
                                .channels = {item.channels[0]->identifier(),
                                             item.channels[1]->identifier(),
                                             item.channels[2]->identifier()},
                                .first_wavelength = first,
                                .last_wavelength = last};
        if (item.imported) {
            entry.label = model;
            entry.group = "Imported";
            entry.help = model_help("Imported curves " + entry.channels[0] + ", " +
                                        entry.channels[1] + " and " + entry.channels[2],
                                    first, last);
            imported.push_back(std::move(entry));
            continue;
        }
        const CollectionEntry& collection = *item.channels[0]->info().collection;
        entry.group = shown_maker(collection);
        entry.label = without_maker(collection.model, collection);
        entry.help = model_help(collection.data_source, first, last);
        collected.emplace_back(std::tuple{folded(entry.group), folded(entry.label)},
                               std::move(entry));
    }
    std::stable_sort(collected.begin(), collected.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    models.insert(models.end(), std::make_move_iterator(imported.begin()),
                  std::make_move_iterator(imported.end()));
    for (auto& [key, model] : collected) {
        models.push_back(std::move(model));
    }
    return models;
}

std::optional<ColourSensorModel> find_colour_sensor(std::string_view identifier) {
    for (ColourSensorModel& model : colour_sensor_models()) {
        if (model.identifier == identifier) {
            return std::move(model);
        }
    }
    return std::nullopt;
}

std::optional<ColourSensorModel>
colour_sensor_of_channels(const std::array<std::string, 3>& channels) {
    for (ColourSensorModel& model : colour_sensor_models()) {
        if (model.channels == channels) {
            return std::move(model);
        }
    }
    return std::nullopt;
}

ChoiceParameter colour_sensor_choice() {
    ChoiceParameter choice;
    choice.default_value = ideal_colour_sensor;
    choice.current_options = [] {
        std::vector<ChoiceOption> options;
        for (ColourSensorModel& model : colour_sensor_models()) {
            options.push_back(ChoiceOption{.identifier = std::move(model.identifier),
                                           .label = std::move(model.label),
                                           .help = std::move(model.help),
                                           .group = std::move(model.group)});
        }
        return options;
    };
    choice.unavailable_help =
        "The sensor's curves may have been removed or imported on another computer: import "
        "its three curves again (as channels of a colour sensor, named NAME_red, NAME_green and "
        "NAME_blue), or choose another. For "
        "spcc. identifiers, download the Siril SPCC database in Settings or use starbench-cli "
        "curves --download-spcc --allow-download.";
    return choice;
}

std::array<Curve, 3> chosen_colour_sensor(const ParameterSet& parameters,
                                          std::string_view parameter) {
    const std::string& identifier = parameters.choice(parameter);
    const std::optional<ColourSensorModel> model = find_colour_sensor(identifier);
    if (!model) {
        throw ProcessError("The colour sensor '" + identifier + "' of " + std::string(parameter) +
                           " is not available. " + colour_sensor_choice().unavailable_help);
    }
    std::array<Curve, 3> curves;
    for (std::size_t c = 0; c < 3; ++c) {
        std::optional<Curve> curve = find_curve(model->channels[c]);
        if (!curve) {
            throw ProcessError("The curve '" + model->channels[c] + "' of the colour sensor '" +
                               identifier + "' is not available. " + missing_curve_help);
        }
        curves[c] = std::move(*curve);
    }
    return curves;
}

std::array<Curve, 3> ideal_bands() {
    return {*find_curve("ideal_red"), *find_curve("ideal_green"), *find_curve("ideal_blue")};
}

CameraResponse camera_of(const std::array<Curve, 3>& channels, const std::optional<Curve>& front,
                         const std::optional<Curve>& glass, Curve sensor) {
    CameraResponse camera;
    for (std::size_t c = 0; c < 3; ++c) {
        camera.channels[c] =
            ChannelResponse{.name = std::string(channel_names[c]), .filters = {channels[c]}};
        if (front) {
            camera.channels[c].filters.push_back(*front);
        }
        if (glass) {
            camera.channels[c].filters.push_back(*glass);
        }
    }
    camera.sensor = std::move(sensor);
    camera.detector = Detector::photon_counting;
    return camera;
}

std::optional<Curve> optional_filter(const ParameterSet& parameters, std::string_view parameter) {
    if (parameters.choice(parameter) == no_filter) {
        return std::nullopt;
    }
    return chosen_curve(parameters, parameter, CurveKind::filter);
}

} // namespace starbench::detail
