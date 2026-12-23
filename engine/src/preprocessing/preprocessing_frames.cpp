// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_frames.h>

#include "frames/acquisition.h"
#include "text/number_text.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <set>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <variant>

namespace starbench::preprocessing {

namespace {

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

char upper(char c) noexcept { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

std::string lower_text(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), lower);
    return result;
}

std::string upper_text(std::string_view text) {
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), upper);
    return result;
}

bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool is_digit(char c) noexcept { return c >= '0' && c <= '9'; }

bool is_alpha(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string_view trim(std::string_view text) noexcept {
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool same_text_ignoring_case(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                                              [](char x, char y) { return lower(x) == lower(y); });
}

bool contains(std::string_view text, std::string_view word) noexcept {
    return text.find(word) != std::string_view::npos;
}

/// The keyword of that name (without regard to letter case), or null.
const HeaderKeyword* find_keyword(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (same_text_ignoring_case(keyword.name, name)) {
            return &keyword;
        }
    }
    return nullptr;
}

std::string keyword_text(const ImageMetadata& metadata, std::string_view name) {
    const HeaderKeyword* keyword = find_keyword(metadata, name);
    if (keyword == nullptr) {
        return {};
    }
    if (const auto* text = std::get_if<std::string>(&keyword->value)) {
        return std::string(trim(*text));
    }
    if (const auto* integer = std::get_if<std::int64_t>(&keyword->value)) {
        return detail::integer_text(*integer);
    }
    if (const auto* real = std::get_if<double>(&keyword->value)) {
        return number_text(*real);
    }
    return {};
}

std::optional<double> real_of(std::string_view text) {
    const auto value = detail::parse_real(trim(text));
    if (value && std::isfinite(*value)) {
        return value;
    }
    return std::nullopt;
}

/// The first keyword of that name with a usable number, as the engine reads the settings of a
/// frame (detail::numeric_keyword): an empty or unreadable one hides none after it.
std::optional<double> keyword_number(const ImageMetadata& metadata, std::string_view name) {
    return detail::numeric_keyword(metadata, name);
}

/// The value of the keyword as a number, if it is a finite one.
std::optional<double> number_of(const HeaderKeyword& keyword) {
    ImageMetadata one;
    one.keywords.push_back(keyword);
    return detail::numeric_keyword(one, keyword.name);
}

/// The first keyword of that name with a usable number (keyword_number), or null.
const HeaderKeyword* first_usable(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (same_text_ignoring_case(keyword.name, name) && number_of(keyword)) {
            return &keyword;
        }
    }
    return nullptr;
}

std::optional<double> first_number(const ImageMetadata& metadata,
                                   std::initializer_list<std::string_view> names) {
    for (const std::string_view name : names) {
        if (auto value = keyword_number(metadata, name)) {
            return value;
        }
    }
    return std::nullopt;
}

/// A moment as FITS writes it, "2026-11-13T18:32:35.48": its date and the seconds since the
/// start of that day, without the fraction of a second and without a time zone. A date alone is
/// taken at noon, local time also where the header gives UTC.
struct Moment {
    CalendarDate date;
    std::int64_t seconds = 0;
    bool date_alone = false;
};

std::optional<int> two_digits(std::string_view text, std::size_t at) {
    if (at + 2 > text.size() || !is_digit(text[at]) || !is_digit(text[at + 1])) {
        return std::nullopt;
    }
    return (text[at] - '0') * 10 + (text[at + 1] - '0');
}

std::optional<Moment> moment(std::string_view text) {
    const auto date = CalendarDate::parse(text.substr(0, std::min<std::size_t>(10, text.size())));
    if (!date) {
        return std::nullopt;
    }
    if (text.size() < 19) {
        return Moment{*date, 12 * 3600, true};
    }
    const auto hours = two_digits(text, 11);
    const auto minutes = two_digits(text, 14);
    const auto seconds = two_digits(text, 17);
    if (!hours || !minutes || !seconds || text[13] != ':' || text[16] != ':' || *hours > 23 ||
        *minutes > 59 || *seconds > 59) {
        return std::nullopt;
    }
    return Moment{*date, std::int64_t{*hours} * 3600 + std::int64_t{*minutes} * 60 + *seconds};
}

/// The night of a local moment moved by shift seconds: the date of the noon before it.
CalendarDate night_from_local(const Moment& local, std::int64_t shift) {
    constexpr std::int64_t day = 24 * 3600;
    const std::int64_t seconds = local.seconds + shift - 12 * 3600;
    // Whole days, rounded down also for moments before the start of the day.
    const std::int64_t days = seconds >= 0 ? seconds / day : -((-seconds + day - 1) / day);
    return CalendarDate::from_days(local.date.days() + days);
}

/// The value of a key as the group key writes it: six significant digits.
std::string key_number(const std::optional<double>& value) {
    return value ? number_text(*value) : std::string();
}

std::string binning_key(const FrameFacts& facts) {
    if (!facts.x_binning && !facts.y_binning) {
        return {};
    }
    return key_number(facts.x_binning.value) + "x" + key_number(facts.y_binning.value);
}

std::string size_key(const FrameFacts& facts) {
    return std::to_string(facts.width) + "x" + std::to_string(facts.height) + "x" +
           std::to_string(facts.channels);
}

/// The file name of a path (after the last '/' or '\\').
std::string_view file_name_of(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

/// The file name without its last extension.
std::string_view base_name_of(std::string_view path) {
    const std::string_view name = file_name_of(path);
    const std::size_t dot = name.rfind('.');
    return dot == std::string_view::npos ? name : name.substr(0, dot);
}

/// The folder names of a path, the nearest first.
std::vector<std::string_view> folders_of(std::string_view path) {
    std::vector<std::string_view> folders;
    std::size_t end = path.find_last_of("/\\");
    while (end != std::string_view::npos && end > 0) {
        const std::size_t start = path.find_last_of("/\\", end - 1);
        const std::size_t first = start == std::string_view::npos ? 0 : start + 1;
        if (end > first) {
            folders.push_back(path.substr(first, end - first));
        }
        if (start == std::string_view::npos) {
            break;
        }
        end = start;
    }
    return folders;
}

/// The words of a name for its kind: runs of letters, split also where a lower-case letter is
/// followed by an upper-case one ("MasterDark"), in lower case.
std::vector<std::string> words_of(std::string_view name) {
    std::vector<std::string> words;
    std::string word;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (!is_alpha(c)) {
            if (!word.empty()) {
                words.push_back(std::move(word));
                word.clear();
            }
            continue;
        }
        const bool starts =
            !word.empty() && c >= 'A' && c <= 'Z' && name[i - 1] >= 'a' && name[i - 1] <= 'z';
        if (starts) {
            words.push_back(std::move(word));
            word.clear();
        }
        word += lower(c);
    }
    if (!word.empty()) {
        words.push_back(std::move(word));
    }
    return words;
}

/// The kind a word names, without "master" in front: "darks" a dark.
std::optional<NamedKind> kind_of_word(std::string_view word) {
    if (word.size() > 6 && word.substr(0, 6) == "master") {
        word.remove_prefix(6);
    }
    for (const std::string_view flat_dark : {"flatdark", "flatdarks", "darkflat", "darkflats"}) {
        if (word == flat_dark) {
            return NamedKind{FrameKind::dark, true};
        }
    }
    if (word == "bias" || word == "biases" || word == "biass") {
        return NamedKind{FrameKind::bias, false};
    }
    if (word == "dark" || word == "darks") {
        return NamedKind{FrameKind::dark, false};
    }
    if (word == "flat" || word == "flats") {
        return NamedKind{FrameKind::flat, false};
    }
    if (word == "light" || word == "lights") {
        return NamedKind{FrameKind::light, false};
    }
    return std::nullopt;
}

/// The parts of a name a value of the path is looked for in: the file name without extension,
/// then the folders, the nearest first, each with its source.
std::vector<std::pair<std::string_view, ValueSource>> path_parts(std::string_view path,
                                                                 bool folders) {
    std::vector<std::pair<std::string_view, ValueSource>> parts{
        {base_name_of(path), ValueSource::file_name}};
    if (folders) {
        for (const std::string_view folder : folders_of(path)) {
            parts.emplace_back(folder, ValueSource::folder_name);
        }
    }
    return parts;
}

bool is_separator(char c) noexcept { return c == '_' || c == '-' || c == '.' || is_space(c); }

/// The value of KEY_value or KEY-value in a part of a path: the key at the start or after a
/// separator, '_', '-' or '=' after it, then the value up to the next '_', white space or end, or
/// '-' after its first character. Nothing without a value.
std::optional<std::string> path_value(std::string_view part, std::string_view key) {
    if (key.empty()) {
        return std::nullopt;
    }
    for (std::size_t at = 0; at + key.size() < part.size(); ++at) {
        if (at > 0 && !is_separator(part[at - 1])) {
            continue;
        }
        if (!same_text_ignoring_case(part.substr(at, key.size()), key)) {
            continue;
        }
        const char joint = part[at + key.size()];
        if (joint != '_' && joint != '-' && joint != '=') {
            continue;
        }
        const std::size_t start = at + key.size() + 1;
        std::size_t end = start;
        while (end < part.size() && part[end] != '_' && !is_space(part[end]) &&
               (part[end] != '-' || end == start)) {
            ++end;
        }
        if (end > start) {
            return std::string(part.substr(start, end - start));
        }
    }
    return std::nullopt;
}

/// A number with an optional unit after it ("300s", "-10C", "0.5 sec"): nothing if anything else
/// follows the number.
std::optional<double> number_with_unit(std::string_view text,
                                       std::initializer_list<std::string_view> units) {
    text = trim(text);
    std::size_t end = 0;
    if (end < text.size() && (text[end] == '-' || text[end] == '+')) {
        ++end;
    }
    while (end < text.size() && (is_digit(text[end]) || text[end] == '.')) {
        ++end;
    }
    const auto number = real_of(text.substr(0, end));
    if (!number) {
        return std::nullopt;
    }
    const std::string_view unit = trim(text.substr(end));
    if (unit.empty()) {
        return number;
    }
    for (const std::string_view each : units) {
        if (same_text_ignoring_case(unit, each)) {
            return number;
        }
    }
    return std::nullopt;
}

/// A binning of the path: "2" or "2x2".
std::optional<std::pair<double, double>> binning_value(std::string_view text) {
    const std::size_t x = text.find_first_of("xX");
    if (x == std::string_view::npos) {
        const auto both = real_of(text);
        return both ? std::optional(std::pair{*both, *both}) : std::nullopt;
    }
    const auto first = real_of(text.substr(0, x));
    const auto second = real_of(text.substr(x + 1));
    if (!first || !second) {
        return std::nullopt;
    }
    return std::pair{*first, *second};
}

/// The first value of the path for one of the keys, with its source.
template <typename Value, typename Parse>
Recognised<Value> from_path(std::string_view path, std::initializer_list<std::string_view> keys,
                            Parse parse) {
    for (const auto& [part, source] : path_parts(path, true)) {
        for (const std::string_view key : keys) {
            if (const auto text = path_value(part, key)) {
                if (const std::optional<Value> value = parse(*text)) {
                    return {value, source};
                }
            }
        }
    }
    return {};
}

std::string value_text(const std::string& value) { return value; }
std::string value_text(double value) { return number_text(value); }

/// Puts the path's value beside the header's: it fills a value the header lacks, and where both
/// differ, the header wins unless the path comes first; the difference is noted.
template <typename Value>
void merge(Recognised<Value>& value, const Recognised<Value>& from_the_path, std::string_view key,
           const RecognitionOptions& options, FrameFacts& facts) {
    if (!from_the_path) {
        return;
    }
    if (!value) {
        value = from_the_path;
        return;
    }
    bool same = false;
    if constexpr (std::is_same_v<Value, std::string>) {
        same = same_text_ignoring_case(trim(*value), trim(*from_the_path));
    } else {
        same = *value == *from_the_path;
    }
    if (same) {
        return;
    }
    facts.path_conflicts.push_back({std::string(key), value_text(*value),
                                    value_text(*from_the_path), options.path_before_header});
    if (options.path_before_header) {
        value = from_the_path;
    }
}

/// A property of an XISF image, by its identifier; null without one.
const FileProperty* find_property(const ImageFileInfo& info, std::string_view id) {
    for (const FileProperty& property : info.properties) {
        if (property.id == id) {
            return &property;
        }
    }
    return nullptr;
}

std::optional<double> property_number(const ImageFileInfo& info, std::string_view id) {
    const FileProperty* property = find_property(info, id);
    return property != nullptr ? real_of(property->value) : std::nullopt;
}

/// An exposure property of an XISF image, by the rule of the reader (detail::exposure_seconds: a
/// finite number at or above 0); nothing for a negative one, as for none.
std::optional<double> exposure_property(const ImageFileInfo& info, std::string_view id) {
    const FileProperty* property = find_property(info, id);
    return property != nullptr ? detail::exposure_seconds(property->value) : std::nullopt;
}

std::string property_text(const ImageFileInfo& info, std::string_view id) {
    const FileProperty* property = find_property(info, id);
    return property != nullptr ? std::string(trim(property->value)) : std::string();
}

Recognised<double> from_header(std::optional<double> value) {
    return value ? Recognised<double>{value, ValueSource::header} : Recognised<double>{};
}

Recognised<std::string> from_header(std::string value) {
    if (value.empty()) {
        return {};
    }
    return {std::move(value), ValueSource::header};
}

/// Fills a value the header lacks from a property.
template <typename Value> void fill(Recognised<Value>& value, std::optional<Value> property) {
    if (!value && property) {
        value = {std::move(property), ValueSource::xisf_property};
    }
}

void fill(Recognised<std::string>& value, std::string property) {
    if (!value && !property.empty()) {
        value = {std::move(property), ValueSource::xisf_property};
    }
}

/// Builds the key of the group a readable raw frame belongs to, without the keywords kept apart:
/// the values that decide how it is calibrated.
std::string raw_key(FrameKind kind, const FrameFacts& facts, const std::string& exposure) {
    const bool by_filter = kind == FrameKind::flat || kind == FrameKind::light;
    const bool by_exposure = kind != FrameKind::bias;
    std::string key(frame_kind_identifier(kind));
    const auto add = [&key](const std::string& part) {
        key += '|';
        key += part;
    };
    add(by_filter && facts.filter ? *facts.filter : std::string());
    add(by_exposure ? exposure : std::string());
    add(binning_key(facts));
    add(key_number(facts.gain.value));
    add(key_number(facts.offset.value));
    add(facts.readout_mode);
    add(size_key(facts));
    add(by_filter && facts.night ? facts.night->text() : std::string());
    return key;
}

/// The value of a keyword kept apart for a frame: from FrameFacts::keywords, else the header
/// value it was recognised with; empty for none.
std::string kept_value(const FrameFacts& facts, const std::string& keyword) {
    const auto found = facts.keywords.find(keyword);
    return found != facts.keywords.end() && found->second ? *found->second : std::string();
}

/// Appends the values of the keywords kept apart to the keys of frames that share a key (see the
/// top of preprocessing_frames.h): a frame without a value joins the others where they have one
/// value and stays apart where they have several.
void keep_apart(std::vector<std::string>& keys, const std::vector<std::size_t>& members,
                const std::vector<const FrameFacts*>& facts,
                const std::vector<std::string>& keywords,
                std::vector<std::map<std::string, std::string>>& kept) {
    std::map<std::string, std::vector<std::size_t>> by_key;
    for (const std::size_t i : members) {
        by_key[keys[i]].push_back(i);
    }
    for (const auto& [key, same] : by_key) {
        // The values of each keyword among the frames of the key.
        std::vector<std::set<std::string>> values(keywords.size());
        for (const std::size_t i : same) {
            for (std::size_t k = 0; k < keywords.size(); ++k) {
                const std::string value = kept_value(*facts[i], keywords[k]);
                if (!value.empty()) {
                    values[k].insert(value);
                }
            }
        }
        for (const std::size_t i : same) {
            for (std::size_t k = 0; k < keywords.size(); ++k) {
                std::string value = kept_value(*facts[i], keywords[k]);
                if (value.empty() && values[k].size() == 1) {
                    value = *values[k].begin();
                }
                if (!value.empty()) {
                    keys[i] += "|" + keywords[k] + "=" + value;
                    kept[i][keywords[k]] = value;
                }
            }
        }
    }
}

/// Folds the case of a code point of Latin, Greek or Cyrillic letters; others stay.
char32_t folded(char32_t c) noexcept {
    if (c < 0x80) {
        return c >= 'A' && c <= 'Z' ? c + 0x20 : c;
    }
    if ((c >= 0xC0 && c <= 0xD6) || (c >= 0xD8 && c <= 0xDE)) {
        return c + 0x20;
    }
    if (c == 0xB5) {
        return 0x3BC;
    }
    if (c >= 0x100 && c <= 0x17F) {
        if (c == 0x130 || c == 0x131 || c == 0x138 || c == 0x149) {
            return c;
        }
        if (c == 0x178) {
            return 0xFF;
        }
        if (c == 0x17F) {
            return 's';
        }
        const bool odd_upper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
        if (odd_upper) {
            return c % 2 == 1 ? c + 1 : c;
        }
        return c % 2 == 0 ? c + 1 : c;
    }
    if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) {
        return c + 0x20;
    }
    if (c == 0x386) {
        return 0x3AC;
    }
    if (c >= 0x388 && c <= 0x38A) {
        return c + 0x25;
    }
    if (c == 0x38C) {
        return 0x3CC;
    }
    if (c == 0x38E || c == 0x38F) {
        return c + 0x3F;
    }
    if (c == 0x3C2) {
        return 0x3C3;
    }
    if (c >= 0x400 && c <= 0x40F) {
        return c + 0x50;
    }
    if (c >= 0x410 && c <= 0x42F) {
        return c + 0x20;
    }
    return c;
}

/// Whether a code point is a letter or a digit for target_key: ASCII letters and digits; of the
/// rest, all but the punctuation, symbols and spaces of Latin-1 and of the common blocks of
/// punctuation and symbols.
bool counts_in_name(char32_t c) noexcept {
    if (c < 0x80) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }
    if (c < 0xC0) {
        return c == 0xAA || c == 0xB2 || c == 0xB3 || c == 0xB5 || c == 0xB9 || c == 0xBA ||
               (c >= 0xBC && c <= 0xBE);
    }
    if (c == 0xD7 || c == 0xF7) {
        return false;
    }
    const auto in = [c](char32_t first, char32_t last) { return c >= first && c <= last; };
    return !(in(0x2000, 0x206F) || in(0x20A0, 0x20CF) || in(0x2190, 0x23FF) || in(0x2500, 0x2775) ||
             in(0x2794, 0x2BFF) || in(0x3000, 0x3004) || in(0x3008, 0x3020) || in(0xFE30, 0xFE4F) ||
             in(0xFF01, 0xFF0F) || in(0xFF1A, 0xFF20) || c == 0xFEFF);
}

/// Decodes the UTF-8 code point at text[at], moving at past it; a byte that starts no valid
/// sequence is taken as it is.
char32_t decode(std::string_view text, std::size_t& at) {
    const auto byte = [&text](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char first = byte(at);
    std::size_t length = 1;
    char32_t value = first;
    if (first >= 0xF0 && first < 0xF8) {
        length = 4;
        value = first & 0x07U;
    } else if (first >= 0xE0) {
        length = 3;
        value = first & 0x0FU;
    } else if (first >= 0xC0) {
        length = 2;
        value = first & 0x1FU;
    }
    if (length == 1 || at + length > text.size()) {
        ++at;
        return first;
    }
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(at + i) & 0xC0U) != 0x80U) {
            ++at;
            return first;
        }
        value = (value << 6U) | (byte(at + i) & 0x3FU);
    }
    at += length;
    return value;
}

void encode(char32_t c, std::string& text) {
    if (c < 0x80) {
        text += static_cast<char>(c);
    } else if (c < 0x800) {
        text += static_cast<char>(0xC0U | (c >> 6U));
        text += static_cast<char>(0x80U | (c & 0x3FU));
    } else if (c < 0x10000) {
        text += static_cast<char>(0xE0U | (c >> 12U));
        text += static_cast<char>(0x80U | ((c >> 6U) & 0x3FU));
        text += static_cast<char>(0x80U | (c & 0x3FU));
    } else {
        text += static_cast<char>(0xF0U | (c >> 18U));
        text += static_cast<char>(0x80U | ((c >> 12U) & 0x3FU));
        text += static_cast<char>(0x80U | ((c >> 6U) & 0x3FU));
        text += static_cast<char>(0x80U | (c & 0x3FU));
    }
}

} // namespace

std::string_view frame_kind_identifier(FrameKind kind) noexcept {
    switch (kind) {
    case FrameKind::bias:
        return "bias";
    case FrameKind::dark:
        return "dark";
    case FrameKind::flat:
        return "flat";
    case FrameKind::light:
        break;
    }
    return "light";
}

std::optional<FrameKind> frame_kind_from_identifier(std::string_view identifier) {
    for (const FrameKind kind : frame_kinds) {
        if (frame_kind_identifier(kind) == identifier) {
            return kind;
        }
    }
    return std::nullopt;
}

std::optional<FrameKind> kind_from_image_type(std::string_view image_type) {
    const std::string text = lower_text(trim(image_type));
    if (contains(text, "flat") && contains(text, "dark")) {
        return FrameKind::dark;
    }
    if (contains(text, "light") || contains(text, "science") || text == "object") {
        return FrameKind::light;
    }
    if (contains(text, "flat")) {
        return FrameKind::flat;
    }
    if (contains(text, "dark")) {
        return FrameKind::dark;
    }
    if (contains(text, "bias") || contains(text, "offset") || text == "zero") {
        return FrameKind::bias;
    }
    return std::nullopt;
}

bool image_type_names_flat_dark(std::string_view image_type) {
    const std::string text = lower_text(image_type);
    return contains(text, "flat") && contains(text, "dark");
}

std::optional<NamedKind> kind_from_name(std::string_view name) {
    const std::vector<std::string> words = words_of(name);
    std::optional<NamedKind> found;
    for (std::size_t i = 0; i < words.size(); ++i) {
        std::optional<NamedKind> named;
        // "flat dark", "dark flat", also "master flat darks".
        if (i + 1 < words.size()) {
            const auto first = kind_of_word(words[i]);
            const auto second = kind_of_word(words[i + 1]);
            if (first && second && !first->flat_dark && !second->flat_dark &&
                ((first->kind == FrameKind::flat && second->kind == FrameKind::dark) ||
                 (first->kind == FrameKind::dark && second->kind == FrameKind::flat))) {
                named = NamedKind{FrameKind::dark, true};
                ++i;
            }
        }
        if (!named) {
            named = kind_of_word(words[i]);
        }
        if (!named) {
            continue;
        }
        if (found && (found->kind != named->kind || found->flat_dark != named->flat_dark)) {
            return std::nullopt;
        }
        found = named;
    }
    return found;
}

std::optional<double> exposure_from_file_name(std::string_view file_name) {
    const std::string_view name = base_name_of(file_name);
    const auto separator = [](char c) { return c == '_' || c == '-' || is_space(c); };
    for (std::size_t start = 0; start < name.size(); ++start) {
        std::size_t at = start;
        if (start > 0) {
            if (!separator(name[start - 1])) {
                continue;
            }
        }
        if (!is_digit(name[at])) {
            continue;
        }
        while (at < name.size() && is_digit(name[at])) {
            ++at;
        }
        if (at + 1 < name.size() && name[at] == '.' && is_digit(name[at + 1])) {
            ++at;
            while (at < name.size() && is_digit(name[at])) {
                ++at;
            }
        }
        const std::string_view number = name.substr(start, at - start);
        if (at < name.size() && is_space(name[at])) {
            ++at;
        }
        for (const std::string_view unit : {"s", "sec", "secs"}) {
            if (at + unit.size() > name.size() ||
                !same_text_ignoring_case(name.substr(at, unit.size()), unit)) {
                continue;
            }
            const std::size_t end = at + unit.size();
            if (end == name.size() || separator(name[end]) || name[end] == '.') {
                return real_of(number);
            }
        }
    }
    return std::nullopt;
}

std::int64_t CalendarDate::days() const noexcept {
    // The days of the civil calendar counted from 1970-01-01, by eras of 400 years (146097
    // days), the year taken to begin in March so that the leap day ends it.
    const std::int64_t y = static_cast<std::int64_t>(year) - (month <= 2 ? 1 : 0);
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const std::int64_t year_of_era = y - era * 400;
    const std::int64_t m = month > 2 ? month - 3 : month + 9;
    const std::int64_t day_of_year = (153 * m + 2) / 5 + day - 1;
    const std::int64_t day_of_era =
        year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

CalendarDate CalendarDate::from_days(std::int64_t days) noexcept {
    const std::int64_t z = days + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const std::int64_t day_of_era = z - era * 146097;
    const std::int64_t year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    const std::int64_t day_of_year =
        day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const std::int64_t m = (5 * day_of_year + 2) / 153;
    CalendarDate date;
    date.day = static_cast<int>(day_of_year - (153 * m + 2) / 5 + 1);
    date.month = static_cast<int>(m < 10 ? m + 3 : m - 9);
    date.year = static_cast<int>(year_of_era + era * 400 + (date.month <= 2 ? 1 : 0));
    return date;
}

std::string CalendarDate::text() const {
    std::string result(10, '0');
    const auto put = [&result](std::size_t at, int value, std::size_t digits) {
        for (std::size_t i = digits; i > 0; --i) {
            result[at + i - 1] = static_cast<char>('0' + value % 10);
            value /= 10;
        }
    };
    put(0, year, 4);
    result[4] = '-';
    put(5, month, 2);
    result[7] = '-';
    put(8, day, 2);
    return result;
}

std::optional<CalendarDate> CalendarDate::parse(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return std::nullopt;
    }
    for (const std::size_t i : {0U, 1U, 2U, 3U, 5U, 6U, 8U, 9U}) {
        if (!is_digit(text[i])) {
            return std::nullopt;
        }
    }
    const auto digits = [&text](std::size_t at, std::size_t count) {
        int value = 0;
        for (std::size_t i = 0; i < count; ++i) {
            value = value * 10 + (text[at + i] - '0');
        }
        return value;
    };
    CalendarDate date{digits(0, 4), digits(5, 2), digits(8, 2)};
    if (date.month < 1 || date.month > 12 || date.day < 1) {
        return std::nullopt;
    }
    // A day that does not exist moves to the next month: refused.
    if (from_days(date.days()) != date) {
        return std::nullopt;
    }
    return date;
}

std::optional<CalendarDate> night_of(const ImageMetadata& metadata) {
    if (const auto local = moment(keyword_text(metadata, "DATE-LOC"))) {
        return night_from_local(*local, 0);
    }
    const auto utc = moment(keyword_text(metadata, "DATE-OBS"));
    if (!utc) {
        return std::nullopt;
    }
    if (utc->date_alone) {
        return night_from_local(*utc, 0);
    }
    const auto longitude = first_number(metadata, {"SITELONG", "OBSGEO-L", "LONG-OBS"});
    const double shift = longitude && std::abs(*longitude) <= 180.0 ? *longitude * 240.0 : 0.0;
    return night_from_local(*utc, static_cast<std::int64_t>(std::lround(shift)));
}

std::string_view value_source_identifier(ValueSource source) noexcept {
    switch (source) {
    case ValueSource::none:
        return "none";
    case ValueSource::user:
        return "user";
    case ValueSource::header:
        return "header";
    case ValueSource::xisf_property:
        return "xisf_property";
    case ValueSource::folder_name:
        return "folder_name";
    case ValueSource::file_name:
        break;
    }
    return "file_name";
}

bool FrameFacts::says_master() const {
    return (combined && *combined > 1.0) || contains(lower_text(image_type), "master") ||
           sample_format == SampleFormat::float32 || sample_format == SampleFormat::float64;
}

FrameFacts recognise(const ImageFileInfo& info, std::string_view path,
                     const RecognitionOptions& options) {
    FrameFacts facts;
    facts.format = info.format;
    facts.width = info.width;
    facts.height = info.height;
    facts.channels = info.channels;
    facts.sample_format = info.sample_format;
    // The reader of XISF files gives an exposure property as a keyword where no keyword gives
    // the exposure (EXPTIME from Instrument:FrameExposureTime, or DIT from it beside a TEXPTIME
    // of the file; EXPTIME from Instrument:ExposureTime of a single frame, TEXPTIME from it for an
    // integration, its total), and says so in the comment: a value of a property, which counts
    // only where XISF properties count. Without them the header is read without it, so that
    // neither the exposure, the time a dark is scaled by nor a keyword asked for takes it. The
    // reader adds at most one, and only where no other keyword of the file gives what it gives.
    const auto exposure_name = [](std::string_view name) {
        return same_text_ignoring_case(name, "EXPTIME") ||
               same_text_ignoring_case(name, "EXPOSURE");
    };
    const auto synthesised = [&](const ImageMetadata& header) -> const HeaderKeyword* {
        const HeaderKeyword* made = nullptr;
        for (const HeaderKeyword& keyword : header.keywords) {
            if (keyword.comment.starts_with("from the property Instrument:") &&
                (exposure_name(keyword.name) || same_text_ignoring_case(keyword.name, "DIT") ||
                 same_text_ignoring_case(keyword.name, "TEXPTIME"))) {
                made = &keyword;
                break;
            }
        }
        if (made == nullptr) {
            return nullptr;
        }
        const bool dit = same_text_ignoring_case(made->name, "DIT");
        for (const HeaderKeyword& keyword : header.keywords) {
            if (&keyword == made || !number_of(keyword)) {
                continue;
            }
            // A DIT the file has, or (for EXPTIME and TEXPTIME) an exposure keyword the file has:
            // the keyword is the file's own, with that comment by chance.
            if (same_text_ignoring_case(keyword.name, made->name) ||
                (!dit && exposure_name(keyword.name))) {
                return nullptr;
            }
        }
        return made;
    };
    const HeaderKeyword* made = options.xisf_properties ? nullptr : synthesised(info.metadata);
    const bool strip = made != nullptr;
    ImageMetadata without_property;
    if (strip) {
        without_property = info.metadata;
        without_property.keywords.erase(without_property.keywords.begin() +
                                        (made - info.metadata.keywords.data()));
    }
    const ImageMetadata& metadata = strip ? without_property : info.metadata;
    facts.image_type = keyword_text(metadata, "IMAGETYP");
    facts.filter = from_header(keyword_text(metadata, "FILTER"));
    facts.readout_mode = keyword_text(metadata, "READOUTM");
    facts.object = from_header(keyword_text(metadata, "OBJECT"));
    if (const CfaReading cfa = read_cfa_pattern(metadata, info.channels, info.height, &info);
        cfa.pattern) {
        facts.cfa_pattern = cfa.pattern->text();
    } else if (cfa.unrecognised) {
        const std::string letters = upper_text(
            trim(info.cfa_pattern.empty() ? keyword_text(metadata, "BAYERPAT") : info.cfa_pattern));
        // Red, green, blue, cyan, magenta, yellow, white and emerald.
        if (info.format == FileFormat::raw ||
            (letters.size() >= 4 && letters.find_first_not_of("RGBCMYWE") == std::string::npos)) {
            facts.unknown_cfa_pattern = letters;
        }
    }
    facts.image_count = info.image_count;
    facts.includes_bias = dark_bias_from_header(metadata);
    // An integration holds its total exposure in EXPTIME and TEXPTIME and that of each frame in
    // DIT; one of frames of several exposures has no DIT and no exposure of one frame, as for
    // acquisition_settings of the engine: it has a total only. An exposure of one frame that an
    // XISF property gives (Instrument:FrameExposureTime), where properties count, is one.
    const std::optional<double> frame_property =
        options.xisf_properties ? exposure_property(info, "Instrument:FrameExposureTime")
                                : std::nullopt;
    const bool keywords_give_total =
        !keyword_number(metadata, "DIT") && keyword_number(metadata, "TEXPTIME").has_value();
    const bool total_only = keywords_give_total && !frame_property;
    // The keyword that gives the exposure, as acquisition_settings takes it: beside a TEXPTIME,
    // EXPTIME and EXPOSURE are the total too.
    const HeaderKeyword* exposure_keyword = first_usable(metadata, "DIT");
    if (exposure_keyword == nullptr && !keywords_give_total) {
        exposure_keyword = first_usable(metadata, "EXPTIME");
        if (exposure_keyword == nullptr) {
            exposure_keyword = first_usable(metadata, "EXPOSURE");
        }
    }
    if (exposure_keyword != nullptr) {
        facts.exposure = from_header(number_of(*exposure_keyword));
        if (exposure_keyword == synthesised(metadata)) {
            facts.exposure.source = ValueSource::xisf_property;
        }
    }
    facts.dark_time = dark_scaling_time(metadata);
    facts.temperature = from_header(first_number(metadata, {"CCD-TEMP", "SET-TEMP"}));
    facts.gain = from_header(keyword_number(metadata, "GAIN"));
    facts.offset = from_header(keyword_number(metadata, "OFFSET"));
    facts.x_binning = from_header(keyword_number(metadata, "XBINNING"));
    facts.y_binning = from_header(keyword_number(metadata, "YBINNING"));
    facts.combined = keyword_number(metadata, "NCOMBINE");
    facts.night = night_of(metadata);
    for (const std::string& keyword : options.keywords) {
        const std::string name = upper_text(trim(keyword));
        if (name.empty()) {
            continue;
        }
        if (Recognised<std::string> value = from_header(keyword_text(metadata, name)); value) {
            facts.keywords[name] = std::move(value);
        }
    }

    if (options.xisf_properties && !info.properties.empty()) {
        // As the reader of XISF files takes them: the exposure of one frame, else the total of
        // a single frame, which is its exposure; that of an integration is no exposure of one
        // frame.
        const bool integration = (facts.combined && *facts.combined > 1.0) ||
                                 contains(lower_text(facts.image_type), "master");
        std::optional<double> exposure = frame_property;
        if (!exposure && !integration) {
            exposure = exposure_property(info, "Instrument:ExposureTime");
        }
        fill(facts.exposure, total_only ? std::nullopt : exposure);
        if (!facts.dark_time) {
            facts.dark_time = facts.exposure.value;
        }
        fill(facts.filter, property_text(info, "Instrument:Filter:Name"));
        fill(facts.gain, property_number(info, "Instrument:Camera:Gain"));
        fill(facts.x_binning, property_number(info, "Instrument:Camera:XBinning"));
        fill(facts.y_binning, property_number(info, "Instrument:Camera:YBinning"));
        fill(facts.temperature, property_number(info, "Instrument:Sensor:Temperature"));
        fill(facts.temperature, property_number(info, "Instrument:Sensor:TargetTemperature"));
        fill(facts.object, property_text(info, "Observation:Object:Name"));
    }

    if (options.path_values) {
        merge(facts.filter,
              from_path<std::string>(
                  path, {"FILTER"},
                  [](const std::string& text) { return std::optional<std::string>(text); }),
              "FILTER", options, facts);
        if (!total_only) {
            merge(facts.exposure,
                  from_path<double>(path, {"EXPOSURE", "EXPTIME", "EXP"},
                                    [](const std::string& text) {
                                        return number_with_unit(text, {"s", "sec", "secs"});
                                    }),
                  "EXPOSURE", options, facts);
        }
        const auto binning = from_path<std::pair<double, double>>(
            path, {"BINNING", "BIN"}, [](const std::string& text) { return binning_value(text); });
        if (binning) {
            merge(facts.x_binning, Recognised<double>{binning->first, binning.source}, "XBINNING",
                  options, facts);
            merge(facts.y_binning, Recognised<double>{binning->second, binning.source}, "YBINNING",
                  options, facts);
        }
        const auto number = [](const std::string& text) { return number_with_unit(text, {}); };
        merge(facts.gain, from_path<double>(path, {"GAIN"}, number), "GAIN", options, facts);
        merge(facts.offset, from_path<double>(path, {"OFFSET"}, number), "OFFSET", options, facts);
        merge(facts.temperature,
              from_path<double>(
                  path, {"TEMPERATURE", "TEMP"},
                  [](const std::string& text) { return number_with_unit(text, {"C", "°C"}); }),
              "TEMPERATURE", options, facts);
        for (const std::string& keyword : options.keywords) {
            const std::string name = upper_text(trim(keyword));
            if (name.empty()) {
                continue;
            }
            Recognised<std::string>& value = facts.keywords[name];
            merge(value,
                  from_path<std::string>(
                      path, {std::string_view(name)},
                      [](const std::string& text) { return std::optional<std::string>(text); }),
                  name, options, facts);
            if (!value) {
                facts.keywords.erase(name);
            }
        }
    }
    if (!facts.exposure && !total_only) {
        if (const auto seconds = exposure_from_file_name(path)) {
            facts.exposure = {seconds, ValueSource::file_name};
        } else if (options.path_values) {
            for (const std::string_view folder : folders_of(path)) {
                // A folder named like a file, "300s", gives the exposure as a name does.
                const std::string as_name = std::string(folder) + ".folder";
                if (const auto from_folder = exposure_from_file_name(as_name)) {
                    facts.exposure = {from_folder, ValueSource::folder_name};
                    break;
                }
            }
        }
    }

    if (const auto named = kind_from_image_type(facts.image_type)) {
        facts.kind = {named, ValueSource::header};
        facts.flat_dark = image_type_names_flat_dark(facts.image_type);
    } else if (options.kind_from_path) {
        for (const std::string_view folder : folders_of(path)) {
            if (const auto kind = kind_from_name(folder)) {
                facts.kind = {kind->kind, ValueSource::folder_name};
                facts.flat_dark = kind->flat_dark;
                break;
            }
        }
        if (!facts.kind) {
            if (const auto kind = kind_from_name(base_name_of(path))) {
                facts.kind = {kind->kind, ValueSource::file_name};
                facts.flat_dark = kind->flat_dark;
            }
        }
    }
    return facts;
}

const std::vector<std::string>& keep_apart_candidates() {
    static const std::vector<std::string> keywords{"OBJECT",   "TELESCOP", "INSTRUME",
                                                   "FOCALLEN", "PIERSIDE", "ROTATOR"};
    return keywords;
}

std::optional<FrameKind> Frame::kind() const {
    if (kind_choice) {
        return kind_choice;
    }
    return facts ? facts->kind.value : std::nullopt;
}

ValueSource Frame::kind_source() const {
    if (kind_choice) {
        return ValueSource::user;
    }
    return facts && facts->kind ? facts->kind.source : ValueSource::none;
}

bool Frame::master() const {
    const auto own = kind();
    if (!own || *own == FrameKind::light) {
        return false;
    }
    if (master_choice) {
        return *master_choice;
    }
    return facts && facts->says_master();
}

Frame read_frame(const std::string& path, std::optional<FrameKind> kind_choice,
                 const RecognitionOptions& options) {
    Frame frame;
    frame.path = path;
    frame.kind_choice = kind_choice;
    try {
        const std::u8string text(path.begin(), path.end());
        frame.facts = recognise(inspect_image_header(std::filesystem::path(text)), path, options);
    } catch (const std::exception& error) {
        frame.problem = error.what();
    }
    return frame;
}

bool natural_less(std::string_view a, std::string_view b) {
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() && j < b.size()) {
        if (is_digit(a[i]) && is_digit(b[j])) {
            // Runs of digits compare as numbers: without leading zeros, the longer is larger.
            std::size_t end_a = i;
            std::size_t end_b = j;
            while (end_a < a.size() && is_digit(a[end_a])) {
                ++end_a;
            }
            while (end_b < b.size() && is_digit(b[end_b])) {
                ++end_b;
            }
            std::size_t start_a = i;
            std::size_t start_b = j;
            while (start_a + 1 < end_a && a[start_a] == '0') {
                ++start_a;
            }
            while (start_b + 1 < end_b && b[start_b] == '0') {
                ++start_b;
            }
            const std::string_view run_a = a.substr(start_a, end_a - start_a);
            const std::string_view run_b = b.substr(start_b, end_b - start_b);
            if (run_a.size() != run_b.size()) {
                return run_a.size() < run_b.size();
            }
            if (const int order = run_a.compare(run_b); order != 0) {
                return order < 0;
            }
            i = end_a;
            j = end_b;
            continue;
        }
        if (a[i] != b[j]) {
            return static_cast<unsigned char>(a[i]) < static_cast<unsigned char>(b[j]);
        }
        ++i;
        ++j;
    }
    if (a.size() - i != b.size() - j) {
        return a.size() - i < b.size() - j;
    }
    return a < b;
}

std::vector<std::string> frame_files(const std::filesystem::path& file_or_folder) {
    namespace fs = std::filesystem;
    const auto text_of = [](const fs::path& path) {
        const std::u8string text = path.generic_u8string();
        return std::string(text.begin(), text.end());
    };
    const auto arranged = [&](const fs::path& path) {
        std::error_code ignored;
        const fs::path absolute = fs::absolute(path, ignored);
        return text_of((absolute.empty() ? path : absolute).lexically_normal());
    };
    const std::string shown = text_of(file_or_folder);
    std::error_code error;
    if (!fs::exists(file_or_folder, error)) {
        throw std::runtime_error(shown + ": there is no such file or folder");
    }
    if (!fs::is_directory(file_or_folder, error)) {
        return {arranged(file_or_folder)};
    }
    std::vector<std::string> files;
    for (auto entry = fs::recursive_directory_iterator(
             file_or_folder, fs::directory_options::follow_directory_symlink, error);
         !error && entry != fs::recursive_directory_iterator(); entry.increment(error)) {
        if (entry->is_regular_file(error) && format_from_extension(entry->path())) {
            files.push_back(arranged(entry->path()));
        }
    }
    if (error) {
        throw std::runtime_error(shown + ": the folder cannot be read: " + error.message());
    }
    if (files.empty()) {
        throw std::runtime_error(shown +
                                 ": the folder holds no FITS, XISF, TIFF or camera raw file");
    }
    std::sort(files.begin(), files.end(), &natural_less);
    return files;
}

std::string_view keep_apart_scope_identifier(KeepApartScope scope) noexcept {
    switch (scope) {
    case KeepApartScope::groups:
        return "groups";
    case KeepApartScope::stacks:
        return "stacks";
    case KeepApartScope::both:
        break;
    }
    return "both";
}

std::optional<KeepApartScope> keep_apart_scope_from_identifier(std::string_view text) {
    for (const KeepApartScope scope :
         {KeepApartScope::groups, KeepApartScope::stacks, KeepApartScope::both}) {
        if (keep_apart_scope_identifier(scope) == text) {
            return scope;
        }
    }
    return std::nullopt;
}

bool Tolerance::within(double a, double b) const noexcept {
    switch (kind) {
    case Kind::any:
        return true;
    case Kind::seconds:
        return std::abs(a - b) <= value;
    case Kind::relative:
        break;
    }
    return std::abs(a - b) <= value * std::max(std::abs(a), std::abs(b));
}

std::vector<std::string> kept_apart_in(const GroupingOptions& options, KeepApartScope scope) {
    std::vector<std::string> keywords;
    for (const KeepApart& keep : options.keep_apart) {
        const std::string keyword = upper_text(trim(keep.keyword));
        if (keyword.empty() ||
            std::find(keywords.begin(), keywords.end(), keyword) != keywords.end()) {
            continue;
        }
        if (keep.scope == scope || keep.scope == KeepApartScope::both) {
            keywords.push_back(keyword);
        }
    }
    return keywords;
}

std::string colour_filters_of(const FrameFacts& facts) {
    if (facts.channels > 1) {
        return "RGB";
    }
    if (!facts.cfa_pattern.empty()) {
        return "Bayer";
    }
    // The 6 x 6 cell of X-Trans.
    constexpr std::size_t x_trans = 36;
    if (facts.unknown_cfa_pattern.size() == x_trans) {
        return "X-Trans";
    }
    return facts.unknown_cfa_pattern.empty() ? "mono" : facts.unknown_cfa_pattern;
}

std::vector<Group> group_frames(const std::vector<Frame>& frames, const GroupingOptions& options) {
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (frames[i].facts || !frames[i].problem.empty()) {
            order.push_back(i);
        }
    }
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return natural_less(frames[a].path, frames[b].path);
    });

    // The key of each frame, by its place in order.
    std::vector<std::string> keys(order.size());
    std::vector<const FrameFacts*> facts(order.size(), nullptr);
    std::vector<std::map<std::string, std::string>> kept(order.size());
    std::vector<std::optional<double>> exposures(order.size());
    std::vector<std::size_t> raw;
    for (std::size_t n = 0; n < order.size(); ++n) {
        const Frame& frame = frames[order[n]];
        const auto kind = frame.kind();
        const std::string kind_text =
            kind ? std::string(frame_kind_identifier(*kind)) : std::string("unknown");
        if (!frame.facts) {
            keys[n] = kind_text + "|unreadable";
        } else if (!kind) {
            keys[n] = kind_text;
        } else if (frame.master()) {
            keys[n] = kind_text + "|master|" + frame.path;
        } else {
            facts[n] = &*frame.facts;
            exposures[n] = frame.facts->exposure.value;
            raw.push_back(n);
        }
    }
    // The exposures of raw frames, taken as one within the group tolerance: each the shortest of
    // its run, among frames that agree in all else.
    const bool exact = options.group_exposure.kind == Tolerance::Kind::relative &&
                       options.group_exposure.value == 0.0;
    std::vector<std::string> exposure_keys(order.size());
    for (const std::size_t n : raw) {
        exposure_keys[n] = key_number(exposures[n]);
    }
    if (!exact) {
        std::map<std::string, std::vector<std::size_t>> by_rest;
        for (const std::size_t n : raw) {
            by_rest[raw_key(*frames[order[n]].kind(), *facts[n], std::string())].push_back(n);
        }
        for (auto& [rest, members] : by_rest) {
            std::vector<std::size_t> timed;
            for (const std::size_t n : members) {
                if (exposures[n]) {
                    timed.push_back(n);
                }
            }
            std::stable_sort(timed.begin(), timed.end(), [&](std::size_t a, std::size_t b) {
                return *exposures[a] < *exposures[b];
            });
            std::optional<double> first;
            for (const std::size_t n : timed) {
                if (!first || !options.group_exposure.within(*first, *exposures[n])) {
                    first = exposures[n];
                }
                exposures[n] = first;
                exposure_keys[n] = key_number(first);
            }
        }
    }
    for (const std::size_t n : raw) {
        keys[n] = raw_key(*frames[order[n]].kind(), *facts[n], exposure_keys[n]);
    }
    if (const std::vector<std::string> keywords = kept_apart_in(options, KeepApartScope::groups);
        !keywords.empty()) {
        keep_apart(keys, raw, facts, keywords, kept);
    }

    // Lights with a Bayer pattern, without colour filters and with each pattern that Debayer does
    // not know are apart where they would share a group: it treats them differently. Bayer lights
    // that begin at another colour stay together, as each is debayered by its own pattern.
    std::map<std::string, std::set<std::string>> filters;
    for (const std::size_t n : raw) {
        if (frames[order[n]].kind() == FrameKind::light) {
            filters[keys[n]].insert(colour_filters_of(*facts[n]));
        }
    }
    std::vector<std::string> told_apart(order.size());
    for (const std::size_t n : raw) {
        const auto group = filters.find(keys[n]);
        if (group != filters.end() && group->second.size() > 1) {
            told_apart[n] = colour_filters_of(*facts[n]);
            keys[n] += "|CFA=" + told_apart[n];
        }
    }

    struct Building {
        Group group;
        double temperature_sum = 0.0;
        int temperature_count = 0;
    };
    std::map<std::string, Building> building;
    for (std::size_t n = 0; n < order.size(); ++n) {
        const std::size_t index = order[n];
        const Frame& frame = frames[index];
        auto [found, inserted] = building.try_emplace(keys[n]);
        Building& entry = found->second;
        Group& group = entry.group;
        if (inserted) {
            group.key = keys[n];
            group.kind = frame.kind();
            group.master = frame.facts && frame.master();
            group.readable = frame.facts.has_value();
            if (frame.facts) {
                group.facts = *frame.facts;
                if (!frame.master() && group.kind) {
                    group.facts.exposure.value = exposures[n];
                }
            }
            group.kept_apart = kept[n];
            group.colour_filters = told_apart[n];
        }
        group.frames.push_back(index);
        if (!frame.facts) {
            continue;
        }
        const FrameFacts& own = *frame.facts;
        if (own.temperature) {
            const double degrees = *own.temperature;
            entry.temperature_sum += degrees;
            ++entry.temperature_count;
            group.lowest_temperature =
                std::min(group.lowest_temperature.value_or(degrees), degrees);
            group.highest_temperature =
                std::max(group.highest_temperature.value_or(degrees), degrees);
        }
        const auto named = kind_from_image_type(own.image_type);
        if (named && group.kind && *named != *group.kind) {
            if (group.other_image_type == 0) {
                group.other_image_type_text = own.image_type;
            }
            ++group.other_image_type;
        }
        group.exposure_from_file_name =
            group.exposure_from_file_name ||
            (own.exposure && own.exposure.source == ValueSource::file_name);
        if (!own.path_conflicts.empty()) {
            ++group.path_conflicts;
        }
    }

    std::vector<Group> groups;
    groups.reserve(building.size());
    for (auto& [key, entry] : building) {
        if (entry.temperature_count > 0) {
            entry.group.temperature = entry.temperature_sum / entry.temperature_count;
        }
        groups.push_back(std::move(entry.group));
    }
    // Masters by filter, exposure and file name: the night a master was made says little.
    const auto rank = [](const Group& group) {
        const auto kind = group.kind
                              ? std::find(frame_kinds.begin(), frame_kinds.end(), *group.kind) -
                                    frame_kinds.begin() + 1
                              : std::ptrdiff_t{0};
        const std::optional<CalendarDate> night = group.master ? std::nullopt : group.facts.night;
        return std::make_tuple(kind, !group.readable, group.master,
                               lower_text(group.facts.filter ? *group.facts.filter : ""),
                               !night.has_value(), night.value_or(CalendarDate{}),
                               group.facts.exposure.value.value_or(0.0));
    };
    std::stable_sort(groups.begin(), groups.end(), [&](const Group& a, const Group& b) {
        const auto ra = rank(a);
        const auto rb = rank(b);
        return ra != rb ? ra < rb : natural_less(a.key, b.key);
    });
    return groups;
}

std::string target_key(std::string_view name) {
    std::string key;
    std::size_t at = 0;
    while (at < name.size()) {
        const char32_t c = decode(name, at);
        if (counts_in_name(c)) {
            encode(folded(c), key);
        }
    }
    return key;
}

std::string target_name_of(const Frame& frame, const Group& group, const TargetNames& names) {
    if (const auto named = names.find(group.key);
        named != names.end() && !target_key(named->second).empty()) {
        return std::string(trim(named->second));
    }
    return frame.facts && frame.facts->object ? std::string(trim(*frame.facts->object))
                                              : std::string();
}

std::vector<Target> find_targets(const std::vector<Group>& groups, const std::vector<Frame>& frames,
                                 const TargetNames& names,
                                 const std::vector<std::size_t>& groups_used) {
    std::map<std::string, Target> by_key;
    for (std::size_t g = 0; g < groups.size(); ++g) {
        const Group& group = groups[g];
        if (group.kind != FrameKind::light || !group.readable) {
            continue;
        }
        if (!groups_used.empty() &&
            std::find(groups_used.begin(), groups_used.end(), g) == groups_used.end()) {
            continue;
        }
        for (const std::size_t f : group.frames) {
            const std::string name = target_name_of(frames[f], group, names);
            const std::string key = target_key(name);
            Target& target = by_key[key];
            if (target.frames.empty()) {
                target.key = key;
                target.name = key.empty() ? std::string() : name;
            }
            target.frames.push_back(f);
            if (target.groups.empty() || target.groups.back() != g) {
                target.groups.push_back(g);
            }
        }
    }
    std::vector<Target> targets;
    for (auto& [key, target] : by_key) {
        targets.push_back(std::move(target));
    }
    std::stable_sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) {
        if (a.key.empty() != b.key.empty()) {
            return b.key.empty();
        }
        return natural_less(a.name, b.name);
    });
    return targets;
}

std::vector<Stack> find_stacks(const Target& target, const std::vector<Frame>& frames,
                               const GroupingOptions& options) {
    const std::vector<std::string> keywords = kept_apart_in(options, KeepApartScope::stacks);
    const auto filter_of = [&frames](std::size_t frame) {
        const auto& facts = frames[frame].facts;
        return facts && facts->filter ? std::string(trim(*facts->filter)) : std::string();
    };
    const auto exposure_of = [&frames](std::size_t frame) {
        const auto& facts = frames[frame].facts;
        return facts ? facts->exposure.value : std::nullopt;
    };
    std::vector<Stack> stacks;
    for (const std::size_t frame : target.frames) {
        const std::string filter = filter_of(frame);
        const std::optional<double> exposure = exposure_of(frame);
        const auto fits = [&](const Stack& stack) {
            if (!same_text_ignoring_case(stack.filter, filter)) {
                return false;
            }
            if (options.stack_exposure.kind == Tolerance::Kind::any) {
                return true;
            }
            if (!stack.exposure || !exposure) {
                return !stack.exposure && !exposure;
            }
            return options.stack_exposure.within(*stack.exposure, *exposure);
        };
        const auto found = std::find_if(stacks.begin(), stacks.end(), fits);
        if (found != stacks.end()) {
            found->frames.push_back(frame);
        } else {
            Stack stack;
            stack.filter = filter;
            stack.exposure = exposure;
            stack.frames.push_back(frame);
            stacks.push_back(std::move(stack));
        }
    }
    // The keywords kept apart in stacks split them further, as they split groups.
    if (!keywords.empty()) {
        std::vector<Stack> split;
        for (Stack& stack : stacks) {
            std::vector<std::string> keys(stack.frames.size());
            std::vector<const FrameFacts*> facts(stack.frames.size());
            std::vector<std::size_t> members(stack.frames.size());
            std::vector<std::map<std::string, std::string>> kept(stack.frames.size());
            for (std::size_t i = 0; i < stack.frames.size(); ++i) {
                facts[i] = &*frames[stack.frames[i]].facts;
                members[i] = i;
            }
            keep_apart(keys, members, facts, keywords, kept);
            std::map<std::string, std::size_t> place;
            for (std::size_t i = 0; i < stack.frames.size(); ++i) {
                const auto [found, inserted] = place.try_emplace(keys[i], split.size());
                if (inserted) {
                    Stack part;
                    part.filter = stack.filter;
                    part.exposure = stack.exposure;
                    part.kept_apart = kept[i];
                    split.push_back(std::move(part));
                }
                split[found->second].frames.push_back(stack.frames[i]);
            }
        }
        stacks = std::move(split);
    }
    // As groups do, stacks keep lights apart whose registered images do not fit each other: those
    // of a Bayer pattern have three channels as those in colour do, the others one.
    std::vector<Stack> uniform;
    for (Stack& stack : stacks) {
        std::map<std::string, std::vector<std::size_t>> by_filters;
        for (const std::size_t frame : stack.frames) {
            const auto& facts = frames[frame].facts;
            by_filters[facts ? colour_filters_of(*facts) : std::string()].push_back(frame);
        }
        if (const auto bayer = by_filters.find("Bayer"); bayer != by_filters.end()) {
            if (const auto colour = by_filters.find("RGB"); colour != by_filters.end()) {
                bayer->second.insert(bayer->second.end(), colour->second.begin(),
                                     colour->second.end());
                std::sort(bayer->second.begin(), bayer->second.end(),
                          [&](std::size_t a, std::size_t b) {
                              const auto& of = stack.frames;
                              return std::find(of.begin(), of.end(), a) <
                                     std::find(of.begin(), of.end(), b);
                          });
                by_filters.erase(colour);
            }
        }
        if (by_filters.size() < 2) {
            uniform.push_back(std::move(stack));
            continue;
        }
        for (auto& [filters, members] : by_filters) {
            Stack part;
            part.filter = stack.filter;
            part.exposure = stack.exposure;
            part.kept_apart = stack.kept_apart;
            part.colour_filters = filters;
            part.frames = std::move(members);
            uniform.push_back(std::move(part));
        }
    }
    stacks = std::move(uniform);
    std::stable_sort(stacks.begin(), stacks.end(), [](const Stack& a, const Stack& b) {
        if (!same_text_ignoring_case(a.filter, b.filter)) {
            return natural_less(lower_text(a.filter), lower_text(b.filter));
        }
        return a.exposure.value_or(0.0) < b.exposure.value_or(0.0);
    });
    for (Stack& stack : stacks) {
        std::set<CalendarDate> nights;
        for (const std::size_t frame : stack.frames) {
            if (frames[frame].facts && frames[frame].facts->night) {
                nights.insert(*frames[frame].facts->night);
            }
        }
        stack.nights.assign(nights.begin(), nights.end());
        stack.key = target.key + "|" + stack.filter + "|" + key_number(stack.exposure);
        for (const auto& [keyword, value] : stack.kept_apart) {
            stack.key += "|" + keyword + "=" + value;
        }
        if (!stack.colour_filters.empty()) {
            stack.key += "|CFA=" + stack.colour_filters;
        }
    }
    return stacks;
}

std::string group_title(const Group& group, const std::vector<Frame>& frames) {
    if (!group.kind) {
        return group.readable ? "Kind unknown" : "Files that cannot be read";
    }
    if (!group.readable) {
        return "Files that cannot be read";
    }
    if (group.master && !group.frames.empty()) {
        return std::string(file_name_of(frames[group.frames.front()].path));
    }
    std::vector<std::string> parts;
    const FrameFacts& facts = group.facts;
    const bool by_filter = group.kind == FrameKind::flat || group.kind == FrameKind::light;
    if (by_filter) {
        parts.push_back(facts.filter && !facts.filter->empty() ? *facts.filter : "no filter");
    }
    if (group.kind != FrameKind::bias && facts.exposure) {
        parts.push_back(number_text(*facts.exposure) + " s");
    }
    if (by_filter && facts.night) {
        parts.push_back(facts.night->text());
    }
    for (const auto& [keyword, value] : group.kept_apart) {
        parts.push_back(keyword + " " + value);
    }
    if (!group.colour_filters.empty()) {
        parts.push_back("CFA " + group.colour_filters);
    }
    if (parts.empty()) {
        parts.emplace_back("Bias frames");
    }
    std::string title;
    for (const std::string& part : parts) {
        title += title.empty() ? part : " · " + part;
    }
    return title;
}

std::string number_text(double value) {
    std::array<char, 64> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value,
                                            std::chars_format::general, 6);
    if (error != std::errc{}) {
        return {};
    }
    return {buffer.data(), end};
}

} // namespace starbench::preprocessing
