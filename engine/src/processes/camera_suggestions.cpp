// SPDX-License-Identifier: GPL-3.0-or-later

// What an image's header suggests for the settings of the camera (starbench/camera_suggestions.h).
//
// Sources for the keywords: the FITS Standard, version 4.0 (IAU FITS Working Group, 2016), for
// INSTRUME (section 4.4.2.2); N.I.N.A. by Stefan Berg and contributors (MPL-2.0,
// https://github.com/isbeorn/nina, its documentation of the FITS keywords at
// https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/): INSTRUME as the
// camera's name, FILTER from the filter wheel and BAYERPAT; and the INDI library by Jasem Mutlaq
// and contributors (GNU Library General Public License, version 2,
// https://github.com/indilib/indi, libs/indibase/indiccd.cpp): INSTRUME as the device's name and
// BAYERPAT where the sensor has a mosaic. COLORTYP with a pattern is a convention of other
// capture programs. No code was taken from either. docs/procedures/spectral_curves.md says more.

#include <starbench/camera_suggestions.h>

#include "processes/curve_choices.h"
#include "text/number_text.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/channels.h>
#include <starbench/colour_filter_array.h>
#include <starbench/dual_band.h>
#include <starbench/flux_scale.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

constexpr std::string_view table_file_name = "cameras.tsv";

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

// --- Names
// ----------------------------------------------------------------------------------------

/// The words of drivers and programs that a header puts beside a camera's name.
constexpr std::array<std::string_view, 13> driver_words{
    "ccd",    "cmos", "camera", "ascom", "indi", "alpaca", "driver",
    "native", "usb",  "usb2",   "usb3",  "x64",  "x86"};

/// Names of makers and their drivers that stand in front of a camera's name in headers, besides
/// the makers of the camera table.
constexpr std::array<std::string_view, 12> maker_words{"zwo",     "qhy",     "qhyccd", "playerone",
                                                       "toupcam", "touptek", "svbony", "altair",
                                                       "atik",    "artemis", "sbig",   "moravian"};

/// The words of variants of one camera, which share its sensor.
constexpr std::array<std::string_view, 5> variant_words{"pro", "air", "duo", "cool", "plus"};

bool is_letter_or_digit(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool contains(std::span<const std::string_view> words, std::string_view word) {
    return std::find(words.begin(), words.end(), word) != words.end();
}

/// The text without its parts in brackets, and without an unclosed bracket and what follows.
std::string without_brackets(std::string_view text) {
    std::string result;
    int depth = 0;
    for (const char c : text) {
        if (c == '(' || c == '[') {
            ++depth;
        } else if ((c == ')' || c == ']') && depth > 0) {
            --depth;
            result.push_back(' ');
        } else if (depth == 0) {
            result.push_back(c);
        }
    }
    return result;
}

/// The words of a name: runs of letters and digits in lower case, without the bracketed parts and
/// the words of drivers.
std::vector<std::string> name_words(std::string_view name) {
    const std::string text = without_brackets(name);
    std::vector<std::string> words;
    std::string word;
    const auto finish = [&] {
        if (!word.empty() && !contains(driver_words, word)) {
            words.push_back(word);
        }
        word.clear();
    };
    for (const char c : text) {
        if (is_letter_or_digit(c)) {
            word.push_back(lower(c));
        } else {
            finish();
        }
    }
    finish();
    return words;
}

std::string joined(std::span<const std::string> words) {
    std::string text;
    for (const std::string& word : words) {
        text += word;
    }
    return text;
}

bool has_digit(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// A word that may follow a camera's name in a header without naming another camera: a variant,
/// the number a driver gives a second camera, or a serial number.
bool trailing_word(std::string_view word) {
    if (contains(variant_words, word)) {
        return true;
    }
    if (word.size() <= 2 &&
        std::all_of(word.begin(), word.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        return true;
    }
    const bool hexadecimal = std::all_of(word.begin(), word.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
    return word.size() >= 6 && hexadecimal && has_digit(word);
}

/// Whether start is the beginning of words, word by word, and what follows passes allowed.
template <typename Allowed>
bool starts_with_words(std::span<const std::string> words, std::span<const std::string> start,
                       Allowed allowed) {
    if (start.empty() || start.size() >= words.size()) {
        return false;
    }
    if (!std::equal(start.begin(), start.end(), words.begin())) {
        return false;
    }
    return std::all_of(words.begin() + static_cast<std::ptrdiff_t>(start.size()), words.end(),
                       [&](const std::string& word) { return allowed(word); });
}

/// The ways of reading a header's name of a camera: each part between ':' as it is and without
/// the makers' names in front.
std::vector<std::vector<std::string>> header_readings(std::string_view name,
                                                      const std::set<std::string>& makers) {
    std::vector<std::string_view> parts{name};
    for (std::size_t start = 0; start <= name.size();) {
        std::size_t end = name.find(':', start);
        if (end == std::string_view::npos) {
            end = name.size();
        }
        if (start != 0 || end != name.size()) {
            parts.push_back(name.substr(start, end - start));
        }
        start = end + 1;
    }
    std::vector<std::vector<std::string>> readings;
    const auto add = [&readings](std::vector<std::string> words) {
        if (!words.empty() &&
            std::find(readings.begin(), readings.end(), words) == readings.end()) {
            readings.push_back(std::move(words));
        }
    };
    for (const std::string_view part : parts) {
        std::vector<std::string> words = name_words(part);
        add(words);
        // Makers in front, one or two words each ("Player One").
        for (bool removed = true; removed && !words.empty();) {
            removed = false;
            for (std::size_t count = 2; count >= 1 && !removed; --count) {
                if (words.size() <= count) {
                    continue;
                }
                const std::string front = joined(std::span<const std::string>(words.data(), count));
                if (makers.contains(front) || contains(maker_words, front)) {
                    words.erase(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(count));
                    removed = true;
                }
            }
            if (removed) {
                add(words);
            }
        }
    }
    return readings;
}

// --- The curves
// -----------------------------------------------------------------------------------

/// A curve or colour sensor as the suggestions offer it.
struct Known {
    /// The option of the parameter that chooses it.
    std::string option;
    /// As a person reads it: maker and model.
    std::string shown;
    /// The normalised names it answers to.
    std::vector<std::string> keys;
    /// For filters of mono cameras: the words of the channel ("red", "green and red").
    std::string channel;
};

std::string shown_name(const CollectionEntry& entry, std::string_view name) {
    const std::string maker = detail::shown_maker(entry);
    const std::string rest = detail::without_maker(name, entry);
    if (maker == "Generic" || rest.starts_with(maker)) {
        return rest;
    }
    return maker + " " + rest;
}

void add_key(std::vector<std::string>& keys, std::string_view text) {
    std::string key = normalised_camera_name(text);
    if (!key.empty() && std::find(keys.begin(), keys.end(), key) == keys.end()) {
        keys.push_back(std::move(key));
    }
}

/// The names a collection's curve or model answers to: as written, with the maker's name in
/// front, and without it.
std::vector<std::string> keys_of(const CollectionEntry& entry, std::string_view name) {
    std::vector<std::string> keys;
    add_key(keys, name);
    add_key(keys, detail::shown_maker(entry) + " " + std::string(name));
    add_key(keys, entry.maker + " " + std::string(name));
    add_key(keys, detail::without_maker(name, entry));
    return keys;
}

struct KnownCurves {
    std::vector<Known> colour_sensors;
    std::vector<Known> mono_sensors;
    std::vector<Known> front_filters;
    std::vector<Known> channel_filters;
};

KnownCurves known_curves(std::span<const Curve> curves) {
    KnownCurves known;
    // The colour sensors: the channels of a model share the identifier before its last '.'.
    struct Model {
        const CollectionEntry* entry = nullptr;
        std::set<std::string> channels;
    };
    std::map<std::string, Model> models;
    std::vector<std::string> order;
    for (const Curve& curve : curves) {
        const std::optional<CollectionEntry>& entry = curve.info().collection;
        if (!entry || detail::hidden_curve(curve.identifier()) ||
            detail::shown_maker(*entry) == "Generic") {
            continue;
        }
        switch (entry->type) {
        case CollectionCurveType::colour_sensor: {
            const std::size_t dot = curve.identifier().rfind('.');
            if (dot == std::string::npos || curve.kind() != CurveKind::filter) {
                break;
            }
            const std::string model = curve.identifier().substr(0, dot);
            auto [place, added] = models.try_emplace(model);
            if (added) {
                order.push_back(model);
                place->second.entry = &*entry;
            }
            place->second.channels.insert(entry->channel);
            break;
        }
        case CollectionCurveType::mono_sensor:
            known.mono_sensors.push_back(Known{.option = curve.identifier(),
                                               .shown = shown_name(*entry, entry->model),
                                               .keys = keys_of(*entry, entry->model),
                                               .channel = {}});
            break;
        case CollectionCurveType::camera_filter: {
            Known filter{.option = curve.identifier(),
                         .shown = shown_name(*entry, curve.name()),
                         .keys = keys_of(*entry, curve.name()),
                         .channel = {}};
            for (const std::string& key : keys_of(*entry, entry->model)) {
                add_key(filter.keys, key);
            }
            known.front_filters.push_back(std::move(filter));
            break;
        }
        case CollectionCurveType::mono_filter:
            known.channel_filters.push_back(Known{.option = curve.identifier(),
                                                  .shown = shown_name(*entry, curve.name()),
                                                  .keys = keys_of(*entry, curve.name()),
                                                  .channel = entry->channel});
            break;
        case CollectionCurveType::built_in_filter:
        case CollectionCurveType::white_reference:
            break;
        }
    }
    for (const std::string& model : order) {
        const Model& item = models.at(model);
        if (!item.channels.contains("red") || !item.channels.contains("green") ||
            !item.channels.contains("blue")) {
            continue;
        }
        known.colour_sensors.push_back(Known{.option = model,
                                             .shown = shown_name(*item.entry, item.entry->model),
                                             .keys = keys_of(*item.entry, item.entry->model),
                                             .channel = {}});
    }
    return known;
}

/// The known items whose keys hold the name.
std::vector<const Known*> matching(std::span<const Known> items, std::string_view name) {
    const std::string key = normalised_camera_name(name);
    std::vector<const Known*> found;
    if (key.empty()) {
        return found;
    }
    for (const Known& item : items) {
        if (std::find(item.keys.begin(), item.keys.end(), key) != item.keys.end()) {
            found.push_back(&item);
        }
    }
    return found;
}

// --- The header
// -------------------------------------------------------------------------------------

const HeaderKeyword* find_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

/// The text of a keyword with a string value, without spaces at the ends; nothing otherwise.
std::optional<std::string> keyword_text(const ImageMetadata& metadata, std::string_view name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return std::nullopt;
    }
    const auto* text = std::get_if<std::string>(&keyword->value);
    if (text == nullptr) {
        return std::nullopt;
    }
    std::string_view value = *text;
    while (!value.empty() && value.front() == ' ') {
        value.remove_prefix(1);
    }
    while (!value.empty() && value.back() == ' ') {
        value.remove_suffix(1);
    }
    if (value.empty()) {
        return std::nullopt;
    }
    return std::string(value);
}

/// The mosaic pattern a header records, with the keyword it came from.
struct Mosaic {
    std::string keyword;
    std::string pattern;
};

std::optional<Mosaic> mosaic_of(const ImageMetadata& metadata, std::string_view cfa_element) {
    for (const std::string_view name : {"BAYERPAT", "COLORTYP"}) {
        if (const auto text = keyword_text(metadata, name)) {
            if (const auto pattern = parse_cfa_pattern(*text)) {
                return Mosaic{std::string(name), pattern->text()};
            }
        }
    }
    if (const auto pattern = parse_cfa_pattern(cfa_element)) {
        return Mosaic{"ColorFilterArray", pattern->text()};
    }
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == "HISTORY" && keyword.comment.starts_with("Starbench debayer:")) {
            return Mosaic{"HISTORY", {}};
        }
    }
    return std::nullopt;
}

std::string in_quotes(std::string_view text) { return "'" + std::string(text) + "'"; }

std::string listed(const std::vector<std::string>& items) {
    std::string text;
    for (std::size_t i = 0; i < items.size(); ++i) {
        text += (i == 0 ? "" : i + 1 == items.size() ? " and " : ", ") + items[i];
    }
    return text;
}

std::string kind_text(bool colour) { return colour ? "colour camera" : "mono camera"; }

/// What INSTRUME names.
struct CameraMatch {
    /// The table's cameras that match, or none.
    std::vector<const CameraTableEntry*> cameras;
    /// Else the collections' colour sensors whose model it names.
    std::vector<const Known*> colour_sensors;
};

CameraMatch match_camera(std::string_view name, std::span<const CameraTableEntry> table,
                         const KnownCurves& known) {
    std::set<std::string> makers;
    for (const CameraTableEntry& entry : table) {
        makers.insert(normalised_camera_name(entry.maker));
    }
    const std::vector<std::vector<std::string>> readings = header_readings(name, makers);
    CameraMatch match;
    // Exact first, then the starts of names.
    for (int pass = 0; pass < 2 && match.cameras.empty(); ++pass) {
        for (const CameraTableEntry& entry : table) {
            const std::vector<std::string> camera = name_words(entry.camera);
            std::vector<std::string> full = name_words(entry.maker);
            full.insert(full.end(), camera.begin(), camera.end());
            bool found = false;
            for (const std::vector<std::string>& words : readings) {
                for (const std::vector<std::string>* own :
                     std::array<const std::vector<std::string>*, 2>{&camera, &full}) {
                    if (pass == 0) {
                        found = found || joined(words) == joined(*own);
                    } else if (has_digit(joined(words))) {
                        found = found ||
                                starts_with_words(*own, words,
                                                  [](std::string_view word) {
                                                      return contains(variant_words, word);
                                                  }) ||
                                starts_with_words(words, *own, trailing_word);
                    }
                }
            }
            if (found) {
                match.cameras.push_back(&entry);
            }
        }
    }
    if (match.cameras.empty()) {
        for (const std::vector<std::string>& words : readings) {
            for (const Known* sensor : matching(known.colour_sensors, joined(words))) {
                if (std::find(match.colour_sensors.begin(), match.colour_sensors.end(), sensor) ==
                    match.colour_sensors.end()) {
                    match.colour_sensors.push_back(sensor);
                }
            }
        }
    }
    return match;
}

/// The camera table's entry as a person reads it, "ZWO ASI2600MC Pro".
std::string table_camera_text(const CameraTableEntry& entry) {
    return entry.maker + " " + entry.camera;
}

/// The narrowband line of a recognised filter and its centre (the defaults of the calibration's
/// narrowband lines).
std::optional<std::pair<std::string, double>> narrowband_line(ChannelFilter filter) {
    switch (filter) {
    case ChannelFilter::h_alpha:
        return std::pair{std::string("H-alpha"), 656.28};
    case ChannelFilter::o_iii:
        return std::pair{std::string("O III"), 500.68};
    case ChannelFilter::s_ii:
        return std::pair{std::string("S II"), 672.4};
    default:
        return std::nullopt;
    }
}

bool names_colour(const std::string& channel, std::string_view colour) {
    std::size_t start = 0;
    while (start <= channel.size()) {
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

} // namespace

// --- The table
// ------------------------------------------------------------------------------------

std::vector<CameraTableEntry> read_camera_table(std::string_view text, std::string_view file) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::vector<CameraTableEntry> entries;
    std::size_t number = 0;
    bool first = true;
    while (!text.empty()) {
        std::size_t end = text.find('\n');
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(text.size(), end + 1));
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const bool blank = std::all_of(line.begin(), line.end(), [](char c) {
            return std::isspace(static_cast<unsigned char>(c)) != 0;
        });
        if (blank || line.front() == '#') {
            continue;
        }
        const std::string where =
            std::string(file) + " line " + detail::integer_text(static_cast<std::int64_t>(number));
        std::vector<std::string> fields;
        for (std::size_t start = 0;;) {
            const std::size_t tab = line.find('\t', start);
            std::string_view field = line.substr(
                start, tab == std::string_view::npos ? std::string_view::npos : tab - start);
            while (!field.empty() && field.front() == ' ') {
                field.remove_prefix(1);
            }
            while (!field.empty() && field.back() == ' ') {
                field.remove_suffix(1);
            }
            fields.emplace_back(field);
            if (tab == std::string_view::npos) {
                break;
            }
            start = tab + 1;
        }
        if (first && fields.size() >= 2 && fields[0] == "maker" && fields[1] == "camera") {
            first = false;
            continue;
        }
        first = false;
        if (fields.size() != 5) {
            throw CameraTableError(where + ": " +
                                   detail::integer_text(static_cast<std::int64_t>(fields.size())) +
                                   " fields separated by tabs, but a camera has five: maker, "
                                   "camera, sensor, colour or mono, source");
        }
        if (fields[0].empty() || fields[1].empty() || fields[2].empty()) {
            throw CameraTableError(where + ": the maker, the camera and the sensor are needed");
        }
        if (fields[3] != "colour" && fields[3] != "mono") {
            throw CameraTableError(where + ": the kind is '" + fields[3] +
                                   "', but it is colour or mono");
        }
        entries.push_back(CameraTableEntry{.maker = fields[0],
                                           .camera = fields[1],
                                           .sensor = fields[2],
                                           .colour = fields[3] == "colour",
                                           .source = fields[4],
                                           .origin = where});
    }
    return entries;
}

std::filesystem::path shipped_camera_table() {
    const std::filesystem::path folder = shipped_curve_folder();
    return folder.empty() ? folder : folder / "starbench" / table_file_name;
}

std::filesystem::path user_camera_table(const std::filesystem::path& folder) {
    const std::filesystem::path chosen = folder.empty() ? curve_folder() : folder;
    return chosen.empty() ? chosen : chosen / table_file_name;
}

std::vector<CameraTableEntry> camera_table(std::vector<std::string>* problems,
                                           const std::filesystem::path& folder) {
    std::vector<CameraTableEntry> entries;
    // The cameras of the user's own table, as header names are compared.
    std::set<std::pair<std::string, std::string>> own;
    const auto name_of = [](const CameraTableEntry& entry) {
        return std::pair{normalised_camera_name(entry.maker), normalised_camera_name(entry.camera)};
    };
    for (const std::filesystem::path& file : {user_camera_table(folder), shipped_camera_table()}) {
        std::error_code error;
        if (file.empty() || !std::filesystem::is_regular_file(file, error)) {
            continue;
        }
        std::ifstream stream(file, std::ios::in | std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(stream)),
                               std::istreambuf_iterator<char>());
        if (!stream && !stream.eof()) {
            if (problems != nullptr) {
                problems->push_back("cannot read " + path_text(file));
            }
            continue;
        }
        try {
            std::vector<CameraTableEntry> read = read_camera_table(text, path_text(file));
            std::erase_if(
                read, [&](const CameraTableEntry& entry) { return own.contains(name_of(entry)); });
            std::transform(read.begin(), read.end(), std::inserter(own, own.end()), name_of);
            entries.insert(entries.end(), std::make_move_iterator(read.begin()),
                           std::make_move_iterator(read.end()));
        } catch (const CameraTableError& problem) {
            if (problems != nullptr) {
                problems->emplace_back(problem.what());
            }
        }
    }
    return entries;
}

std::string normalised_camera_name(std::string_view name) {
    const std::vector<std::string> words = name_words(name);
    return joined(words);
}

// --- Suggestions
// ----------------------------------------------------------------------------------

const CameraSuggestion* CameraSuggestions::find(SuggestionTopic topic) const noexcept {
    for (const CameraSuggestion& finding : findings) {
        if (finding.topic == topic) {
            return &finding;
        }
    }
    return nullptr;
}

bool CameraSuggestions::suggests(bool certain_only) const noexcept {
    return std::any_of(findings.begin(), findings.end(), [&](const CameraSuggestion& finding) {
        return !finding.settings.empty() && (finding.certain || !certain_only);
    });
}

CameraSuggestions suggest_camera(const ImageMetadata& metadata, std::size_t channels,
                                 std::span<const Curve> curves,
                                 std::span<const CameraTableEntry> table,
                                 std::string_view cfa_element) {
    const KnownCurves known = known_curves(curves);
    CameraSuggestions result;

    // What INSTRUME names, and the sensor it gives.
    const std::optional<std::string> instrument = keyword_text(metadata, "INSTRUME");
    CameraSuggestion sensor{.topic = SuggestionTopic::sensor,
                            .status = SuggestionStatus::unknown,
                            .keywords = {"INSTRUME"},
                            .header_text = instrument.value_or("")};
    // The kind of camera INSTRUME gives, if it gives one.
    std::optional<bool> named_colour;
    std::string named_camera;
    if (!instrument) {
        sensor.text = "The header names no camera (INSTRUME).";
    } else {
        const CameraMatch match = match_camera(*instrument, table, known);
        // The sensors the matches give: (colour, curve), with the cameras.
        std::map<std::pair<bool, std::string>, std::vector<const CameraTableEntry*>> sensors;
        for (const CameraTableEntry* entry : match.cameras) {
            sensors[{entry->colour, entry->sensor}].push_back(entry);
        }
        if (sensors.size() == 1) {
            const CameraTableEntry& entry = *sensors.begin()->second.front();
            const auto& candidates = entry.colour ? known.colour_sensors : known.mono_sensors;
            const std::vector<const Known*> found = matching(candidates, entry.sensor);
            named_colour = entry.colour;
            named_camera =
                sensors.begin()->second.size() == 1 ? table_camera_text(entry) : *instrument;
            sensor.matched_camera = named_camera;
            if (found.size() == 1) {
                sensor.status = SuggestionStatus::suggested;
                sensor.suggestion = found.front()->shown;
                sensor.settings = {
                    {"camera", std::string(entry.colour ? "colour" : "mono")},
                    {entry.colour ? "colour_sensor" : "sensor", found.front()->option}};
                sensor.text = "INSTRUME " + in_quotes(*instrument) + " is the " + named_camera +
                              ", a " + kind_text(entry.colour) + " with the sensor " +
                              found.front()->shown + ".";
            } else {
                sensor.text = "INSTRUME " + in_quotes(*instrument) + " is the " + named_camera +
                              ", a " + kind_text(entry.colour) + " with the sensor " +
                              entry.sensor + ", whose curves the collections do not have.";
            }
        } else if (sensors.size() > 1) {
            sensor.status = SuggestionStatus::ambiguous;
            for (const auto& [key, cameras] : sensors) {
                sensor.candidates.push_back(table_camera_text(*cameras.front()) + " (" +
                                            key.second + ", " + (key.first ? "colour" : "mono") +
                                            ")");
            }
            sensor.text =
                "INSTRUME " + in_quotes(*instrument) +
                " fits cameras of the table with different sensors: " + listed(sensor.candidates) +
                ".";
        } else if (match.colour_sensors.size() == 1) {
            const Known& found = *match.colour_sensors.front();
            named_colour = true;
            named_camera = found.shown;
            sensor.status = SuggestionStatus::suggested;
            sensor.suggestion = found.shown;
            sensor.matched_camera = found.shown;
            sensor.settings = {{"camera", std::string("colour")}, {"colour_sensor", found.option}};
            sensor.text =
                "INSTRUME " + in_quotes(*instrument) +
                " names a colour camera whose curves the collections have: " + found.shown + ".";
        } else if (match.colour_sensors.size() > 1) {
            sensor.status = SuggestionStatus::ambiguous;
            for (const Known* found : match.colour_sensors) {
                sensor.candidates.push_back(found->shown);
            }
            sensor.text = "INSTRUME " + in_quotes(*instrument) +
                          " fits several colour sensors: " + listed(sensor.candidates) + ".";
        } else {
            sensor.text = "INSTRUME " + in_quotes(*instrument) +
                          " names a camera that neither the camera table nor the collections "
                          "know.";
        }
    }

    // The kind of camera.
    const std::optional<Mosaic> mosaic = mosaic_of(metadata, cfa_element);
    const std::array<std::optional<std::string>, 3> channel_filters{
        keyword_text(metadata, channel_filter_keywords[0]),
        keyword_text(metadata, channel_filter_keywords[1]),
        keyword_text(metadata, channel_filter_keywords[2])};
    const bool any_channel_filter =
        std::any_of(channel_filters.begin(), channel_filters.end(),
                    [](const std::optional<std::string>& text) { return text.has_value(); });
    std::optional<bool> colour;
    {
        CameraSuggestion kind{.topic = SuggestionTopic::camera_kind};
        const std::string mosaic_text =
            mosaic ? (mosaic->pattern.empty() ? std::string("the debayer recorded in HISTORY")
                                              : mosaic->keyword + " " + mosaic->pattern)
                   : std::string();
        if (mosaic && named_colour == false) {
            kind.status = SuggestionStatus::ambiguous;
            kind.keywords = {mosaic->keyword, "INSTRUME"};
            kind.header_text = mosaic->pattern;
            kind.candidates = {"colour camera (" + mosaic_text + ")",
                               "mono camera (" + named_camera + ")"};
            kind.text = mosaic_text + " says colour camera, but INSTRUME names the " +
                        named_camera + ", a mono camera; the kind of camera is not suggested.";
            // Neither answer is suggested, and nor is the sensor of one of them.
            sensor.status = SuggestionStatus::ambiguous;
            sensor.settings.clear();
            sensor.suggestion.clear();
            sensor.candidates = kind.candidates;
            sensor.text += " The mosaic pattern contradicts it, so the sensor is not suggested.";
            result.findings.push_back(std::move(kind));
        } else if (mosaic) {
            colour = true;
            kind.certain = true;
            kind.keywords = {mosaic->keyword};
            kind.header_text = mosaic->pattern;
            kind.suggestion = "colour camera";
            kind.settings = {{"camera", std::string("colour")}};
            kind.text = (mosaic->pattern.empty() ? std::string("Starbench's debayer, recorded "
                                                               "in HISTORY,")
                                                 : "The mosaic pattern " + mosaic_text) +
                        " says: a colour camera.";
            result.findings.push_back(std::move(kind));
        } else if (named_colour) {
            colour = *named_colour;
            kind.keywords = {"INSTRUME"};
            kind.header_text = *instrument;
            kind.suggestion = kind_text(*colour);
            kind.settings = {{"camera", std::string(*colour ? "colour" : "mono")}};
            kind.text = "INSTRUME names the " + named_camera + ", a " + kind_text(*colour) + ".";
            result.findings.push_back(std::move(kind));
        } else if (any_channel_filter && channels == 3) {
            colour = false;
            kind.keywords = {"FILTER_R", "FILTER_G", "FILTER_B"};
            kind.suggestion = kind_text(false);
            kind.settings = {{"camera", std::string("mono")}};
            kind.text = "The filters of the channels (FILTER_R, FILTER_G, FILTER_B) say: the "
                        "channels were taken one by one, with a mono camera.";
            result.findings.push_back(std::move(kind));
        }
    }
    result.findings.push_back(std::move(sensor));

    // The filter in front of a colour camera.
    const std::optional<std::string> filter = keyword_text(metadata, "FILTER");
    if (filter && colour == true) {
        CameraSuggestion front{.topic = SuggestionTopic::front_filter,
                               .status = SuggestionStatus::unknown,
                               .keywords = {"FILTER"},
                               .header_text = *filter};
        const std::string key = normalised_camera_name(*filter);
        const std::vector<const Known*> found = matching(known.front_filters, *filter);
        if (key == "none" || key == "nofilter") {
            front.status = SuggestionStatus::suggested;
            front.suggestion = "none";
            front.settings = {{"front_filter", std::string(detail::no_filter)}};
            front.text = "FILTER " + in_quotes(*filter) + ": no filter in front of the camera.";
        } else if (found.size() == 1) {
            front.status = SuggestionStatus::suggested;
            front.suggestion = found.front()->shown;
            front.settings = {{"front_filter", found.front()->option}};
            front.text =
                "FILTER " + in_quotes(*filter) + " is the filter " + found.front()->shown + ".";
        } else if (found.size() > 1) {
            front.status = SuggestionStatus::ambiguous;
            for (const Known* item : found) {
                front.candidates.push_back(item->shown);
            }
            front.text = "FILTER " + in_quotes(*filter) +
                         " fits several filters: " + listed(front.candidates) + ".";
        } else {
            front.text = "FILTER " + in_quotes(*filter) +
                         " names no filter for the whole camera that the collections know.";
        }
        result.findings.push_back(std::move(front));
    }

    // The filters of a mono camera's channels.
    if (colour != true && channels == 3 && any_channel_filter) {
        CameraSuggestion each{.topic = SuggestionTopic::channel_filters,
                              .status = SuggestionStatus::unusable,
                              .keywords = {"FILTER_R", "FILTER_G", "FILTER_B"}};
        std::vector<std::string> names;
        for (const auto& text : channel_filters) {
            names.push_back(text.value_or("-"));
        }
        each.header_text = listed(names);
        const bool all = std::all_of(channel_filters.begin(), channel_filters.end(),
                                     [](const auto& text) { return text.has_value(); });
        std::array<std::optional<std::pair<std::string, double>>, 3> lines;
        std::size_t narrowband = 0;
        for (std::size_t c = 0; c < 3 && all; ++c) {
            if (const auto recognised = recognise_channel_filter(*channel_filters[c])) {
                lines[c] = narrowband_line(*recognised);
            }
            if (lines[c]) {
                ++narrowband;
            }
        }
        constexpr std::array<std::string_view, 3> colours{"red", "green", "blue"};
        if (!all) {
            each.text =
                "The header records the filters of some channels only (" + each.header_text + ").";
        } else if (narrowband == 3 &&
                   (lines[0]->first == lines[1]->first || lines[1]->first == lines[2]->first ||
                    lines[0]->first == lines[2]->first)) {
            each.text = "The filters of the channels, " + each.header_text +
                        ", give two channels the same line, which the calibration cannot tell "
                        "apart.";
        } else if (narrowband == 3) {
            each.status = SuggestionStatus::suggested;
            each.settings = {{"filters", std::string("narrowband")}};
            std::vector<std::string> shown;
            for (std::size_t c = 0; c < 3; ++c) {
                each.settings.emplace_back(std::string(colours[c]) + "_centre", lines[c]->second);
                shown.push_back(lines[c]->first + " " +
                                detail::shortest_real_text(lines[c]->second) + " nm");
            }
            each.suggestion = listed(shown);
            each.text = "The filters of the channels, " + each.header_text +
                        ", are narrowband lines: " + each.suggestion +
                        " (the widths are not recorded).";
        } else if (narrowband > 0) {
            each.text = "The filters of the channels, " + each.header_text +
                        ", mix narrowband lines and other filters, which the calibration does "
                        "not describe together.";
        } else {
            std::vector<std::string> shown;
            std::vector<std::string> unclear;
            std::vector<std::pair<std::string, ParameterValue>> settings{
                {"filters", std::string("curves")}};
            for (std::size_t c = 0; c < 3; ++c) {
                std::vector<const Known*> found;
                for (const Known* item : matching(known.channel_filters, *channel_filters[c])) {
                    if (names_colour(item->channel, colours[c])) {
                        found.push_back(item);
                    }
                }
                if (found.size() == 1) {
                    shown.push_back(found.front()->shown);
                    settings.emplace_back(std::string(colours[c]) + "_filter",
                                          found.front()->option);
                } else {
                    unclear.push_back(
                        in_quotes(*channel_filters[c]) + " (" + std::string(colours[c]) +
                        (found.empty()
                             ? ", not known"
                             : ", " +
                                   detail::integer_text(static_cast<std::int64_t>(found.size())) +
                                   " filters of that name") +
                        ")");
                    for (const Known* item : found) {
                        each.candidates.push_back(item->shown);
                    }
                }
            }
            if (unclear.empty()) {
                each.status = SuggestionStatus::suggested;
                each.settings = std::move(settings);
                each.suggestion = listed(shown);
                each.text = "The filters of the channels, " + each.header_text + ", are " +
                            each.suggestion + ".";
            } else {
                each.status = each.candidates.empty() ? SuggestionStatus::unknown
                                                      : SuggestionStatus::ambiguous;
                each.text = "The filters of the channels are not clear: " + listed(unclear) + ".";
            }
        }
        result.findings.push_back(std::move(each));
    } else if (filter && colour == false && channels == 3) {
        result.findings.push_back(CameraSuggestion{
            .topic = SuggestionTopic::channel_filters,
            .status = SuggestionStatus::unusable,
            .keywords = {"FILTER"},
            .header_text = *filter,
            .text = "FILTER " + in_quotes(*filter) +
                    " names one filter for an image of three channels from a mono camera; the "
                    "filters of its channels are not recorded."});
    }

    std::stable_sort(result.findings.begin(), result.findings.end(),
                     [](const CameraSuggestion& a, const CameraSuggestion& b) {
                         return static_cast<int>(a.topic) < static_cast<int>(b.topic);
                     });
    return result;
}

CameraSuggestions suggest_camera(const ImageMetadata& metadata, std::size_t channels,
                                 std::string_view cfa_element) {
    const std::vector<Curve> curves = available_curves();
    std::vector<std::string> problems;
    const std::vector<CameraTableEntry> table = camera_table(&problems);
    CameraSuggestions result = suggest_camera(metadata, channels, curves, table, cfa_element);
    result.table_problems = std::move(problems);
    return result;
}

std::vector<std::string> take_camera_suggestions(ParameterSet& parameters,
                                                 const CameraSuggestions& suggestions,
                                                 bool certain_only) {
    const std::string& process = parameters.declaration().identifier;
    const bool calibration =
        process == colour_calibration_identifier || process == flux_calibration_identifier;
    const bool dual_band = process == dual_band_identifier;
    std::vector<std::string> taken;
    const bool duo = process == duo_narrowband_identifier;
    if (!calibration && !dual_band && !duo) {
        return taken;
    }
    const auto set = [&](const std::string& identifier, const ParameterValue& value) {
        if (parameters.declaration().find_parameter(identifier) == nullptr) {
            return false;
        }
        try {
            ParameterSet changed = parameters;
            changed.set(identifier, value);
            parameters = std::move(changed);
        } catch (const ParameterError&) {
            return false;
        }
        if (std::find(taken.begin(), taken.end(), identifier) == taken.end()) {
            taken.push_back(identifier);
        }
        return true;
    };
    for (const CameraSuggestion& finding : suggestions.findings) {
        if (finding.settings.empty() || (certain_only && !finding.certain)) {
            continue;
        }
        if (duo) {
            for (const auto& [identifier, value] : finding.settings) {
                if (identifier == "colour_sensor" || identifier == "front_filter") {
                    set(identifier, value);
                }
            }
            continue;
        }
        if (dual_band) {
            // A colour camera only: its kind, its sensor, and the filter in front as the
            // dual-band filter's curve.
            for (const auto& [identifier, value] : finding.settings) {
                if (identifier == "camera" || identifier == "colour_sensor") {
                    set(identifier, value);
                } else if (identifier == "front_filter") {
                    const auto* option = std::get_if<std::string>(&value);
                    if (option != nullptr && *option != detail::no_filter &&
                        set("filter_curve", value)) {
                        set("matrix", std::string("filter_curve"));
                    }
                }
            }
            continue;
        }
        // All settings of a finding, or none of them.
        ParameterSet before = parameters;
        const std::vector<std::string> taken_before = taken;
        bool all = true;
        for (const auto& [identifier, value] : finding.settings) {
            all = set(identifier, value) && all;
        }
        if (!all) {
            parameters = std::move(before);
            taken = taken_before;
        }
    }
    return taken;
}

} // namespace starbench
