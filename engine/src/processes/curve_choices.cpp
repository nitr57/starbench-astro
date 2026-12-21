// SPDX-License-Identifier: GPL-3.0-or-later

// The parameters by which processes choose curves over wavelength (processes/curve_choices.h).

#include "processes/curve_choices.h"

#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// One name for each maker that the collections write in several ways, by the spelling in lower
/// case without spaces at the ends. A maker not listed keeps its spelling (the first in the
/// order of the lists, where only the letter case differs).
struct MakerSpelling {
    std::string_view written;
    std::string_view shown;
};
constexpr std::array<MakerSpelling, 6> maker_spellings{{
    // "SVBONY", "SVBONY " and "Svbony" in the filters for the whole camera, "SvBONY" too.
    {"svbony", "SVBONY"},
    // The maker's series of mono filters, beside its filters for the whole camera.
    {"antlia pro series", "Antlia"},
    {"sightron", "Sightron"},
    // The IDAS filters, under their distributor's name for one of them ("Hutech IDAS LPS-P2").
    {"hutech", "IDAS"},
    // The standard photometric systems, which no maker makes alone.
    {"standard johnson photometric series", "Photometric standards"},
    {"standard sloan sdss photometric series", "Photometric standards"},
}};

/// Curves that no list offers, with why: their identifiers stay valid for settings stored
/// before, and lists offer what they stand for under another identifier.
constexpr std::array<std::string_view, 3> hidden_curves{
    // "No filter" (a transmission of 1 from 200 to 1100 nm): the option None does the same.
    "spcc.no_filter",
    // "Full spectrum (no filter)", the built-in filter of a camera that has none: the same as
    // None, Clear.
    "spcc.full_spectrum_lpf",
    // "Sony IMX411/455/461/533/571", one curve for a family of mono sensors, the same numbers as
    // the collection's "Generic mono sensor": Starbench's collection has a curve for each of
    // these sensors, read from the graph of a camera with that sensor (data/curves/starbench).
    "spcc.sony_imx",
};

std::string folded(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

/// The first word of a text.
std::string_view first_word(std::string_view text) {
    text = trimmed(text);
    return text.substr(0, text.find(' '));
}

/// The order of channels within a model: red, green, blue, luminance, the others.
int channel_rank(const std::string& channel) {
    constexpr std::array<std::string_view, 4> order{"red", "green", "blue", "luminance"};
    const auto* found = std::find(order.begin(), order.end(), channel);
    return static_cast<int>(found - order.begin());
}

/// Whether the words of the channel of a mono filter name the colour ("red", "green and red").
bool names_colour(const std::string& channel, std::string_view colour) {
    std::size_t start = 0;
    while (start < channel.size()) {
        std::size_t end = channel.find(' ', start);
        if (end == std::string::npos) {
            end = channel.size();
        }
        if (std::string_view(channel).substr(start, end - start) == colour) {
            return true;
        }
        start = end + 1;
    }
    return false;
}

bool built_in(const Curve& curve) {
    return std::any_of(builtin_curves().begin(), builtin_curves().end(), [&](const Curve& other) {
        return other.identifier() == curve.identifier();
    });
}

constexpr std::string_view built_in_group = "Built in";
constexpr std::string_view imported_group = "Imported";

/// How the list offers a curve of its kind, and in which group with which label.
struct Placement {
    OptionOffer offer = OptionOffer::on_request;
    std::string group;
    std::string label;
    /// Sort keys within the group.
    std::string model;
    int rank = 0;
};

/// The group of a white reference of the collection, and its label: galaxies, and stars by
/// spectral class.
std::pair<std::string, std::string> white_group(const Curve& curve) {
    const CollectionEntry& entry = *curve.info().collection;
    std::string name = curve.name();
    if (folded(entry.maker).find("pickles") != std::string::npos) {
        // "Star, type A0(i)", "Star, type RF8(v)": r is metal-rich, w metal-weak.
        constexpr std::string_view prefix = "Star, type ";
        std::string type = name.starts_with(prefix) ? name.substr(prefix.size()) : name;
        std::string note;
        if (type.size() > 2 && (type[0] == 'R' || type[0] == 'W') &&
            std::isalpha(static_cast<unsigned char>(type[1])) != 0) {
            note = type[0] == 'R' ? ", metal-rich" : ", metal-weak";
            type.erase(0, 1);
            // "Wk3(iii)": the class in capitals, as everywhere else.
            type[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(type[0])));
        }
        const std::string type_class = type.substr(0, 1);
        return {"Stars, class " + type_class, type + note};
    }
    constexpr std::string_view galaxy = "Galaxy, ";
    if (name.starts_with(galaxy)) {
        name.erase(0, galaxy.size());
        name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    }
    return {"Galaxies (SWIRE templates)", name};
}

/// The rank of a group of white references: galaxies, then stars from hot to cool.
int white_group_rank(const std::string& group) {
    constexpr std::string_view classes = "OBAFGKM";
    constexpr std::string_view stars = "Stars, class ";
    if (group.starts_with(stars) && group.size() > stars.size()) {
        const std::size_t found = classes.find(group[stars.size()]);
        return 1 + static_cast<int>(found == std::string_view::npos ? classes.size() : found);
    }
    return 0;
}

Placement place(CurveList list, const Curve& curve) {
    Placement placement;
    placement.label = curve.name();
    const std::optional<CollectionEntry>& entry = curve.info().collection;
    if (!entry) {
        if (built_in(curve)) {
            placement.group = std::string(built_in_group);
            switch (list) {
            case CurveList::sensor:
                if (curve.identifier() == "flat_qe") {
                    placement.offer = OptionOffer::listed;
                    placement.group.clear();
                    placement.label = "Not known: flat 300 to 1100 nm";
                }
                break;
            case CurveList::front_filter:
            case CurveList::glass:
                if (curve.identifier() == "ideal_luminance") {
                    // The UV/IR cut of no maker in particular: a choice of its own.
                    placement.offer = OptionOffer::listed;
                    placement.group.clear();
                    placement.label = "UV/IR cut, ideal 400 to 700 nm";
                }
                break;
            case CurveList::red:
            case CurveList::green:
            case CurveList::blue: {
                constexpr std::array<std::string_view, 3> ideal{"ideal_red", "ideal_green",
                                                                "ideal_blue"};
                const auto channel =
                    static_cast<std::size_t>(list) - static_cast<std::size_t>(CurveList::red);
                if (curve.identifier() == ideal[channel]) {
                    placement.offer = OptionOffer::listed;
                    placement.group.clear();
                }
                break;
            }
            case CurveList::broadband:
                if (curve.identifier().starts_with("ideal_")) {
                    placement.offer = OptionOffer::listed;
                }
                break;
            case CurveList::white_reference:
                placement.offer = OptionOffer::listed;
                break;
            }
            return placement;
        }
        // Imported curves are the user's own: listed wherever their kind is chosen.
        placement.offer = OptionOffer::listed;
        placement.group = std::string(imported_group);
        return placement;
    }
    placement.group = shown_maker(*entry);
    placement.model = folded(without_maker(entry->model, *entry));
    placement.rank = channel_rank(entry->channel);
    placement.label = without_maker(curve.name(), *entry);
    const CollectionCurveType type = entry->type;
    switch (list) {
    case CurveList::sensor:
        placement.offer = OptionOffer::listed;
        break;
    case CurveList::front_filter:
        if (type == CollectionCurveType::camera_filter) {
            placement.offer = OptionOffer::listed;
        }
        break;
    case CurveList::glass:
        if (type == CollectionCurveType::built_in_filter) {
            placement.offer = OptionOffer::listed;
        }
        break;
    case CurveList::red:
    case CurveList::green:
    case CurveList::blue: {
        constexpr std::array<std::string_view, 3> colours{"red", "green", "blue"};
        const auto channel =
            static_cast<std::size_t>(list) - static_cast<std::size_t>(CurveList::red);
        if (type == CollectionCurveType::mono_filter &&
            names_colour(entry->channel, colours[channel])) {
            placement.offer = OptionOffer::listed;
        }
        break;
    }
    case CurveList::broadband:
        if (type == CollectionCurveType::mono_filter) {
            placement.offer = OptionOffer::listed;
        }
        break;
    case CurveList::white_reference: {
        placement.offer = OptionOffer::listed;
        auto [group, label] = white_group(curve);
        placement.group = std::move(group);
        placement.label = std::move(label);
        placement.model = folded(placement.label);
        break;
    }
    }
    if (type == CollectionCurveType::mono_filter && placement.label.size() <= 2) {
        // "R" of a set: with the set's name.
        placement.label = without_maker(entry->model, *entry) + " " + placement.label;
    }
    if (placement.offer == OptionOffer::on_request) {
        // Among curves of every kind: say what it is.
        placement.label += ", " + std::string(collection_curve_type_text(type));
    }
    return placement;
}

} // namespace

CurveKind curve_list_kind(CurveList list) noexcept {
    switch (list) {
    case CurveList::sensor:
        return CurveKind::sensor;
    case CurveList::white_reference:
        return CurveKind::white_reference;
    case CurveList::front_filter:
    case CurveList::glass:
    case CurveList::red:
    case CurveList::green:
    case CurveList::blue:
    case CurveList::broadband:
        break;
    }
    return CurveKind::filter;
}

std::string shown_maker(const CollectionEntry& entry) {
    const std::string written = folded(trimmed(entry.maker));
    for (const MakerSpelling& spelling : maker_spellings) {
        if (written == spelling.written) {
            return std::string(spelling.shown);
        }
    }
    if (written.empty() || written == "n/a" || written == "generic") {
        // A curve without a maker (the collection reads "N/A" as Generic): the maker its model
        // names, where another curve of the collections has that maker ("Canon LPF", "Baader
        // BCF"); else none in particular.
        const std::string word = folded(first_word(entry.model));
        if (!word.empty() && word != "generic" && word != "n/a") {
            for (const Curve& curve : collection_curves()) {
                const auto& other = curve.info().collection;
                if (other && folded(trimmed(other->maker)) == word) {
                    return shown_maker(*other);
                }
            }
        }
        return "Generic";
    }
    return std::string(trimmed(entry.maker));
}

std::string without_maker(std::string_view text, const CollectionEntry& entry) {
    const std::array<std::string, 2> makers{folded(trimmed(entry.maker)),
                                            folded(shown_maker(entry))};
    std::string_view rest = trimmed(text);
    for (bool removed = true; removed;) {
        removed = false;
        for (const std::string& maker : makers) {
            if (maker.empty() || maker == "generic" || rest.size() <= maker.size() + 1) {
                continue;
            }
            if (folded(rest.substr(0, maker.size())) == maker && rest[maker.size()] == ' ') {
                rest = trimmed(rest.substr(maker.size() + 1));
                removed = true;
            }
        }
    }
    return rest.empty() ? std::string(trimmed(text)) : std::string(rest);
}

bool hidden_curve(std::string_view identifier) noexcept {
    return std::find(hidden_curves.begin(), hidden_curves.end(), identifier) != hidden_curves.end();
}

ChoiceParameter curve_choice(CurveList list, std::string default_value,
                             std::optional<ChoiceOption> first) {
    ChoiceParameter choice;
    choice.default_value = std::move(default_value);
    choice.current_options = [list, first = std::move(first)] {
        const CurveKind kind = curve_list_kind(list);
        std::vector<ChoiceOption> options;
        if (first) {
            options.push_back(*first);
        }
        if (list == CurveList::front_filter) {
            options.push_back(ChoiceOption{.identifier = no_filter,
                                           .label = "None",
                                           .help = "No filter in front of the camera."});
        } else if (list == CurveList::glass) {
            options.push_back(ChoiceOption{
                .identifier = no_filter,
                .label = "Clear (anti-reflection only)",
                .help = "A clear window in front of the sensor, which passes all the light "
                        "the sensor sees."});
        }
        struct Sorted {
            std::tuple<int, int, std::string, std::string, int, std::string, std::size_t> key;
            ChoiceOption option;
        };
        std::vector<Sorted> sorted;
        for_each_available_curve([&](const Curve& curve) {
            if (curve.kind() != kind) {
                return;
            }
            Placement placement = place(list, curve);
            ChoiceOption option{.identifier = curve.identifier(),
                                .label = std::move(placement.label),
                                .help = curve.source().empty() ? curve.name() : curve.source(),
                                .group = std::move(placement.group),
                                .offer = hidden_curve(curve.identifier()) ? OptionOffer::hidden
                                                                          : placement.offer};
            // Options by themselves, the built-in ones, the imported ones (these in their own
            // order), then the makers in alphabetical order; the options offered on request
            // after all others.
            const bool collection = curve.info().collection.has_value();
            int section = 0;
            if (!option.group.empty() && !collection) {
                section = option.group == built_in_group ? 1 : 2;
            } else if (collection) {
                section =
                    3 + (list == CurveList::white_reference ? white_group_rank(option.group) : 0);
            }
            const int offered = option.offer == OptionOffer::on_request ? 1 : 0;
            sorted.push_back(
                Sorted{.key = {offered, section, collection ? folded(option.group) : std::string(),
                               collection ? placement.model : std::string(),
                               collection ? placement.rank : 0,
                               collection ? folded(option.label) : std::string(), sorted.size()},
                       .option = std::move(option)});
        });
        std::sort(sorted.begin(), sorted.end(),
                  [](const Sorted& a, const Sorted& b) { return a.key < b.key; });
        for (Sorted& item : sorted) {
            options.push_back(std::move(item.option));
        }
        return options;
    };
    choice.unavailable_help = missing_curve_help;
    return choice;
}

RealParameter wavelength_parameter(double default_value) {
    return RealParameter{.default_value = default_value,
                         .minimum = 300.0,
                         .maximum = 1100.0,
                         .step = 0.1,
                         .scale = ControlScale::linear,
                         .unit = "nm",
                         .decimals = 2};
}

RealParameter bandwidth_parameter() {
    return RealParameter{.default_value = 7.0,
                         .minimum = 1.0,
                         .maximum = 50.0,
                         .step = 0.5,
                         .scale = ControlScale::logarithmic,
                         .unit = "nm",
                         .decimals = 1};
}

ParameterCondition used_with(std::string parameter, std::initializer_list<std::string> options) {
    return ParameterCondition{.parameter = std::move(parameter), .options = options};
}

ParameterCondition shown_with(std::string parameter, std::initializer_list<std::string> options) {
    return ParameterCondition{.parameter = std::move(parameter), .options = options, .hide = true};
}

Curve chosen_curve(const ParameterSet& parameters, std::string_view parameter, CurveKind kind) {
    const std::string& identifier = parameters.choice(parameter);
    std::optional<Curve> curve = find_curve(identifier);
    if (!curve || curve->kind() != kind) {
        throw ProcessError("The curve '" + identifier + "' of " + std::string(parameter) +
                           " is not available. " + missing_curve_help);
    }
    return std::move(*curve);
}

std::string narrowband_line_text(double centre, double width) {
    return "line " + shortest_real_text(centre) + " " + shortest_real_text(width);
}

Curve curve_of_text(std::string_view text, CurveKind kind) {
    constexpr std::string_view line = "line ";
    if (kind == CurveKind::filter && text.substr(0, line.size()) == line) {
        const std::string_view numbers = text.substr(line.size());
        const std::size_t space = numbers.find(' ');
        if (space != std::string_view::npos) {
            const std::optional<double> centre = parse_real(numbers.substr(0, space));
            const std::optional<double> width = parse_real(numbers.substr(space + 1));
            if (centre && width && *centre > 0.0 && *width > 0.0) {
                return narrowband_filter(*centre, *width);
            }
        }
    }
    std::optional<Curve> curve = find_curve(text);
    if (!curve || curve->kind() != kind) {
        throw ProcessError("The curve '" + std::string(text) + "' is not available. " +
                           missing_curve_help);
    }
    return std::move(*curve);
}

} // namespace starbench::detail
