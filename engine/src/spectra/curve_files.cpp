// SPDX-License-Identifier: GPL-3.0-or-later

// Curve files (starbench/spectral_curves.h): reading the text files users give, and the folder
// of imported curves with its files in Starbench's own format; the list of the available curves
// (built-in, the collections of curve_collection.cpp, imported).

#include <starbench/spcc_database.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_colour.h>

#include "text/number_text.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace starbench {

namespace {

// --- Text -------------------------------------------------------------------------------------

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::string line_number_text(std::size_t line) {
    return detail::integer_text(static_cast<std::int64_t>(line));
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\v' || c == '\f'; }

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (is_space(text.back()) || text.back() == '\r')) {
        text.remove_suffix(1);
    }
    return text;
}

/// The lines of a text without the line ends ("\n" or "\r\n") and without a UTF-8 byte order
/// mark at its start.
std::vector<std::string_view> lines_of(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        lines.push_back(text.substr(0, end));
        if (end == std::string_view::npos) {
            break;
        }
        text.remove_prefix(end + 1);
    }
    return lines;
}

enum class Separator { semicolon, tab, comma, spaces };

/// The separator of a data line (see read_curve_text).
Separator separator_of(std::string_view line) {
    if (line.find(';') != std::string_view::npos) {
        return Separator::semicolon;
    }
    if (line.find('\t') != std::string_view::npos) {
        return Separator::tab;
    }
    if (line.find(',') != std::string_view::npos) {
        // Spaces next to a comma do not count; any other space separates numbers, and then the
        // commas are decimal commas.
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (!is_space(line[i])) {
                continue;
            }
            std::size_t before = i;
            while (before > 0 && is_space(line[before - 1])) {
                --before;
            }
            std::size_t after = i;
            while (after < line.size() && is_space(line[after])) {
                ++after;
            }
            const bool next_to_comma = (before > 0 && line[before - 1] == ',') ||
                                       (after < line.size() && line[after] == ',');
            if (!next_to_comma) {
                return Separator::spaces;
            }
        }
        return Separator::comma;
    }
    return Separator::spaces;
}

std::vector<std::string_view> fields_of(std::string_view line, Separator separator) {
    std::vector<std::string_view> fields;
    if (separator == Separator::spaces) {
        std::size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && is_space(line[i])) {
                ++i;
            }
            const std::size_t start = i;
            while (i < line.size() && !is_space(line[i])) {
                ++i;
            }
            if (i > start) {
                fields.push_back(line.substr(start, i - start));
            }
        }
        return fields;
    }
    const char mark = separator == Separator::semicolon ? ';'
                      : separator == Separator::tab     ? '\t'
                                                        : ',';
    while (true) {
        const std::size_t end = line.find(mark);
        fields.push_back(trimmed(line.substr(0, end)));
        if (end == std::string_view::npos) {
            break;
        }
        line.remove_prefix(end + 1);
    }
    return fields;
}

/// A number of a field; with decimal_comma a single comma (and no point) is a decimal point.
std::optional<double> number_of(std::string_view field, bool decimal_comma) {
    if (decimal_comma && field.find(',') != std::string_view::npos) {
        if (field.find('.') != std::string_view::npos ||
            std::count(field.begin(), field.end(), ',') != 1) {
            return std::nullopt;
        }
        std::string copy(field);
        std::replace(copy.begin(), copy.end(), ',', '.');
        return detail::parse_real(copy);
    }
    return detail::parse_real(field);
}

/// The first field of a line before any separator, for telling a header from data.
std::string_view leading_field(std::string_view line) {
    const std::size_t end = line.find_first_of(";\t ,");
    return line.substr(0, end);
}

/// The words of a header field: runs of letters (bytes from 0x80 count as letters, so that "µm"
/// and "Å" stay whole), in lower case for ASCII letters.
std::vector<std::string> words_of(std::string_view field) {
    std::vector<std::string> words;
    std::string word;
    for (const char c : field) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalpha(byte) != 0 || byte >= 0x80) {
            word += static_cast<char>(std::tolower(byte));
        } else if (!word.empty()) {
            words.push_back(std::move(word));
            word.clear();
        }
    }
    if (!word.empty()) {
        words.push_back(std::move(word));
    }
    return words;
}

/// Nanometres per unit of wavelength named in a header field; nothing if it names none.
std::optional<double> wavelength_unit(std::string_view field) {
    std::optional<double> found;
    for (const std::string& word : words_of(field)) {
        std::optional<double> unit;
        if (word == "nm" || word.starts_with("nanomet")) {
            unit = 1.0;
        } else if (word == "a" || word == "aa" || word == "\xC3\xA5" || word == "\xC3\x85" ||
                   word.starts_with("angstr") || word.starts_with("\xC3\xA5ngstr") ||
                   word.starts_with("\xC3\x85ngstr")) {
            unit = 0.1;
        } else if (word == "um" || word == "\xC2\xB5m" || word == "\xCE\xBCm" ||
                   word.starts_with("micron") || word.starts_with("micromet")) {
            unit = 1000.0;
        }
        if (unit) {
            if (found && *found != *unit) {
                return 0.0;
            }
            found = unit;
        }
    }
    return found;
}

bool names_percent(std::string_view field) {
    if (field.find('%') != std::string_view::npos) {
        return true;
    }
    const std::vector<std::string> words = words_of(field);
    return std::find(words.begin(), words.end(), "percent") != words.end();
}

/// The default identifier of a file: its stem in lower case, other characters replaced.
std::string identifier_from(std::string_view file_name) {
    const std::filesystem::path path{std::u8string(file_name.begin(), file_name.end())};
    const std::u8string stem = path.stem().u8string();
    std::string identifier;
    for (const char8_t c8 : stem) {
        const auto c = static_cast<char>(std::tolower(static_cast<unsigned char>(c8)));
        const bool allowed =
            (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (!allowed && !identifier.empty() && identifier.back() == '_') {
            continue;
        }
        identifier += allowed ? c : '_';
    }
    if (identifier.size() > 64) {
        identifier.resize(64);
    }
    return identifier.empty() ? std::string("curve") : identifier;
}

std::string stem_of(std::string_view file_name) {
    const std::filesystem::path path{std::u8string(file_name.begin(), file_name.end())};
    const std::u8string stem = path.stem().u8string();
    std::string name(stem.begin(), stem.end());
    return name.empty() ? std::string("Curve") : name;
}

std::string file_name_of(std::string_view file_name) {
    const std::filesystem::path path{std::u8string(file_name.begin(), file_name.end())};
    return path_text(path.filename());
}

std::string read_whole_file(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::in | std::ios::binary);
    if (!stream) {
        throw CurveError("cannot open " + path_text(file));
    }
    std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (stream.bad()) {
        throw CurveError("cannot read " + path_text(file));
    }
    return text;
}

// --- The folder -------------------------------------------------------------------------------

std::mutex folder_mutex;
std::filesystem::path chosen_folder;

#if defined(_WIN32)
/// The value of an environment variable; empty if it is not set. The Microsoft runtime marks
/// _wgetenv as unsafe, so the value is copied out with _wdupenv_s; MinGW's import library of
/// msvcrt.dll has no _wdupenv_s, and there _wgetenv is used.
std::filesystem::path environment_folder(const wchar_t* name) {
#if defined(__MINGW32__)
    const wchar_t* found = _wgetenv(name);
    return found != nullptr ? std::filesystem::path(found) : std::filesystem::path();
#else
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, name) != 0 || value == nullptr) {
        return {};
    }
    std::filesystem::path result(value);
    std::free(value);
    return result;
#endif
}
#else
std::filesystem::path environment_folder(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0' ? std::filesystem::path(value)
                                              : std::filesystem::path();
}
#endif

/// The user's data folder of Starbench as Qt's AppDataLocation gives it for the organisation and
/// application "Starbench" (QStandardPaths documentation, Qt 6).
std::filesystem::path default_data_folder() {
#if defined(_WIN32)
    const std::filesystem::path base = environment_folder(L"APPDATA");
    if (base.empty()) {
        return {};
    }
    return base / "Starbench" / "Starbench";
#elif defined(__APPLE__)
    const std::filesystem::path home = environment_folder("HOME");
    if (home.empty()) {
        return {};
    }
    return home / "Library" / "Application Support" / "Starbench" / "Starbench";
#else
    std::filesystem::path base = environment_folder("XDG_DATA_HOME");
    if (base.empty() || !base.is_absolute()) {
        const std::filesystem::path home = environment_folder("HOME");
        if (home.empty()) {
            return {};
        }
        base = home / ".local" / "share";
    }
    return base / "Starbench" / "Starbench";
#endif
}

std::filesystem::path folder_or_default(const std::filesystem::path& folder) {
    if (!folder.empty()) {
        return folder;
    }
    const std::filesystem::path chosen = curve_folder();
    if (chosen.empty()) {
        throw CurveError("there is no folder for imported curves (no home folder is set)");
    }
    return chosen;
}

/// Whether a built-in curve or a curve of the collections has the identifier.
bool is_builtin(std::string_view identifier) {
    const auto same = [&](const Curve& curve) { return curve.identifier() == identifier; };
    const std::vector<Curve>& builtin = builtin_curves();
    const std::vector<Curve>& collected = collection_curves();
    return std::any_of(builtin.begin(), builtin.end(), same) ||
           std::any_of(collected.begin(), collected.end(), same);
}

constexpr std::string_view stored_extension = ".csv";

} // namespace

// --- Reading text -----------------------------------------------------------------------------

Curve read_curve_text(std::string_view text, const CurveImportOptions& options,
                      std::string_view file_name) {
    if (options.column < 2) {
        throw CurveError("the column of the values must be 2 or more (column 1 holds the "
                         "wavelengths)");
    }
    if (options.response && options.kind != CurveKind::filter) {
        throw CurveError("only a curve of the kind filter is the response of a filter or of a "
                         "colour sensor's channel");
    }
    const std::size_t value_index = options.column - 1;
    const std::vector<std::string_view> lines = lines_of(text);

    // The header, if the first line that is neither empty nor a comment does not start with a
    // number, and the data lines.
    std::optional<std::size_t> header_line;
    std::vector<std::size_t> data_lines;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::string_view line = trimmed(lines[i]);
        if (line.empty() || line.front() == '#') {
            continue;
        }
        if (!header_line && data_lines.empty()) {
            if (!number_of(leading_field(line), false)) {
                header_line = i;
                continue;
            }
        }
        data_lines.push_back(i);
    }
    if (data_lines.empty()) {
        throw CurveError(file_name_of(file_name) + " has no lines of numbers");
    }
    const Separator separator = separator_of(trimmed(lines[data_lines.front()]));
    const bool decimal_comma = separator != Separator::comma;

    struct Read {
        double wavelength = 0.0;
        double value = 0.0;
        std::size_t line = 0;
    };
    std::vector<Read> points;
    for (const std::size_t i : data_lines) {
        const std::size_t line_number = i + 1;
        const std::vector<std::string_view> fields = fields_of(trimmed(lines[i]), separator);
        if (fields.size() <= value_index) {
            throw CurveError(detail::integer_text(static_cast<std::int64_t>(fields.size())) +
                                 (fields.size() == 1 ? " column" : " columns") +
                                 ", but the values are in column " +
                                 detail::integer_text(static_cast<std::int64_t>(options.column)),
                             line_number);
        }
        const auto read = [&](std::size_t index) {
            const std::optional<double> value = number_of(fields[index], decimal_comma);
            if (!value) {
                throw CurveError("'" + std::string(fields[index]) + "' in column " +
                                     detail::integer_text(static_cast<std::int64_t>(index + 1)) +
                                     " is not a number",
                                 line_number);
            }
            return *value;
        };
        points.push_back({read(0), read(value_index), line_number});
    }

    // Units: from the header, otherwise from the numbers.
    std::optional<double> nanometres_per_unit;
    bool percent = false;
    if (header_line) {
        // The header may have its columns separated by another mark than the numbers: that mark
        // counts where it gives as many columns as the numbers have. Spaces do not count, since
        // they stand in a title too.
        const std::string_view header_text = trimmed(lines[*header_line]);
        const auto has = [header_text](char mark) {
            return header_text.find(mark) != std::string_view::npos;
        };
        const Separator own = has(';')    ? Separator::semicolon
                              : has('\t') ? Separator::tab
                              : has(',')  ? Separator::comma
                                          : Separator::spaces;
        std::vector<std::string_view> header = fields_of(header_text, separator);
        if (own != separator && own != Separator::spaces) {
            std::vector<std::string_view> marked = fields_of(header_text, own);
            if (marked.size() == fields_of(trimmed(lines[data_lines.front()]), separator).size()) {
                header = std::move(marked);
            }
        }
        if (header.size() > value_index) {
            nanometres_per_unit = wavelength_unit(header[0]);
            if (nanometres_per_unit && *nanometres_per_unit == 0.0) {
                throw CurveError("the header names more than one unit of wavelength",
                                 *header_line + 1);
            }
            percent = names_percent(header[value_index]);
        }
    }
    if (!nanometres_per_unit) {
        double shortest = points.front().wavelength;
        double longest = points.front().wavelength;
        for (const Read& point : points) {
            shortest = std::min(shortest, point.wavelength);
            longest = std::max(longest, point.wavelength);
        }
        nanometres_per_unit = longest <= 5.0 ? 1000.0 : shortest >= 1500.0 ? 0.1 : 1.0;
    }
    const bool fractions = options.kind != CurveKind::white_reference;
    if (fractions && !percent) {
        percent = std::any_of(points.begin(), points.end(),
                              [](const Read& point) { return point.value > 1.0; });
    }

    std::vector<CurvePoint> curve_points;
    for (std::size_t k = 0; k < points.size(); ++k) {
        const Read& point = points[k];
        const double wavelength = point.wavelength * *nanometres_per_unit;
        const double value = percent ? point.value / 100.0 : point.value;
        if (!(wavelength >= shortest_curve_wavelength && wavelength <= longest_curve_wavelength)) {
            throw CurveError("the wavelength " + detail::shortest_real_text(wavelength) +
                                 " nm is outside " +
                                 detail::shortest_real_text(shortest_curve_wavelength) + " to " +
                                 detail::shortest_real_text(longest_curve_wavelength) + " nm",
                             point.line);
        }
        if (k > 0 && wavelength < curve_points.back().wavelength) {
            throw CurveError("the wavelength comes after the larger one of line " +
                                 line_number_text(points[k - 1].line) + "; wavelengths must rise",
                             point.line);
        }
        if (k > 1 && wavelength == curve_points[k - 2].wavelength) {
            throw CurveError("the third point at the same wavelength", point.line);
        }
        if (value < 0.0) {
            throw CurveError("the value " + detail::shortest_real_text(point.value) + " is below 0",
                             point.line);
        }
        if (fractions && value > 1.0) {
            throw CurveError("the value " + detail::shortest_real_text(point.value) +
                                 " is above 100 %",
                             point.line);
        }
        curve_points.push_back({wavelength, value});
    }

    CurveInfo info;
    info.kind = options.kind;
    info.response = options.response;
    info.identifier = options.identifier.empty() ? identifier_from(file_name) : options.identifier;
    info.name = options.name.empty() ? stem_of(file_name) : options.name;
    info.source =
        options.source.empty() ? "Imported from " + file_name_of(file_name) : options.source;
    return Curve(std::move(info), std::move(curve_points));
}

Curve read_curve_file(const std::filesystem::path& file, const CurveImportOptions& options) {
    return read_curve_text(read_whole_file(file), options, path_text(file));
}

// --- Stored curves ----------------------------------------------------------------------------

std::string curve_text(const Curve& curve) {
    if (curve.empty()) {
        throw CurveError("an empty curve cannot be written");
    }
    const auto one_line = [](std::string text) {
        std::replace(text.begin(), text.end(), '\n', ' ');
        std::replace(text.begin(), text.end(), '\r', ' ');
        return text;
    };
    std::string text = "# Starbench curve\n";
    text += "# identifier: " + curve.identifier() + "\n";
    text += "# name: " + one_line(curve.name()) + "\n";
    text += "# kind: " + std::string(curve_kind_identifier(curve.kind())) + "\n";
    // The line that says whose response it is; earlier versions skip it.
    const std::optional<CurveResponse> response =
        colour_sensor_channel(curve) ? CurveResponse::colour_sensor : curve.info().response;
    if (response) {
        text += "# response: " + std::string(curve_response_identifier(*response)) + "\n";
    }
    text += "# source: " + one_line(curve.source()) + "\n";
    text += "wavelength_nm,value\n";
    for (const CurvePoint& point : curve.points()) {
        text += detail::shortest_real_text(point.wavelength) + "," +
                detail::shortest_real_text(point.value) + "\n";
    }
    return text;
}

Curve read_stored_curve(std::string_view text, std::string_view file_name) {
    CurveImportOptions options;
    bool has_kind = false;
    for (std::string_view line : lines_of(text)) {
        line = trimmed(line);
        if (line.empty()) {
            continue;
        }
        if (line.front() != '#') {
            break;
        }
        line.remove_prefix(1);
        line = trimmed(line);
        const std::size_t colon = line.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string_view key = trimmed(line.substr(0, colon));
        const std::string_view value = trimmed(line.substr(colon + 1));
        if (key == "identifier") {
            options.identifier = value;
        } else if (key == "name") {
            options.name = value;
        } else if (key == "source") {
            options.source = value;
        } else if (key == "kind") {
            const std::optional<CurveKind> kind = curve_kind_from_identifier(value);
            if (!kind) {
                throw CurveError(file_name_of(file_name) + ": unknown kind '" + std::string(value) +
                                 "'");
            }
            options.kind = *kind;
            has_kind = true;
        } else if (key == "response") {
            options.response = curve_response_from_identifier(value);
        }
    }
    if (options.kind != CurveKind::filter) {
        options.response.reset();
    }
    if (!has_kind || options.identifier.empty()) {
        throw CurveError(file_name_of(file_name) +
                         " is not a stored curve (it has no identifier or kind)");
    }
    return read_curve_text(text, options, file_name);
}

// --- The folder -------------------------------------------------------------------------------

std::filesystem::path temperature_table_file() {
    const auto data = default_data_folder();
    return data.empty() ? data : data / "star-colour" / "bp-rp.csv";
}

std::filesystem::path spcc_database_file() {
    const auto data = default_data_folder();
    return data.empty() ? data : data / "spcc" / (std::string(spcc_revision) + ".tar.gz");
}

std::filesystem::path curve_folder() {
    {
        const std::lock_guard lock(folder_mutex);
        if (!chosen_folder.empty()) {
            return chosen_folder;
        }
    }
    const std::filesystem::path data = default_data_folder();
    return data.empty() ? data : data / "curves";
}

void set_curve_folder(const std::filesystem::path& folder) {
    const std::lock_guard lock(folder_mutex);
    chosen_folder = folder;
}

Curve import_curve_file(const std::filesystem::path& file, const CurveImportOptions& options,
                        bool replace, const std::filesystem::path& folder) {
    Curve curve = read_curve_file(file, options);
    if (is_builtin(curve.identifier())) {
        throw CurveError("'" + curve.identifier() +
                         "' is the identifier of a curve that comes with Starbench; choose "
                         "another");
    }
    const std::filesystem::path target_folder = folder_or_default(folder);
    const std::filesystem::path target =
        target_folder / (curve.identifier() + std::string(stored_extension));
    std::error_code error;
    if (!replace && std::filesystem::exists(target, error)) {
        throw CurveError("a curve '" + curve.identifier() +
                         "' is imported already; replace it or choose another identifier");
    }
    std::filesystem::create_directories(target_folder, error);
    if (error) {
        throw CurveError("cannot create the folder " + path_text(target_folder) + ": " +
                         error.message());
    }
    // Written beside the target and then renamed over it, so that a failed write leaves the
    // curve that was there.
    const std::filesystem::path temporary = target_folder / (curve.identifier() + ".partial");
    {
        std::ofstream stream(temporary, std::ios::out | std::ios::binary | std::ios::trunc);
        const std::string text = curve_text(curve);
        stream.write(text.data(), static_cast<std::streamsize>(text.size()));
        stream.close();
        if (!stream) {
            std::filesystem::remove(temporary, error);
            throw CurveError("cannot write " + path_text(temporary));
        }
    }
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw CurveError("cannot write " + path_text(target) + ": " + error.message());
    }
    return curve;
}

std::vector<Curve> imported_curves(const std::filesystem::path& folder,
                                   std::vector<std::string>* problems) {
    std::filesystem::path source = folder;
    if (source.empty()) {
        source = curve_folder();
        if (source.empty()) {
            return {};
        }
    }
    std::error_code error;
    if (!std::filesystem::is_directory(source, error)) {
        return {};
    }
    std::vector<std::filesystem::path> files;
    for (std::filesystem::directory_iterator it(source, error), end; !error && it != end;
         it.increment(error)) {
        const std::filesystem::path& path = it->path();
        if (path.extension() == stored_extension && it->is_regular_file(error)) {
            files.push_back(path);
        }
    }
    std::sort(files.begin(), files.end());
    std::vector<Curve> curves;
    for (const std::filesystem::path& file : files) {
        try {
            Curve curve = read_stored_curve(read_whole_file(file), path_text(file));
            if (path_text(file.stem()) != curve.identifier()) {
                throw CurveError("the file is not named after the identifier '" +
                                 curve.identifier() + "' of its curve");
            }
            curves.push_back(std::move(curve));
        } catch (const CurveError& problem) {
            if (problems != nullptr) {
                problems->push_back(path_text(file) + ": " + problem.what());
            }
        }
    }
    std::sort(curves.begin(), curves.end(),
              [](const Curve& a, const Curve& b) { return a.identifier() < b.identifier(); });
    std::vector<Curve> unique;
    for (Curve& curve : curves) {
        if (!unique.empty() && unique.back().identifier() == curve.identifier()) {
            if (problems != nullptr) {
                problems->push_back("two imported curves have the identifier '" +
                                    curve.identifier() + "'; the second is left out");
            }
            continue;
        }
        unique.push_back(std::move(curve));
    }
    return unique;
}

void for_each_available_curve(const std::function<void(const Curve&)>& visit,
                              const std::filesystem::path& folder,
                              std::vector<std::string>* problems) {
    for (const Curve& curve : builtin_curves()) {
        visit(curve);
    }
    for (const Curve& curve : collection_curves(problems)) {
        visit(curve);
    }
    for (const Curve& curve : imported_curves(folder, problems)) {
        if (is_builtin(curve.identifier())) {
            if (problems != nullptr) {
                problems->push_back("the imported curve '" + curve.identifier() +
                                    "' has the identifier of a curve that comes with Starbench "
                                    "and is left out");
            }
            continue;
        }
        visit(curve);
    }
}

std::vector<Curve> available_curves(const std::filesystem::path& folder,
                                    std::vector<std::string>* problems) {
    std::vector<Curve> curves;
    for_each_available_curve([&](const Curve& curve) { curves.push_back(curve); }, folder,
                             problems);
    return curves;
}

std::optional<Curve> find_curve(std::string_view identifier, const std::filesystem::path& folder) {
    for (const Curve& curve : builtin_curves()) {
        if (curve.identifier() == identifier) {
            return curve;
        }
    }
    for (const Curve& curve : collection_curves()) {
        if (curve.identifier() == identifier) {
            return curve;
        }
    }
    for (Curve& curve : imported_curves(folder)) {
        if (curve.identifier() == identifier) {
            return std::move(curve);
        }
    }
    return std::nullopt;
}

bool remove_imported_curve(std::string_view identifier, const std::filesystem::path& folder) {
    const std::vector<Curve> imported = imported_curves(folder);
    if (std::none_of(imported.begin(), imported.end(),
                     [&](const Curve& curve) { return curve.identifier() == identifier; })) {
        return false;
    }
    const std::filesystem::path target =
        folder_or_default(folder) / (std::string(identifier) + std::string(stored_extension));
    std::error_code error;
    const bool removed = std::filesystem::remove(target, error);
    if (error) {
        throw CurveError("cannot remove " + path_text(target) + ": " + error.message());
    }
    return removed;
}

} // namespace starbench
