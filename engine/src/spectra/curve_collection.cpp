// SPDX-License-Identifier: GPL-3.0-or-later

// The collections of camera and filter curves that come with Starbench
// (starbench/spectral_curves.h): the reader of their JSON format, written from the format's
// schema and documentation (data/curves/siril-spcc-database/spcc-database-schema.json and
// UPSTREAM-README.md), the folder an installation or the source tree holds them in, and the
// curves, read once for each folder.

#include <starbench/spectral_curves.h>

#include "external/json.h"
#include "spcc_database.h"
#include "spectra_folders_config.h"
#include "test_environment.h"
#include "text/number_text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace starbench {

namespace {

using detail::JsonValue;

constexpr std::array<CurveCollection, 2> collections{{
    {.folder = "siril-spcc-database", .name = "Siril SPCC database", .prefix = "spcc"},
    {.folder = "starbench", .name = "Starbench curve collection", .prefix = "starbench"},
}};

constexpr std::size_t longest_identifier = 64;

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.generic_u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path path_of(std::string_view utf8) {
    return {std::u8string(utf8.begin(), utf8.end())};
}

std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

std::string trimmed(std::string_view text) {
    const auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && space(text.back())) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

/// One line: line breaks and tabs become spaces.
std::string one_line(std::string_view text) {
    std::string result = trimmed(text);
    std::replace_if(
        result.begin(), result.end(), [](char c) { return c == '\r' || c == '\n' || c == '\t'; },
        ' ');
    return result;
}

/// Text in the form of an identifier: lower case, runs of other characters than a-z, 0-9, '-'
/// and '.' as one '_', none at the ends.
std::string slug(std::string_view text) {
    std::string result;
    for (const char raw : text) {
        const auto c = static_cast<char>(std::tolower(static_cast<unsigned char>(raw)));
        const bool allowed =
            (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (allowed) {
            result += c;
        } else if (!result.empty() && result.back() != '_') {
            result += '_';
        }
    }
    while (!result.empty() && result.back() == '_') {
        result.pop_back();
    }
    return result;
}

std::string number_text(double value) { return detail::shortest_real_text(value); }

std::string count_text(std::size_t value) {
    return detail::integer_text(static_cast<std::int64_t>(value));
}

std::string read_whole_file(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::in | std::ios::binary);
    if (!stream) {
        throw CurveError("cannot be opened");
    }
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        throw CurveError("cannot be read");
    }
    return text;
}

// --- The format -------------------------------------------------------------------------------

struct TypeName {
    std::string_view name;
    CollectionCurveType type;
};

constexpr std::array<TypeName, 6> type_names{{
    {"MONO_SENSOR", CollectionCurveType::mono_sensor},
    {"OSC_SENSOR", CollectionCurveType::colour_sensor},
    {"MONO_FILTER", CollectionCurveType::mono_filter},
    {"OSC_FILTER", CollectionCurveType::camera_filter},
    {"OSC_LPF", CollectionCurveType::built_in_filter},
    {"WB_REF", CollectionCurveType::white_reference},
}};

CurveKind kind_of(CollectionCurveType type) {
    switch (type) {
    case CollectionCurveType::mono_sensor:
        return CurveKind::sensor;
    case CollectionCurveType::white_reference:
        return CurveKind::white_reference;
    default:
        return CurveKind::filter;
    }
}

/// Nanometres per unit of a "units" text; nothing for an unknown one. The schema names "nm",
/// "micrometer", "angstrom" and "m"; its documentation writes "angstroms" and "micrometres".
std::optional<double> nanometres_per(std::string_view units) {
    const std::string unit = lower(trimmed(units));
    if (unit == "nm" || unit == "nanometre" || unit == "nanometres" || unit == "nanometer" ||
        unit == "nanometers") {
        return 1.0;
    }
    if (unit == "micrometer" || unit == "micrometers" || unit == "micrometre" ||
        unit == "micrometres" || unit == "um" || unit == "\xC2\xB5m" || unit == "micron" ||
        unit == "microns") {
        return 1000.0;
    }
    if (unit == "angstrom" || unit == "angstroms" || unit == "a" || unit == "\xC3\x85") {
        return 0.1;
    }
    if (unit == "m" || unit == "metre" || unit == "metres" || unit == "meter" || unit == "meters") {
        return 1e9;
    }
    return std::nullopt;
}

/// The channel in words: "RED" "red", "LUM" "luminance", "BLUE GREEN" "blue and green".
std::string channel_words(std::string_view channel) {
    std::string words;
    std::string token;
    const auto flush = [&] {
        if (token.empty()) {
            return;
        }
        const std::string upper = token;
        std::string word = lower(token);
        if (upper == "LUM" || upper == "L") {
            word = "luminance";
        } else if (upper == "UV") {
            word = "ultraviolet";
        } else if (upper == "IR") {
            word = "infrared";
        } else if (upper == "INVIS") {
            word = "invisible";
        } else if (upper == "R") {
            word = "red";
        } else if (upper == "G") {
            word = "green";
        } else if (upper == "B") {
            word = "blue";
        }
        if (!words.empty()) {
            words += " and ";
        }
        words += word;
        token.clear();
    };
    for (const char raw : channel) {
        const auto c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw)));
        if (c == ' ' || c == '_' || c == ',' || c == '/' || c == '+') {
            flush();
        } else {
            token += c;
        }
    }
    flush();
    return words;
}

/// Reads one object of a file; throws CurveError with what is wrong (without the file).
class EntryReader {
  public:
    EntryReader(const JsonValue& object, std::string where)
        : object_(object), where_(std::move(where)) {}

    [[noreturn]] void fail(const std::string& problem) const {
        throw CurveError(where_ + ": " + problem);
    }

    const JsonValue& member(std::string_view name) const {
        const JsonValue* value = object_.member(name);
        if (value == nullptr) {
            fail("the member \"" + std::string(name) + "\" is missing");
        }
        return *value;
    }

    [[nodiscard]] std::optional<std::string> optional_string(std::string_view name) const {
        const JsonValue* value = object_.member(name);
        if (value == nullptr || std::holds_alternative<std::nullptr_t>(value->value())) {
            return std::nullopt;
        }
        if (value->string() == nullptr) {
            fail("\"" + std::string(name) + "\" is not a text");
        }
        return *value->string();
    }

    [[nodiscard]] std::string string(std::string_view name) const {
        const JsonValue& value = member(name);
        if (value.string() == nullptr) {
            fail("\"" + std::string(name) + "\" is not a text");
        }
        return *value.string();
    }

    [[nodiscard]] double number(const JsonValue& value, const std::string& name) const {
        const std::optional<double> number = value.number();
        if (!number || !std::isfinite(*number)) {
            fail("\"" + name + "\" is not a number");
        }
        return *number;
    }

    [[nodiscard]] std::vector<double> numbers(const JsonValue& parent,
                                              const std::string& name) const {
        const JsonValue* list = parent.member("value");
        if (list == nullptr) {
            fail("\"" + name + "\" has no member \"value\"");
        }
        const JsonValue::Array* array = list->array();
        if (array == nullptr) {
            fail("\"" + name + ".value\" is not a list");
        }
        std::vector<double> result;
        result.reserve(array->size());
        for (std::size_t i = 0; i < array->size(); ++i) {
            const std::optional<double> value = (*array)[i].number();
            if (!value || !std::isfinite(*value)) {
                fail("item " + count_text(i + 1) + " of \"" + name + ".value\" is not a number");
            }
            result.push_back(*value);
        }
        return result;
    }

    [[nodiscard]] const std::string& where() const noexcept { return where_; }

  private:
    const JsonValue& object_;
    std::string where_;
};

/// A curve of a file before it gets its identifier.
struct ReadCurve {
    CurveInfo info;
    std::vector<CurvePoint> points;
    /// For the identifier: the channel of a colour sensor, or the name.
    std::string distinction;
};

ReadCurve read_entry(const JsonValue& object, std::size_t index, std::size_t count,
                     std::string_view file, const CurveCollection& collection) {
    std::string where = "curve " + count_text(index + 1);
    if (const JsonValue* name = object.member("name"); name != nullptr && name->string()) {
        where += " (" + one_line(*name->string()) + ")";
    }
    if (object.object() == nullptr) {
        throw CurveError(where + ": it is not a JSON object");
    }
    if (count == 1) {
        where.clear();
    }
    const EntryReader entry(object, where.empty() ? std::string("the curve") : where);

    // The type, and with it the kind.
    const std::string type_text = entry.string("type");
    const auto type_name =
        std::find_if(type_names.begin(), type_names.end(),
                     [&](const TypeName& known) { return known.name == trimmed(type_text); });
    if (type_name == type_names.end()) {
        entry.fail("the type \"" + type_text +
                   "\" is none of MONO_SENSOR, OSC_SENSOR, MONO_FILTER, OSC_FILTER, OSC_LPF and "
                   "WB_REF");
    }
    const CollectionCurveType type = type_name->type;
    const CurveKind kind = kind_of(type);

    CollectionEntry described;
    described.collection = std::string(collection.name);
    described.file = std::string(file);
    described.type = type;
    const std::string name = one_line(entry.string("name"));
    if (name.empty()) {
        entry.fail("the name is empty");
    }
    described.model = one_line(entry.string("model"));
    if (described.model.empty()) {
        described.model = name;
    }
    described.maker = one_line(entry.string("manufacturer"));
    if (described.maker.empty() || lower(described.maker) == "n/a") {
        described.maker = "Generic";
    }
    described.data_source = one_line(entry.string("dataSource"));
    described.comment = one_line(entry.optional_string("comment").value_or(""));
    const double quality = entry.number(entry.member("dataQualityMarker"), "dataQualityMarker");
    if (quality != std::floor(quality) || quality < 1.0 || quality > 5.0) {
        entry.fail("the dataQualityMarker " + number_text(quality) + " is not 1, 2, 3, 4 or 5");
    }
    described.quality = static_cast<int>(quality);
    const double version = entry.number(entry.member("version"), "version");
    if (version < 1.0) {
        entry.fail("the version " + number_text(version) + " is below 1");
    }
    const std::optional<std::string> channel = entry.optional_string("channel");
    if (channel) {
        described.channel = channel_words(*channel);
    }
    if (type == CollectionCurveType::colour_sensor && described.channel != "red" &&
        described.channel != "green" && described.channel != "blue") {
        entry.fail(channel ? "the channel \"" + *channel +
                                 "\" of a colour sensor is not RED, GREEN or BLUE"
                           : "a colour sensor's curve has no channel (RED, GREEN or BLUE)");
    }
    if (type == CollectionCurveType::mono_filter && described.channel.empty()) {
        entry.fail("a mono filter's curve has no channel");
    }

    // The points.
    const JsonValue& wavelength = entry.member("wavelength");
    const JsonValue& values = entry.member("values");
    if (wavelength.object() == nullptr) {
        entry.fail("\"wavelength\" is not an object");
    }
    if (values.object() == nullptr) {
        entry.fail("\"values\" is not an object");
    }
    const JsonValue* units_value = wavelength.member("units");
    if (units_value == nullptr || units_value->string() == nullptr) {
        entry.fail("\"wavelength\" has no text \"units\"");
    }
    const std::optional<double> unit = nanometres_per(*units_value->string());
    if (!unit) {
        entry.fail("the unit of wavelength \"" + *units_value->string() +
                   "\" is none of nm, micrometer, angstrom and m");
    }
    const std::vector<double> lengths = entry.numbers(wavelength, "wavelength");
    std::vector<double> amounts = entry.numbers(values, "values");
    if (lengths.size() != amounts.size()) {
        entry.fail("it has " + count_text(lengths.size()) + " wavelengths but " +
                   count_text(amounts.size()) + " values");
    }
    if (lengths.size() < 2) {
        entry.fail("it has fewer than two points");
    }
    const JsonValue* range_value = values.member("range");
    if (range_value == nullptr) {
        entry.fail("\"values\" has no \"range\"");
    }
    const double range = entry.number(*range_value, "values.range");

    std::vector<std::string> notes;
    for (const double value : amounts) {
        if (value < 0.0) {
            entry.fail("the value " + number_text(value) + " is below 0");
        }
    }
    if (kind != CurveKind::white_reference) {
        if (!(range > 0.0)) {
            entry.fail("the range " + number_text(range) + " is not above 0");
        }
        const double largest = *std::max_element(amounts.begin(), amounts.end());
        double scale = range;
        if (range == 1.0 && largest > 1.5 && largest <= 101.0) {
            scale = 100.0;
            notes.push_back("The file gives the range 1, but its values reach " +
                            number_text(largest) + ": they are read as percent.");
        } else if (range == 100.0 && largest <= 1.0) {
            scale = 1.0;
            notes.push_back("The file gives the range 100, but no value is above 1: they are "
                            "read as fractions.");
        }
        bool capped = false;
        for (double& value : amounts) {
            value /= scale;
            if (value > 1.01) {
                entry.fail("the value " + number_text(value * scale) + " is above the range " +
                           number_text(scale));
            }
            if (value > 1.0) {
                value = 1.0;
                capped = true;
            }
        }
        if (capped) {
            notes.push_back("Values up to 1 % above the range are taken as 1.");
        }
    }

    std::vector<CurvePoint> points;
    points.reserve(lengths.size());
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        const double nanometres = lengths[i] * *unit;
        if (!(nanometres >= shortest_curve_wavelength && nanometres <= longest_curve_wavelength)) {
            entry.fail("the wavelength " + number_text(lengths[i]) + " " + *units_value->string() +
                       " is outside " + number_text(shortest_curve_wavelength) + " to " +
                       number_text(longest_curve_wavelength) + " nm");
        }
        points.push_back({nanometres, amounts[i]});
    }
    const auto by_wavelength = [](const CurvePoint& a, const CurvePoint& b) {
        return a.wavelength < b.wavelength;
    };
    if (!std::is_sorted(points.begin(), points.end(), by_wavelength)) {
        std::stable_sort(points.begin(), points.end(), by_wavelength);
        notes.push_back("Its points are sorted by wavelength.");
    }
    std::vector<CurvePoint> merged;
    merged.reserve(points.size());
    bool averaged = false;
    for (std::size_t i = 0; i < points.size();) {
        std::size_t end = i + 1;
        double sum = points[i].value;
        while (end < points.size() && points[end].wavelength == points[i].wavelength) {
            sum += points[end].value;
            ++end;
        }
        averaged = averaged || end - i > 1;
        merged.push_back({points[i].wavelength, sum / static_cast<double>(end - i)});
        i = end;
    }
    if (averaged) {
        notes.push_back("Values given twice at one wavelength are averaged.");
    }
    if (merged.size() < 2) {
        entry.fail("its points lie at one wavelength");
    }

    ReadCurve read;
    read.info.kind = kind;
    read.info.name = type == CollectionCurveType::colour_sensor
                         ? described.model + " " + described.channel
                         : name;
    // The model often names the maker already.
    const std::string maker_and_model =
        lower(described.model).starts_with(lower(described.maker) + " ")
            ? described.model
            : described.maker + " " + described.model;
    std::string source = "From the " + described.collection + " (" + described.file +
                         "): " + maker_and_model + ", " +
                         std::string(collection_curve_type_text(type));
    if (!described.channel.empty()) {
        source +=
            ", " + described.channel +
            (type == CollectionCurveType::colour_sensor || type == CollectionCurveType::mono_filter
                 ? " channel"
                 : "");
    }
    source += ". Data source: " + described.data_source + ". Quality " +
              count_text(static_cast<std::size_t>(described.quality)) + ": " +
              std::string(curve_quality_text(described.quality)) + ".";
    if (!described.comment.empty()) {
        source += " " + described.comment;
    }
    for (const std::string& note : notes) {
        source += " " + note;
    }
    read.info.source = std::move(source);
    read.distinction = type == CollectionCurveType::colour_sensor ? described.channel : name;
    read.info.collection = std::move(described);
    read.points = std::move(merged);
    return read;
}

// A Starbench mono measurement may also stand in for other models. Keep their stable
// identifiers and camera matching names, but show which measurement they actually use.
void add_mono_proxies(const JsonValue& models, std::vector<Curve>& curves) {
    if (curves.size() != 1 || curves.front().kind() != CurveKind::sensor || !models.array()) {
        throw CurveError("proxyFor requires one mono sensor and a list of model names");
    }
    curves.reserve(1 + models.array()->size());
    const CurveInfo& reference = curves.front().info();
    const auto points = curves.front().points();
    std::set<std::string> taken{reference.identifier};
    for (const JsonValue& item : *models.array()) {
        const std::string model = item.string() ? one_line(*item.string()) : "";
        const std::string key = slug(model);
        CurveInfo info = reference;
        info.identifier = "starbench." + key;
        if (key.empty() || !taken.insert(info.identifier).second) {
            throw CurveError("invalid or duplicate proxyFor model: " + model);
        }
        info.collection->model = model;
        info.name = model + " [approximation from " + reference.name + "]";
        info.source += " Approximation for " + model + ".";
        curves.emplace_back(std::move(info), std::vector<CurvePoint>(points.begin(), points.end()));
    }
}

// --- The folder -------------------------------------------------------------------------------

std::mutex folder_mutex;
std::filesystem::path chosen_folder;

/// The file of the module (program or library) that holds this code, and the program's file.
std::vector<std::filesystem::path> module_files() {
    std::vector<std::filesystem::path> files;
    std::error_code error;
#if defined(_WIN32)
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&module_files), &module) != 0) {
        std::wstring name(32768, L'\0');
        const DWORD size = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
        if (size > 0 && size < name.size()) {
            name.resize(size);
            files.emplace_back(name);
        }
    }
#else
    Dl_info info{};
    if (dladdr(reinterpret_cast<const void*>(&module_files), &info) != 0 &&
        info.dli_fname != nullptr && *info.dli_fname != '\0') {
        const std::filesystem::path file(info.dli_fname);
        if (file.is_absolute()) {
            files.push_back(file);
        }
    }
#if defined(__APPLE__)
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string name(size, '\0');
    if (size > 0 && _NSGetExecutablePath(name.data(), &size) == 0) {
        name.resize(name.find('\0') == std::string::npos ? name.size() : name.find('\0'));
        files.emplace_back(name);
    }
#elif defined(__linux__)
    const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error) {
        files.push_back(program);
    }
#endif
#endif
    for (std::filesystem::path& file : files) {
        const std::filesystem::path canonical = std::filesystem::weakly_canonical(file, error);
        if (!error) {
            file = canonical;
        }
    }
    return files;
}

bool holds_a_collection(const std::filesystem::path& folder) {
    std::error_code error;
    return std::any_of(collections.begin(), collections.end(), [&](const CurveCollection& c) {
        return std::filesystem::is_directory(folder / path_of(c.folder), error);
    });
}

std::filesystem::path search_folder() {
    std::vector<std::filesystem::path> candidates;
    for (const std::filesystem::path& file : module_files()) {
        candidates.push_back(file.parent_path() /
                             path_of(build_config::curve_folder_from_programs));
    }
    if (!build_config::source_curve_folder.empty()) {
        candidates.push_back(path_of(build_config::source_curve_folder));
    }
    if (!build_config::installed_curve_folder.empty()) {
        candidates.push_back(path_of(build_config::installed_curve_folder));
    }
    for (const std::filesystem::path& candidate : candidates) {
        if (holds_a_collection(candidate)) {
            return candidate.lexically_normal();
        }
    }
    return {};
}

// --- The curves, read once --------------------------------------------------------------------

struct Loaded {
    std::vector<Curve> curves;
    std::vector<std::string> problems;
};

std::mutex loaded_mutex;
std::map<std::pair<std::filesystem::path, bool>, std::unique_ptr<const Loaded>> loaded;

/// The files of a collection's folder: *.json below it, other than *schema.json, sorted.
std::vector<std::filesystem::path> collection_files(const std::filesystem::path& folder,
                                                    std::vector<std::string>* problems) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    std::filesystem::recursive_directory_iterator it(folder, error);
    for (const std::filesystem::recursive_directory_iterator end; !error && it != end;
         it.increment(error)) {
        const std::filesystem::path& path = it->path();
        const std::string name = lower(path_text(path.filename()));
        if (name.size() > 5 && name.ends_with(".json") && !name.ends_with("schema.json") &&
            it->is_regular_file(error)) {
            files.push_back(path);
        }
    }
    if (error && problems != nullptr) {
        problems->push_back(path_text(folder) + ": cannot be read: " + error.message());
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace

std::string_view collection_curve_type_text(CollectionCurveType type) {
    switch (type) {
    case CollectionCurveType::mono_sensor:
        return "mono sensor";
    case CollectionCurveType::colour_sensor:
        return "colour sensor";
    case CollectionCurveType::mono_filter:
        return "mono filter";
    case CollectionCurveType::camera_filter:
        return "filter for the whole camera";
    case CollectionCurveType::built_in_filter:
        return "camera's built-in filter";
    case CollectionCurveType::white_reference:
        return "white reference";
    }
    return "curve";
}

std::string_view curve_quality_text(int quality) {
    switch (quality) {
    case 1:
        return "data of unknown provenance";
    case 2:
        return "scanned from a plot published by the maker or another reputable source";
    case 3:
        return "tabulated data of lower resolution from the maker, or academic data of ideal "
               "standard filters";
    case 4:
        return "tabulated data of high resolution (2 nm or finer) from the maker";
    case 5:
        return "calibrated by the user on their own equipment";
    default:
        return "";
    }
}

std::span<const CurveCollection> curve_collections() { return collections; }

static std::filesystem::path collection_folder(bool& custom) {
    {
        const std::lock_guard lock(folder_mutex);
        if (!chosen_folder.empty()) {
            custom = true;
            return chosen_folder;
        }
    }
    // The search does not change while the program runs.
    static const std::filesystem::path found = search_folder();
    return found;
}

std::filesystem::path shipped_curve_folder() {
    bool custom = false;
    return collection_folder(custom);
}

void set_shipped_curve_folder(const std::filesystem::path& folder) {
    const std::lock_guard lock(folder_mutex);
    chosen_folder = folder;
}

std::vector<Curve> read_collection_file(std::string_view text, std::string_view file,
                                        const CurveCollection& collection) {
    const std::string name(file);
    try {
        if (text.starts_with("\xEF\xBB\xBF")) {
            text.remove_prefix(3);
        }
        const std::optional<JsonValue> document = detail::parse_json(text);
        if (!document) {
            throw CurveError("it is not valid JSON");
        }
        std::vector<const JsonValue*> objects;
        if (const JsonValue::Array* array = document->array(); array != nullptr) {
            for (const JsonValue& item : *array) {
                objects.push_back(&item);
            }
        } else if (document->object() != nullptr) {
            objects.push_back(&*document);
        } else {
            throw CurveError("it holds neither a list of curves nor one curve");
        }
        if (objects.empty()) {
            throw CurveError("it holds no curves");
        }

        std::vector<ReadCurve> read;
        for (std::size_t i = 0; i < objects.size(); ++i) {
            read.push_back(read_entry(*objects[i], i, objects.size(), file, collection));
        }

        // Identifiers: the collection's prefix, the file's stem and, for several curves, what
        // tells them apart; unique within the file.
        const std::string stem = slug(path_text(path_of(file).stem()));
        const std::string base =
            std::string(collection.prefix) + "." + (stem.empty() ? std::string("curve") : stem);
        std::set<std::string> taken;
        std::vector<Curve> curves;
        for (ReadCurve& curve : read) {
            std::string identifier = base;
            if (read.size() > 1) {
                const std::string distinction = slug(curve.distinction);
                identifier += "." + (distinction.empty() ? std::string("curve") : distinction);
            }
            identifier.resize(std::min(identifier.size(), longest_identifier));
            std::string unique = identifier;
            for (std::size_t n = 2; taken.contains(unique); ++n) {
                const std::string suffix = "-" + count_text(n);
                unique = identifier.substr(0, longest_identifier - suffix.size()) + suffix;
            }
            taken.insert(unique);
            curve.info.identifier = unique;
            curves.emplace_back(std::move(curve.info), std::move(curve.points));
        }
        if (collection.prefix == "starbench") {
            for (const JsonValue* object : objects) {
                if (const auto* models = object->member("proxyFor")) {
                    add_mono_proxies(*models, curves);
                }
            }
        }
        return curves;
    } catch (const CurveError& error) {
        throw CurveError(name + ": " + error.what());
    }
}

static std::vector<Curve> read_collections(const std::filesystem::path& folder,
                                           std::vector<std::string>* problems, bool basic) {
    // An upgrade into an old installation may leave the previously bundled profiles on disk.
    constexpr std::array<std::string_view, 7> bundled{"osc_filters/Full_spectrum_LPF.json",
                                                      "osc_filters/No_filter.json",
                                                      "osc_filters/UV-IR-Block.json",
                                                      "osc_sensors/Sony_IMX477.json",
                                                      "wb_refs/Std_illum_D50.json",
                                                      "wb_refs/Std_illum_D65.json",
                                                      "wb_refs/Std_illum_E.json"};
    std::set<std::string> taken;
    for (const Curve& curve : builtin_curves()) {
        taken.insert(curve.identifier());
    }
    std::vector<Curve> curves;
    std::error_code error;
    for (const CurveCollection& collection : collections) {
        const std::filesystem::path root = folder / path_of(collection.folder);
        if (!std::filesystem::is_directory(root, error)) {
            continue;
        }
        for (const std::filesystem::path& file : collection_files(root, problems)) {
            const std::string relative = path_text(file.lexically_relative(root));
            if (basic) {
                if (collection.prefix == "spcc" &&
                    std::find(bundled.begin(), bundled.end(), relative) == bundled.end()) {
                    continue;
                }
                // Ignore older per-model files, even if they sort before the shared profile.
                if (collection.prefix == "starbench" && relative != "Sony_IMX455_mono.json") {
                    continue;
                }
            }
            try {
                for (Curve& curve :
                     read_collection_file(read_whole_file(file), relative, collection)) {
                    if (!taken.insert(curve.identifier()).second) {
                        if (problems != nullptr) {
                            problems->push_back(path_text(file) + ": the identifier '" +
                                                curve.identifier() +
                                                "' is taken already; the curve is left out");
                        }
                        continue;
                    }
                    curves.push_back(std::move(curve));
                }
            } catch (const CurveError& problem) {
                if (problems != nullptr) {
                    const std::string what = problem.what();
                    // read_collection_file names the file within the collection; the whole path
                    // says where it lies.
                    problems->push_back(path_text(file) + ": " +
                                        (what.starts_with(relative + ": ")
                                             ? what.substr(relative.size() + 2)
                                             : what));
                }
            }
        }
    }
    return curves;
}

std::vector<Curve> read_curve_collections(const std::filesystem::path& folder,
                                          std::vector<std::string>* problems) {
    return read_collections(folder, problems, false);
}

const std::vector<Curve>& collection_curves(std::vector<std::string>* problems) {
    bool custom = false;
    const auto folder = collection_folder(custom);
    std::string problem;
    static const std::vector<Curve> empty;
    const std::vector<Curve>* extra = &empty;
    if (!custom) {
#ifdef STARBENCH_TEST_CURVES
        if (detail::test_variable_set("STARBENCH_SYNTHETIC_CURVES")) {
            static const auto fixture = read_curve_collections(path_of(STARBENCH_TEST_CURVES));
            extra = &fixture;
        } else
#endif
        {
            extra = &detail::spcc_curves(&problem);
        }
    }
    const auto& downloaded = *extra;
    // Keep both snapshots alive. Existing processes can still refer to the basic collection.
    const std::lock_guard lock(loaded_mutex);
    std::unique_ptr<const Loaded>& slot = loaded[{folder, !downloaded.empty()}];
    if (!slot) {
        auto fresh = std::make_unique<Loaded>();
        if (!folder.empty()) {
            fresh->curves = read_collections(folder, &fresh->problems, !custom);
        }
        if (!downloaded.empty()) {
            std::set<std::string> replaced;
            for (const Curve& curve : downloaded) {
                replaced.insert(curve.identifier());
            }
            std::erase_if(fresh->curves, [&](const Curve& curve) {
                return replaced.contains(curve.identifier());
            });
            fresh->curves.insert(fresh->curves.begin(), downloaded.begin(), downloaded.end());
        } else if (!problem.empty()) {
            fresh->problems.push_back("SPCC: " + problem);
        }
        slot = std::move(fresh);
    }
    if (problems != nullptr) {
        problems->insert(problems->end(), slot->problems.begin(), slot->problems.end());
    }
    return slot->curves;
}

} // namespace starbench
