// SPDX-License-Identifier: GPL-3.0-or-later

// Implemented from the FITS Standard 4.0 and the XISF 1.0 Specification; see
// starbench/header_keywords.h for the sections used.

#include "io/fits_format.h"
#include "io/header_text.h"
#include "text/number_text.h"

#include <starbench/colour_profile.h>
#include <starbench/common_area.h>
#include <starbench/field_matching.h>
#include <starbench/frame_weight.h>
#include <starbench/header_keywords.h>
#include <starbench/psf_signal.h>
#include <starbench/sky_mosaic.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace starbench {

namespace {

using detail::trim;
using detail::trim_right;

bool is_ascii_text(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) { return c >= ' ' && c <= '~'; });
}

bool is_name_character(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
           c == '_';
}

/// Reserved keywords whose string values the writers never continue (4.2.1.2).
bool is_single_record_string(std::string_view name) {
    static constexpr std::array<std::string_view, 11> reserved{
        "DATE",   "ORIGIN", "DATE-OBS", "TELESCOP", "INSTRUME", "OBSERVER",
        "OBJECT", "AUTHOR", "REFERENC", "BUNIT",    "EXTNAME"};
    return std::find(reserved.begin(), reserved.end(), name) != reserved.end();
}

std::string shown_name(std::string_view name) {
    return name.empty() ? std::string("the blank name") : std::string(name);
}

std::string reference_text(const KeywordReference& reference) {
    std::string text = reference.name.empty() ? std::string("''") : reference.name;
    if (reference.occurrence != 0) {
        text += "#" + std::to_string(reference.occurrence);
    }
    return text;
}

std::string_view verb_of(HeaderEditKind kind) {
    switch (kind) {
    case HeaderEditKind::set:
        return "set";
    case HeaderEditKind::add:
        return "add";
    case HeaderEditKind::remove:
        return "remove";
    case HeaderEditKind::rename:
        return "rename";
    case HeaderEditKind::move:
        return "move";
    }
    return "set";
}

std::string place_text(HeaderPlace place, const KeywordReference& anchor) {
    switch (place) {
    case HeaderPlace::end:
        return "at end";
    case HeaderPlace::start:
        return "at start";
    case HeaderPlace::before:
        return "before " + reference_text(anchor);
    case HeaderPlace::after:
        return "after " + reference_text(anchor);
    }
    return "at end";
}

/// The quoted form of a text, quotes inside doubled.
std::string in_quotes(std::string_view text) {
    std::string result = "'";
    for (const char c : text) {
        result += c;
        if (c == '\'') {
            result += '\'';
        }
    }
    return result + "'";
}

std::optional<std::string> name_problem(std::string_view name, std::string_view role) {
    if (!normal_keyword_name(name)) {
        return std::string(role) + " '" + std::string(name) +
               "' is no keyword name: a name has at most eight characters, the letters A to Z, "
               "the digits 0 to 9, '-' and '_' (FITS Standard 4.0, 4.1.2.1)";
    }
    const std::string upper = *normal_keyword_name(name);
    if (written_by_writers(upper)) {
        return written_by_writers_reason(upper);
    }
    return std::nullopt;
}

std::optional<std::string> text_problem(std::string_view text, std::string_view what) {
    if (!is_ascii_text(text)) {
        return std::string(what) +
               " may hold only the ASCII characters from space to '~' (FITS Standard 4.0, "
               "4.1.2.3): no letters with accents, no other alphabets, no tabs or line ends";
    }
    return std::nullopt;
}

std::optional<std::string> value_problem(std::string_view name, const HeaderValue& value) {
    if (const auto* real = std::get_if<double>(&value)) {
        if (!std::isfinite(*real)) {
            return "the value of " + shown_name(name) + " is not a finite number";
        }
    } else if (const auto* text = std::get_if<std::string>(&value)) {
        if (auto problem = text_problem(*text, "the value of " + shown_name(name))) {
            return problem;
        }
        const std::string_view kept = trim_right(*text);
        const auto quotes = static_cast<std::size_t>(std::count(kept.begin(), kept.end(), '\''));
        if (is_single_record_string(name) && kept.size() + quotes > max_single_record_string_size) {
            return "the value of " + std::string(name) +
                   " has more than 68 characters (a quote counts twice); the Standard reserves "
                   "this keyword and does not let its value continue over further records "
                   "(FITS Standard 4.0, 4.2.1.1 and 4.2.1.2)";
        }
    }
    return std::nullopt;
}

/// The keyword as an edit leaves it: a string without trailing spaces (4.2.1.1), a comment
/// without spaces at its ends, commentary text without trailing spaces, as a file gives them back.
void normalise(HeaderKeyword& keyword) {
    if (is_text_record_name(keyword.name)) {
        keyword.value = std::monostate{};
        keyword.comment = std::string(trim_right(keyword.comment));
        return;
    }
    if (auto* text = std::get_if<std::string>(&keyword.value)) {
        *text = std::string(trim_right(*text));
    }
    keyword.comment = std::string(trim(keyword.comment));
}

/// Why the keyword would not come back from a FITS file as it is held; nothing when it does.
std::optional<std::string> record_problem(const HeaderKeyword& keyword) {
    if (keyword.name.empty() && keyword.comment.empty()) {
        return "a record with the blank name and no text is not written to a file";
    }
    const auto back = detail::read_fits_keyword_records(detail::fits_keyword_records(keyword));
    if (back.size() == 1 && back.front() == keyword) {
        return std::nullopt;
    }
    if (is_text_record_name(keyword.name)) {
        return "the text of " + shown_name(keyword.name) + " does not fit into one record";
    }
    if (detail::fits_keyword_records(keyword).size() > 80) {
        return "the comment of " + keyword.name +
               " is continued over CONTINUE records with the value, which split it at spaces "
               "and join the pieces with one space: it comes back as it is only with single "
               "spaces between words of at most 64 characters";
    }
    // The longest comment that fits, for the message.
    HeaderKeyword probe = keyword;
    std::size_t room = 0;
    for (std::size_t size = 1; size <= 80; ++size) {
        probe.comment.assign(size, 'x');
        const auto probed = detail::read_fits_keyword_records(detail::fits_keyword_records(probe));
        if (probed.size() != 1 || !(probed.front() == probe)) {
            break;
        }
        room = size;
    }
    if (room == 0) {
        return "no comment fits into the record of " + keyword.name +
               " after its value; clear the comment with '/' (FITS Standard 4.0, 4.1.2.3)";
    }
    return "the comment of " + keyword.name + " has " + std::to_string(keyword.comment.size()) +
           " characters, and only " + std::to_string(room) +
           " fit into its record after the value (FITS Standard 4.0, 4.1.2.3)";
}

// --- Reading the text form ----------------------------------------------------------------------

class LineReader {
  public:
    explicit LineReader(std::string_view line) : line_(line) {}

    void skip_spaces() {
        while (at_ < line_.size() && (line_[at_] == ' ' || line_[at_] == '\t')) {
            ++at_;
        }
    }
    [[nodiscard]] bool done() {
        skip_spaces();
        return at_ >= line_.size();
    }
    [[nodiscard]] std::size_t position() const { return at_; }
    [[nodiscard]] char peek() {
        skip_spaces();
        return at_ < line_.size() ? line_[at_] : '\0';
    }

    /// A word of letters (a verb or a place word), in lower case.
    std::string word() {
        skip_spaces();
        std::string result;
        while (at_ < line_.size() && is_name_character(line_[at_])) {
            const char c = line_[at_++];
            result += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }
        return result;
    }

    /// Whether the next word is the given one (lower case); takes it if so.
    bool take_word(std::string_view expected) {
        const std::size_t saved = at_;
        if (word() == expected) {
            return true;
        }
        at_ = saved;
        return false;
    }

    /// NAME or '' (the blank name), followed by #n; throws a message.
    KeywordReference reference() {
        skip_spaces();
        KeywordReference result;
        if (line_.substr(at_).starts_with("''")) {
            at_ += 2;
        } else {
            const std::size_t start = at_;
            while (at_ < line_.size() && line_[at_] != ' ' && line_[at_] != '\t' &&
                   line_[at_] != '#' && line_[at_] != '=' && line_[at_] != '/' &&
                   line_[at_] != '\'') {
                ++at_;
            }
            const std::string_view name = line_.substr(start, at_ - start);
            if (name.empty()) {
                throw Problem{"a keyword name is missing", start};
            }
            const auto normal = normal_keyword_name(name);
            if (!normal || normal->empty()) {
                throw Problem{*name_problem(name, "the name"), start};
            }
            result.name = *normal;
        }
        if (at_ < line_.size() && line_[at_] == '#') {
            const std::size_t start = ++at_;
            while (at_ < line_.size() && detail::is_digit(line_[at_])) {
                ++at_;
            }
            const auto number = detail::parse_integer(line_.substr(start, at_ - start));
            if (!number || *number < 1) {
                throw Problem{"after '#' comes the number of the record among those of its name, "
                              "from 1",
                              start};
            }
            result.occurrence = static_cast<std::size_t>(*number);
        }
        return result;
    }

    /// A text in quotes, quotes inside doubled.
    std::string quoted_text() {
        skip_spaces();
        if (at_ >= line_.size() || line_[at_] != '\'') {
            throw Problem{"the text of a commentary record goes in quotes: 'text'", at_};
        }
        const std::size_t start = at_++;
        std::string text;
        while (true) {
            if (at_ >= line_.size()) {
                throw Problem{"the text in quotes is not closed", start};
            }
            if (line_[at_] == '\'') {
                if (at_ + 1 < line_.size() && line_[at_ + 1] == '\'') {
                    text += '\'';
                    at_ += 2;
                    continue;
                }
                ++at_;
                return text;
            }
            text += line_[at_++];
        }
    }

    /// "= VALUE" (if there) and "/ COMMENT" (if there).
    void value_and_comment(HeaderEdit& edit) {
        skip_spaces();
        if (at_ < line_.size() && line_[at_] == '=') {
            ++at_;
            skip_spaces();
            const std::size_t start = at_;
            bool in_quotes = false;
            while (at_ < line_.size() && (in_quotes || line_[at_] != '/')) {
                if (line_[at_] == '\'') {
                    in_quotes = !in_quotes;
                }
                ++at_;
            }
            HeaderValueReading reading = read_header_value(line_.substr(start, at_ - start));
            if (!reading.value) {
                throw Problem{reading.problem, start};
            }
            edit.value = std::move(reading.value);
        }
        skip_spaces();
        if (at_ < line_.size() && line_[at_] == '/') {
            ++at_;
            edit.comment = std::string(trim(line_.substr(at_)));
            at_ = line_.size();
        }
    }

    /// A place: at start, at end, before REF, after REF; nothing if none follows.
    bool place(HeaderEdit& edit) {
        const std::size_t saved = at_;
        const std::string first = word();
        if (first == "at") {
            const std::size_t where = at_;
            const std::string second = word();
            if (second == "start") {
                edit.place = HeaderPlace::start;
            } else if (second == "end") {
                edit.place = HeaderPlace::end;
            } else {
                throw Problem{"after 'at' comes 'start' or 'end'", where};
            }
            return true;
        }
        if (first == "before" || first == "after") {
            edit.place = first == "before" ? HeaderPlace::before : HeaderPlace::after;
            edit.anchor = reference();
            return true;
        }
        at_ = saved;
        return false;
    }

    struct Problem {
        std::string message;
        std::size_t offset = 0;
    };

  private:
    std::string_view line_;
    std::size_t at_ = 0;
};

HeaderEdit read_edit(LineReader& reader) {
    HeaderEdit edit;
    reader.skip_spaces();
    const std::size_t verb_start = reader.position();
    const std::string verb = reader.word();
    if (verb == "set") {
        edit.kind = HeaderEditKind::set;
    } else if (verb == "add") {
        edit.kind = HeaderEditKind::add;
    } else if (verb == "remove") {
        edit.kind = HeaderEditKind::remove;
    } else if (verb == "rename") {
        edit.kind = HeaderEditKind::rename;
    } else if (verb == "move") {
        edit.kind = HeaderEditKind::move;
    } else {
        throw LineReader::Problem{"an edit starts with set, add, remove, rename or move",
                                  verb_start};
    }
    reader.skip_spaces();
    const std::size_t name_start = reader.position();
    edit.keyword = reader.reference();
    const bool text_record = is_text_record_name(edit.keyword.name);
    switch (edit.kind) {
    case HeaderEditKind::set:
        if (text_record) {
            edit.comment = reader.quoted_text();
        } else {
            reader.value_and_comment(edit);
            if (!edit.value && !edit.comment) {
                throw LineReader::Problem{"set needs '= VALUE', '/ COMMENT' or both", name_start};
            }
        }
        break;
    case HeaderEditKind::add:
        if (edit.keyword.occurrence != 0) {
            throw LineReader::Problem{"a new record has no number yet: leave out '#'", name_start};
        }
        reader.place(edit);
        if (text_record) {
            edit.comment = reader.quoted_text();
        } else {
            if (reader.peek() != '=') {
                throw LineReader::Problem{"add needs '= VALUE' (nothing after '=' for an "
                                          "undefined value)",
                                          reader.position()};
            }
            reader.value_and_comment(edit);
        }
        break;
    case HeaderEditKind::remove:
        break;
    case HeaderEditKind::rename: {
        if (!reader.take_word("to")) {
            throw LineReader::Problem{"rename NAME to NEWNAME", reader.position()};
        }
        const KeywordReference target = reader.reference();
        if (target.occurrence != 0) {
            throw LineReader::Problem{"the new name has no '#'", reader.position()};
        }
        edit.new_name = target.name;
        break;
    }
    case HeaderEditKind::move:
        if (!reader.place(edit)) {
            throw LineReader::Problem{"move NAME at start, at end, before NAME or after NAME",
                                      reader.position()};
        }
        break;
    }
    if (!reader.done()) {
        throw LineReader::Problem{"unexpected text at the end of the edit", reader.position()};
    }
    return edit;
}

// --- Applying edits -----------------------------------------------------------------------------

struct Records {
    std::vector<HeaderKeyword> keywords;
    std::vector<HeaderRecordOrigin> origins;
    /// The index of the edit that runs.
    std::size_t edit = 0;

    /// The indices of the records of the name.
    [[nodiscard]] std::vector<std::size_t> of(std::string_view name) const {
        std::vector<std::size_t> result;
        for (std::size_t i = 0; i < keywords.size(); ++i) {
            if (keywords[i].name == name) {
                result.push_back(i);
            }
        }
        return result;
    }

    /// The index of the record; nothing if the header has no such record.
    [[nodiscard]] std::optional<std::size_t> find(const KeywordReference& reference) const {
        const auto indices = of(reference.name);
        const std::size_t n = reference.occurrence == 0 ? 1 : reference.occurrence;
        if (indices.size() < n) {
            return std::nullopt;
        }
        return indices[n - 1];
    }

    void insert(std::size_t at, HeaderKeyword keyword, HeaderRecordOrigin origin) {
        keywords.insert(keywords.begin() + static_cast<std::ptrdiff_t>(at), std::move(keyword));
        origins.insert(origins.begin() + static_cast<std::ptrdiff_t>(at), origin);
    }

    void erase(std::size_t at) {
        keywords.erase(keywords.begin() + static_cast<std::ptrdiff_t>(at));
        origins.erase(origins.begin() + static_cast<std::ptrdiff_t>(at));
    }
};

std::string missing(const Records& records, const KeywordReference& reference) {
    const std::size_t count = records.of(reference.name).size();
    if (count == 0 || reference.occurrence == 0) {
        return "the header has no " + shown_name(reference.name);
    }
    return "the header has " + std::to_string(count) + " record" + (count == 1 ? "" : "s") +
           " of " + shown_name(reference.name) + ", not " + std::to_string(reference.occurrence);
}

/// The index where a record goes; throws a message when the anchor is not there.
std::size_t place_index(const Records& records, HeaderPlace place, const KeywordReference& anchor) {
    switch (place) {
    case HeaderPlace::start:
        return 0;
    case HeaderPlace::end:
        return records.keywords.size();
    case HeaderPlace::before:
    case HeaderPlace::after:
        break;
    }
    const auto index = records.find(anchor);
    if (!index) {
        throw missing(records, anchor);
    }
    return place == HeaderPlace::before ? *index : *index + 1;
}

bool holds_value(std::string_view name) { return !is_text_record_name(name); }

void check_unique(const Records& records, std::string_view name) {
    if (holds_value(name) && !records.of(name).empty()) {
        throw std::string(name) +
            " is in the header already, and only commentary keywords may appear more than "
            "once; use set to change it";
    }
}

void check_record(const HeaderKeyword& keyword) {
    if (auto problem = record_problem(keyword)) {
        throw std::move(*problem);
    }
}

/// As check_record, for an edit of the record held that does not give a comment. Where held did not
/// fit already, the comment is left out of the check: it stays as it is, and the FITS writer cuts
/// it as it does without the edit.
void check_edited_record(const HeaderKeyword& held, HeaderKeyword keyword) {
    if (!is_text_record_name(keyword.name) && record_problem(held)) {
        keyword.comment.clear();
    }
    check_record(keyword);
}

void apply_edit(Records& records, const HeaderEdit& given) {
    HeaderEdit edit = given;
    edit.keyword.name = *normal_keyword_name(edit.keyword.name);
    edit.anchor.name = normal_keyword_name(edit.anchor.name).value_or(edit.anchor.name);
    switch (edit.kind) {
    case HeaderEditKind::set: {
        const auto index = records.find(edit.keyword);
        if (!index) {
            if (edit.keyword.occurrence != 0) {
                throw missing(records, edit.keyword);
            }
            if (holds_value(edit.keyword.name) && !edit.value) {
                throw "the header has no " + edit.keyword.name +
                    "; give it a value to add it ('= VALUE')";
            }
            HeaderKeyword keyword{edit.keyword.name, edit.value.value_or(HeaderValue{}),
                                  edit.comment.value_or(std::string())};
            normalise(keyword);
            check_record(keyword);
            records.insert(records.keywords.size(), std::move(keyword),
                           HeaderRecordOrigin{.source = std::nullopt, .added_by = records.edit});
            return;
        }
        HeaderKeyword keyword = records.keywords[*index];
        if (holds_value(keyword.name) && edit.value) {
            keyword.value = *edit.value;
        }
        if (edit.comment) {
            keyword.comment = *edit.comment;
        }
        normalise(keyword);
        if (keyword == records.keywords[*index]) {
            return;
        }
        if (edit.comment) {
            check_record(keyword);
        } else {
            check_edited_record(records.keywords[*index], keyword);
        }
        records.keywords[*index] = std::move(keyword);
        records.origins[*index].changed = true;
        return;
    }
    case HeaderEditKind::add: {
        check_unique(records, edit.keyword.name);
        const std::size_t at = place_index(records, edit.place, edit.anchor);
        HeaderKeyword keyword{edit.keyword.name, edit.value.value_or(HeaderValue{}),
                              edit.comment.value_or(std::string())};
        normalise(keyword);
        check_record(keyword);
        records.insert(at, std::move(keyword),
                       HeaderRecordOrigin{.source = std::nullopt, .added_by = records.edit});
        return;
    }
    case HeaderEditKind::remove: {
        if (edit.keyword.occurrence == 0) {
            const auto indices = records.of(edit.keyword.name);
            for (auto i = indices.rbegin(); i != indices.rend(); ++i) {
                records.erase(*i);
            }
        } else if (const auto index = records.find(edit.keyword)) {
            records.erase(*index);
        }
        return;
    }
    case HeaderEditKind::rename: {
        const auto index = records.find(edit.keyword);
        if (!index) {
            throw missing(records, edit.keyword);
        }
        const std::string new_name = *normal_keyword_name(edit.new_name);
        if (new_name == records.keywords[*index].name) {
            return;
        }
        check_unique(records, new_name);
        HeaderKeyword keyword = records.keywords[*index];
        keyword.name = new_name;
        normalise(keyword);
        check_edited_record(records.keywords[*index], keyword);
        records.keywords[*index] = std::move(keyword);
        records.origins[*index].changed = true;
        return;
    }
    case HeaderEditKind::move: {
        const auto index = records.find(edit.keyword);
        if (!index) {
            throw missing(records, edit.keyword);
        }
        // The anchor is the record of the header as it is before the move.
        std::size_t at = edit.place == HeaderPlace::start ? 0 : records.keywords.size() - 1;
        if (edit.place == HeaderPlace::before || edit.place == HeaderPlace::after) {
            const auto anchor = records.find(edit.anchor);
            if (!anchor) {
                throw missing(records, edit.anchor);
            }
            if (*anchor == *index) {
                throw std::string("a record cannot move next to itself");
            }
            const std::size_t without = *anchor > *index ? *anchor - 1 : *anchor;
            at = edit.place == HeaderPlace::before ? without : without + 1;
        }
        HeaderKeyword keyword = records.keywords[*index];
        HeaderRecordOrigin origin = records.origins[*index];
        records.erase(*index);
        if (at == *index) {
            records.insert(at, std::move(keyword), origin);
            return;
        }
        origin.moved = true;
        records.insert(at, std::move(keyword), origin);
        return;
    }
    }
}

/// The world coordinate keywords of a header and their values, sorted, for comparison.
std::vector<std::pair<std::string, HeaderValue>>
solution_keywords(const std::vector<HeaderKeyword>& keywords) {
    std::vector<std::pair<std::string, HeaderValue>> result;
    for (const HeaderKeyword& keyword : keywords) {
        if (is_world_coordinate_keyword(keyword.name)) {
            result.emplace_back(keyword.name, keyword.value);
        }
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    return result;
}

/// The first world coordinate keyword whose records differ between the two lists.
std::string first_difference(const std::vector<std::pair<std::string, HeaderValue>>& before,
                             const std::vector<std::pair<std::string, HeaderValue>>& after) {
    const std::size_t common = std::min(before.size(), after.size());
    for (std::size_t i = 0; i < common; ++i) {
        if (!(before[i] == after[i])) {
            return std::min(before[i].first, after[i].first);
        }
    }
    return before.size() > common ? before[common].first : after[common].first;
}

std::string number_text(double value) { return detail::shortest_real_text(value); }

// --- Properties ---------------------------------------------------------------------------------

constexpr std::size_t shown_elements = 8;
constexpr std::size_t shown_characters = 200;

std::string list_text(const std::vector<double>& values) {
    std::string text;
    for (std::size_t i = 0; i < values.size() && i < shown_elements; ++i) {
        text += (i == 0 ? "" : ", ") + number_text(values[i]);
    }
    if (values.size() > shown_elements) {
        text += ", ...";
    }
    return text;
}

std::string matrix_text(const std::vector<std::vector<double>>& rows) {
    std::string text;
    std::size_t shown = 0;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        text += r == 0 ? "[" : " [";
        for (std::size_t c = 0; c < rows[r].size(); ++c) {
            if (shown == shown_elements) {
                return text + "...]";
            }
            text += (c == 0 ? "" : ", ") + number_text(rows[r][c]);
            ++shown;
        }
        text += "]";
    }
    return text;
}

void add_polynomial(std::vector<ImageProperty>& properties, std::string_view identifier,
                    std::string_view what, const SipPolynomial& polynomial) {
    if (polynomial.empty()) {
        return;
    }
    const int size = polynomial.order() + 1;
    std::vector<std::vector<double>> rows(static_cast<std::size_t>(size));
    for (int p = 0; p < size; ++p) {
        for (int q = 0; q < size; ++q) {
            rows[static_cast<std::size_t>(p)].push_back(polynomial.coefficient(p, q));
        }
    }
    properties.push_back({std::string(identifier), "F64Matrix",
                          std::to_string(size) + "x" + std::to_string(size), matrix_text(rows),
                          std::string(what) + " of order " + std::to_string(polynomial.order()) +
                              ": the coefficient of u^p v^q in row p, column q (SIP convention)"});
}

} // namespace

bool is_text_record_name(std::string_view name) {
    return detail::is_commentary_name(name) || name == "HIERARCH";
}

std::optional<std::string> normal_keyword_name(std::string_view name) {
    if (name.empty()) {
        return std::string();
    }
    if (name.size() > detail::max_keyword_name_size ||
        !std::all_of(name.begin(), name.end(), is_name_character)) {
        return std::nullopt;
    }
    return detail::to_upper_ascii(name);
}

std::string header_value_text(const HeaderValue& value) {
    return std::visit(
        [](const auto& v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                return "";
            } else if constexpr (std::is_same_v<T, bool>) {
                return v ? "T" : "F";
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                return detail::integer_text(v);
            } else if constexpr (std::is_same_v<T, double>) {
                return detail::format_real(v);
            } else {
                return in_quotes(v);
            }
        },
        value);
}

HeaderValueReading read_header_value(std::string_view text) {
    const std::string_view value = trim(text);
    HeaderValueReading reading;
    if (value.empty()) {
        reading.value = std::monostate{};
        return reading;
    }
    if (value.front() == '\'') {
        std::string result;
        std::size_t i = 1;
        while (true) {
            if (i >= value.size()) {
                reading.problem = "the text in quotes is not closed";
                return reading;
            }
            if (value[i] == '\'') {
                if (i + 1 < value.size() && value[i + 1] == '\'') {
                    result += '\'';
                    i += 2;
                    continue;
                }
                break;
            }
            result += value[i++];
        }
        if (i + 1 != value.size()) {
            reading.problem = "there is text after the closing quote; a quote inside a text is "
                              "written twice ('')";
            return reading;
        }
        reading.value = std::move(result);
        return reading;
    }
    if (value == "T" || value == "t") {
        reading.value = true;
    } else if (value == "F" || value == "f") {
        reading.value = false;
    } else if (const auto integer = detail::parse_integer(value)) {
        reading.value = *integer;
    } else if (const auto real = detail::parse_real(value)) {
        reading.value = *real;
    } else if (!value.empty() && (detail::is_digit(value.back()) || value.front() == '-' ||
                                  value.front() == '+' || detail::is_digit(value.front()))) {
        reading.problem = "'" + std::string(value) +
                          "' is no number of a header: an integer within 64 bits, or a finite "
                          "real number such as 1.5, -2E-3 or 4.0D+2";
    } else {
        reading.problem = "'" + std::string(value) + "' is no value: a text goes in quotes ('" +
                          std::string(value) +
                          "'), a logical value is T or F, a number is written with digits";
    }
    return reading;
}

std::optional<std::string> header_edit_problem(const HeaderEdit& edit) {
    if (auto problem = name_problem(edit.keyword.name, "the name")) {
        return problem;
    }
    const std::string name = *normal_keyword_name(edit.keyword.name);
    const bool text_record = is_text_record_name(name);
    if (edit.kind == HeaderEditKind::move || edit.kind == HeaderEditKind::add) {
        if (edit.place == HeaderPlace::before || edit.place == HeaderPlace::after) {
            if (auto problem = name_problem(edit.anchor.name, "the name")) {
                return problem;
            }
        }
    }
    switch (edit.kind) {
    case HeaderEditKind::set:
    case HeaderEditKind::add:
        if (edit.kind == HeaderEditKind::add && edit.keyword.occurrence != 0) {
            return "a new record has no number yet";
        }
        if (text_record) {
            if (edit.value && !std::holds_alternative<std::monostate>(*edit.value)) {
                return shown_name(name) + " holds text, not a value";
            }
            if (!edit.comment) {
                return "the text of " + shown_name(name) + " is missing";
            }
            if (auto problem = text_problem(*edit.comment, "the text of " + shown_name(name))) {
                return problem;
            }
            if (trim_right(*edit.comment).size() > max_commentary_text_size) {
                return "the text of " + shown_name(name) + " has " +
                       std::to_string(trim_right(*edit.comment).size()) +
                       " characters; one record holds at most 72 (FITS Standard 4.0, 4.4.2.4)";
            }
            if (name.empty() && trim_right(*edit.comment).empty()) {
                return std::string(
                    "a record with the blank name and no text is not written to a file");
            }
            return std::nullopt;
        }
        if (name.empty()) {
            return std::string("a keyword with a value needs a name");
        }
        if (edit.kind == HeaderEditKind::add && !edit.value) {
            return "the value of " + name + " is missing";
        }
        if (!edit.value && !edit.comment) {
            return "set " + name + " gives neither a value nor a comment";
        }
        if (edit.value) {
            if (auto problem = value_problem(name, *edit.value)) {
                return problem;
            }
        }
        if (edit.comment) {
            if (auto problem = text_problem(*edit.comment, "the comment of " + name)) {
                return problem;
            }
        }
        return std::nullopt;
    case HeaderEditKind::remove:
    case HeaderEditKind::move:
        return std::nullopt;
    case HeaderEditKind::rename: {
        if (edit.new_name.empty() && !text_record) {
            return "the new name of " + name + " is missing";
        }
        if (auto problem = name_problem(edit.new_name, "the new name")) {
            return problem;
        }
        const std::string new_name = *normal_keyword_name(edit.new_name);
        if (is_text_record_name(new_name) != text_record) {
            return text_record ? shown_name(name) + " holds text and cannot become " +
                                     shown_name(new_name) + ", which holds a value"
                               : name + " holds a value and cannot become " + shown_name(new_name) +
                                     ", which holds text";
        }
        return std::nullopt;
    }
    }
    return std::nullopt;
}

HeaderEditsReading read_header_edits(std::string_view text) {
    HeaderEditsReading reading;
    std::size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(start, end - start);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (!trim(line).empty()) {
            LineReader reader(line);
            try {
                HeaderEdit edit = read_edit(reader);
                if (auto problem = header_edit_problem(edit)) {
                    reading.problem = std::move(*problem);
                    reading.offset = start + line.find_first_not_of(" \t");
                    return reading;
                }
                reading.edits.push_back(std::move(edit));
            } catch (const LineReader::Problem& problem) {
                reading.problem = problem.message;
                reading.offset = start + problem.offset;
                return reading;
            }
        }
        if (end == text.size()) {
            break;
        }
        start = end + 1;
    }
    return reading;
}

std::string header_edit_text(const HeaderEdit& given) {
    HeaderEdit edit = given;
    edit.keyword.name = normal_keyword_name(edit.keyword.name).value_or(edit.keyword.name);
    edit.anchor.name = normal_keyword_name(edit.anchor.name).value_or(edit.anchor.name);
    std::string text = std::string(verb_of(edit.kind)) + " " + reference_text(edit.keyword);
    const bool text_record = is_text_record_name(edit.keyword.name);
    switch (edit.kind) {
    case HeaderEditKind::add:
        if (edit.place != HeaderPlace::end) {
            text += " " + place_text(edit.place, edit.anchor);
        }
        [[fallthrough]];
    case HeaderEditKind::set:
        if (text_record) {
            text += " " + in_quotes(edit.comment.value_or(std::string()));
        } else {
            if (edit.value) {
                const std::string value = header_value_text(*edit.value);
                text += value.empty() ? " =" : " = " + value;
            }
            if (edit.comment) {
                text += edit.comment->empty() ? " /" : " / " + *edit.comment;
            }
        }
        break;
    case HeaderEditKind::remove:
        break;
    case HeaderEditKind::rename:
        text += " to " + (edit.new_name.empty()
                              ? std::string("''")
                              : normal_keyword_name(edit.new_name).value_or(edit.new_name));
        break;
    case HeaderEditKind::move:
        text += " " + place_text(edit.place, edit.anchor);
        break;
    }
    return text;
}

std::string header_edits_text(std::span<const HeaderEdit> edits) {
    std::string text;
    for (const HeaderEdit& edit : edits) {
        text += header_edit_text(edit) + "\n";
    }
    return text;
}

std::string header_edits_summary(std::span<const HeaderEdit> edits) {
    const auto short_text = [](const HeaderEdit& edit) {
        const std::string name = normal_keyword_name(edit.keyword.name).value_or(edit.keyword.name);
        return std::string(verb_of(edit.kind)) + " " + (name.empty() ? std::string("''") : name);
    };
    if (edits.empty()) {
        return "no changes";
    }
    if (edits.size() <= 3) {
        std::string text;
        for (std::size_t i = 0; i < edits.size(); ++i) {
            text += (i == 0 ? "" : ", ") + short_text(edits[i]);
        }
        return text;
    }
    return short_text(edits[0]) + ", " + short_text(edits[1]) + " and " +
           std::to_string(edits.size() - 2) + " more changes";
}

HeaderEditResult apply_header_edits(const ImageMetadata& metadata,
                                    std::span<const HeaderEdit> edits) {
    Records records;
    records.keywords = metadata.keywords;
    records.origins.resize(records.keywords.size());
    for (std::size_t i = 0; i < records.origins.size(); ++i) {
        records.origins[i].source = i;
    }
    HeaderEditResult result;
    const auto fail = [&](std::size_t index, std::string message) {
        result.keywords = metadata.keywords;
        result.origins.assign(metadata.keywords.size(), HeaderRecordOrigin{});
        for (std::size_t i = 0; i < result.origins.size(); ++i) {
            result.origins[i].source = i;
        }
        result.problem = std::move(message);
        result.failed_edit = index;
        return result;
    };
    for (std::size_t i = 0; i < edits.size(); ++i) {
        if (auto problem = header_edit_problem(edits[i])) {
            return fail(i, std::move(*problem));
        }
        records.edit = i;
        try {
            apply_edit(records, edits[i]);
        } catch (std::string& message) {
            return fail(i, std::move(message));
        }
    }

    // A solution may only be kept as it is, and readable, or removed as a whole.
    if (read_world_coordinates(metadata).solution) {
        const auto before = solution_keywords(metadata.keywords);
        const auto after = solution_keywords(records.keywords);
        // EQUINOX is not one of its keywords, but can make its reference system unreadable.
        if (!after.empty() && before == after) {
            ImageMetadata changed;
            changed.keywords = records.keywords;
            const WorldCoordinatesReading reading = read_world_coordinates(changed);
            if (!reading.solution) {
                std::size_t index = edits.empty() ? 0 : edits.size() - 1;
                for (std::size_t i = edits.size(); i-- > 0;) {
                    if (normal_keyword_name(edits[i].keyword.name) == "EQUINOX" ||
                        normal_keyword_name(edits[i].new_name) == "EQUINOX") {
                        index = i;
                        break;
                    }
                }
                // Shown as a solution changed in part is (below).
                result.keywords = std::move(records.keywords);
                result.origins = std::move(records.origins);
                result.problem = "the astrometric solution of the image could not be read any "
                                 "more: " +
                                 reading.problem +
                                 ". Leave EQUINOX as it is, or remove all world coordinate "
                                 "keywords to remove the solution.";
                result.failed_edit = index;
                result.solution_rule = true;
                return result;
            }
        }
        if (!after.empty() && before != after) {
            const std::string name = first_difference(before, after);
            std::size_t index = edits.empty() ? 0 : edits.size() - 1;
            for (std::size_t i = 0; i < edits.size(); ++i) {
                const auto upper = [](std::string_view text) {
                    return normal_keyword_name(text).value_or(std::string(text));
                };
                if (upper(edits[i].keyword.name) == name || upper(edits[i].new_name) == name) {
                    index = i;
                    break;
                }
            }
            // The edits ran: their result stays, for a window that shows it while the user
            // removes the solution keyword by keyword.
            result.keywords = std::move(records.keywords);
            result.origins = std::move(records.origins);
            result.problem = name +
                             " is part of the astrometric solution of the image, and a solution "
                             "changed in part is a wrong one. Solve the image again with Plate "
                             "Solve, or remove all its world coordinate keywords to remove the "
                             "solution.";
            result.failed_edit = index;
            result.solution_rule = true;
            return result;
        }
    }
    result.keywords = std::move(records.keywords);
    result.origins = std::move(records.origins);
    return result;
}

// --- Records written by the writers -------------------------------------------------------------

bool written_by_writers(std::string_view name) {
    return detail::is_structural_name(detail::to_upper_ascii(name));
}

std::string written_by_writers_reason(std::string_view given) {
    const std::string name = detail::to_upper_ascii(given);
    if (name == "SIMPLE" || name == "BITPIX" || name.starts_with("NAXIS") || name == "EXTEND" ||
        name == "XTENSION" || name == "PCOUNT" || name == "GCOUNT" || name == "GROUPS" ||
        name == "END") {
        return name +
               " describes how the file stores the image (FITS Standard 4.0, 4.4.1): the writer "
               "sets it from the image's size and the sample format chosen when saving";
    }
    if (name == "BZERO" || name == "BSCALE" || name == "BLANK") {
        return name + " says how stored integers become values (FITS Standard 4.0, 4.4.2.5): the "
                      "writer sets it from the sample format chosen when saving";
    }
    if (name == "ROWORDER") {
        return std::string("ROWORDER says which row the file stores first: the FITS writer "
                           "always writes TOP-DOWN");
    }
    if (name == "DATE") {
        return std::string("DATE is the time at which a FITS file was written (FITS Standard "
                           "4.0, 4.4.2.1), not a fact about the image: the FITS writer sets it, "
                           "in UTC, whenever it writes a file, and the header of an image does "
                           "not hold the one of the file it was read from. The time of the "
                           "exposure is DATE-OBS");
    }
    if (name == "CHECKSUM" || name == "DATASUM") {
        return name + " is a checksum of the file's bytes, which change whenever it is written; "
                      "Starbench does not keep it";
    }
    if (name == "CONTINUE") {
        return std::string("CONTINUE records carry the rest of a long string (FITS Standard "
                           "4.0, 4.2.1.2): the writer writes them for a long value itself");
    }
    return name + " is written by the file writers themselves";
}

std::vector<HeaderKeyword> records_written_by_writers(std::size_t width, std::size_t height,
                                                      std::size_t channels) {
    const bool colour = channels > 1;
    std::vector<HeaderKeyword> records{
        {"SIMPLE", true, "conforms to the FITS standard"},
        {"BITPIX", std::monostate{}, "bits per data value: set by the sample format"},
        {"NAXIS", std::int64_t{colour ? 3 : 2}, "number of axes"},
        {"NAXIS1", static_cast<std::int64_t>(width), "width"},
        {"NAXIS2", static_cast<std::int64_t>(height), "height"},
    };
    if (colour) {
        records.push_back({"NAXIS3", static_cast<std::int64_t>(channels), "channels"});
    }
    records.push_back({"ROWORDER", std::string("TOP-DOWN"), "first row is the top of the image"});
    records.push_back({"DATE", std::monostate{}, "UTC time the file is written: set when saving"});
    return records;
}

// --- Keywords that Starbench reads ---------------------------------------------------------------

namespace {

struct UseEntry {
    std::string_view name;
    std::string_view reader;
    std::string_view purpose;
};

constexpr std::string_view plate_solve = "Plate Solve, Spectrophotometric Colour Calibration";
constexpr std::string_view sorting = "Calibration and Integration windows";
constexpr std::string_view calibration = "Calibration";
constexpr std::string_view integration = "Integration";
constexpr std::string_view combination = "Calibration and Integration";
constexpr std::string_view debayer = "Debayer";
constexpr std::string_view cosmetic = "Cosmetic Correction";
constexpr std::string_view drizzle = "Drizzle Integration";
constexpr std::string_view frame_review = "Frame Review, Preprocessing";
constexpr std::string_view calibrated_colour = "Broadband Star Colour, Dual-Band Separation";
constexpr std::string_view suggestions =
    "Spectrophotometric Colour Calibration, Dual-Band Separation";
constexpr std::string_view reprojection = sky_grid_label;
constexpr std::string_view alignment = "Star Alignment, Preprocessing";
constexpr std::string_view joining = join_fields_label;
constexpr std::string_view matching = match_fields_label;
constexpr std::string_view annotation = "Annotation";
constexpr std::string_view illumination = "Field Illumination";
constexpr std::string_view exposure = "Exposure Analysis";
constexpr std::string_view flux = "Flux Calibration, Statistics";
constexpr std::string_view by_reference = "Gradient Removal by Reference";

// Every keyword the engine and the program read by a fixed name. tests/image_header_test.cpp
// checks the sources against this table.
constexpr std::array use_table{
    UseEntry{"RA", plate_solve, "the approximate centre of the image (degrees, or hours as text)"},
    UseEntry{"DEC", plate_solve, "the approximate centre of the image"},
    UseEntry{"OBJCTRA", plate_solve, "the approximate centre of the image, as text in hours"},
    UseEntry{"OBJCTDEC", plate_solve, "the approximate centre of the image, as text in degrees"},
    UseEntry{"FOCALLEN", plate_solve, "the focal length in mm, for the pixel scale"},
    UseEntry{"XPIXSZ", plate_solve, "the pixel size in micrometres, for the pixel scale"},
    UseEntry{"YPIXSZ", plate_solve, "the pixel size in micrometres, for the pixel scale"},
    UseEntry{"PIXSIZE1", plate_solve, "the pixel size in micrometres, for the pixel scale"},
    UseEntry{"PIXSIZE2", plate_solve, "the pixel size in micrometres, for the pixel scale"},
    UseEntry{"XPIXSZ", debayer, "the pixel size, doubled by superpixel debayering"},
    UseEntry{"YPIXSZ", debayer, "the pixel size, doubled by superpixel debayering"},
    UseEntry{"PIXSIZE1", debayer, "the pixel size, doubled by superpixel debayering"},
    UseEntry{"PIXSIZE2", debayer, "the pixel size, doubled by superpixel debayering"},
    UseEntry{"PIXSCALE", debayer, "the pixel scale, doubled by superpixel debayering"},
    UseEntry{"SCALE", debayer, "the pixel scale, doubled by superpixel debayering"},
    UseEntry{"PIXSCALE", plate_solve, "the pixel scale in arcseconds"},
    UseEntry{"SCALE", plate_solve, "the pixel scale in arcseconds"},
    UseEntry{"XBINNING", plate_solve, "the binning, for the pixel scale"},
    UseEntry{"XBINNING", calibration, "the binning, compared with that of the masters"},
    UseEntry{"XBINNING", sorting, "the binning, to group frames"},
    UseEntry{"YBINNING", calibration, "the binning, compared with that of the masters"},
    UseEntry{"YBINNING", sorting, "the binning, to group frames"},
    UseEntry{"DATE-OBS", plate_solve,
             "the time of the exposure, to move catalogue stars by their proper motion"},
    UseEntry{"DATE-OBS", sorting, "the night a frame belongs to"},
    UseEntry{"MJD-OBS", plate_solve,
             "the time of the exposure, to move catalogue stars by their proper motion"},
    UseEntry{"DATE-LOC", sorting, "the night a frame belongs to"},
    UseEntry{"SITELONG", sorting, "the longitude of the site, for the night of a frame"},
    UseEntry{"OBSGEO-L", sorting, "the longitude of the site, for the night of a frame"},
    UseEntry{"LONG-OBS", sorting, "the longitude of the site, for the night of a frame"},
    UseEntry{"EXPTIME", combination,
             "the exposure time: compared with the masters, scales a dark, weights a frame; "
             "written by Integration as the total exposure of the frames combined"},
    UseEntry{"EXPTIME", sorting, "the exposure time, to group frames"},
    UseEntry{"DIT", combination,
             "written by Integration: the exposure of each frame combined, where they all have "
             "the same; read before EXPTIME as the exposure of a master's frames"},
    UseEntry{"DIT", sorting, "the exposure of a master's frames, to group it with frames"},
    UseEntry{"DARKTIME", combination,
             "kept by Integration where every frame combined has the same, else removed"},
    UseEntry{"TEXPTIME", combination,
             "written by Integration: the total exposure of the frames combined, which marks "
             "EXPTIME as a total; read before EXPTIME as the exposure a stack stands for"},
    UseEntry{"DATE-END", integration,
             "written by Integration: the end of the exposure of the last frame combined"},
    UseEntry{"DATE-BEG", integration,
             "the start of the exposure: that of the earliest frame is taken"},
    UseEntry{"MJD-BEG", integration,
             "the start of the exposure: that of the earliest frame is taken"},
    UseEntry{"TIME-OBS", integration,
             "the start of the exposure: that of the earliest frame is taken"},
    UseEntry{"DATE-AVG", integration,
             "removed by Integration: the middle of the reference frame's exposure only"},
    UseEntry{"MJD-AVG", integration,
             "removed by Integration: the middle of the reference frame's exposure only"},
    UseEntry{"MJD-END", integration,
             "removed by Integration: the end of the reference frame's exposure only"},
    UseEntry{"TELAPSE", integration,
             "removed by Integration: the time the reference frame's exposure spans only"},
    UseEntry{"EXPOSURE", combination, "the exposure time, where EXPTIME is missing"},
    UseEntry{"EXPOSURE", sorting, "the exposure time, where EXPTIME is missing"},
    UseEntry{"DARKTIME", calibration, "the dark time of a dark frame"},
    UseEntry{"SBOVCNT", calibration, "the number of fields recording the master's overscan"},
    UseEntry{"SSWEIGHT", "Integration, Drizzle Integration",
             "the weight for all channels where there are no individual channel weights"},
    UseEntry{"CCD-TEMP", combination, "the sensor temperature, compared with the masters"},
    UseEntry{"CCD-TEMP", sorting, "the sensor temperature, to group frames"},
    UseEntry{"SET-TEMP", combination, "the set temperature, where CCD-TEMP is missing"},
    UseEntry{"SET-TEMP", sorting, "the set temperature, where CCD-TEMP is missing"},
    UseEntry{"AIRMASS", frame_review,
             "the airmass of a frame, for the rules that leave frames out"},
    UseEntry{"CENTALT", frame_review, "the altitude, for the airmass where AIRMASS is missing"},
    UseEntry{"OBJCTALT", frame_review, "the altitude, where CENTALT is missing"},
    UseEntry{"FOCTEMP", frame_review, "the focuser's temperature"},
    UseEntry{"FOCUSTEM", frame_review, "the focuser's temperature, where FOCTEMP is missing"},
    UseEntry{"EGAIN", "Integration, Drizzle Integration",
             "the electrons per data number, for Sensor Noise Clipping with the gain from the "
             "header"},
    UseEntry{"GAIN", combination, "the gain, compared with the masters"},
    UseEntry{"GAIN", sorting, "the gain, to group frames"},
    UseEntry{"OFFSET", combination, "the offset, compared with the masters"},
    UseEntry{"OFFSET", sorting, "the offset, to group frames"},
    UseEntry{"BAYERPAT", combination, "the colour filter array pattern of a raw frame"},
    UseEntry{"BAYERPAT", sorting, "whether frames are raw colour frames"},
    UseEntry{"XBAYROFF", combination, "the column offset of the colour filter array pattern"},
    UseEntry{"YBAYROFF", combination, "the row offset of the colour filter array pattern"},
    UseEntry{"BAYERPAT", debayer,
             "the colour filter array pattern of a raw frame; removed from the colour result"},
    UseEntry{"XBAYROFF", debayer, "the column offset of the pattern; removed from the result"},
    UseEntry{"YBAYROFF", debayer, "the row offset of the pattern; removed from the result"},
    UseEntry{"BAYERPAT", cosmetic,
             "whether a frame is raw colour data, whose pixels are compared with those of their "
             "own colour"},
    UseEntry{"BAYERPAT", drizzle,
             "the colour filter array pattern of a raw frame, drizzled colour by colour; removed "
             "from the colour result"},
    UseEntry{"XBAYROFF", drizzle, "the column offset of the pattern; removed from the result"},
    UseEntry{"YBAYROFF", drizzle, "the row offset of the pattern; removed from the result"},
    UseEntry{"XPIXSZ", drizzle, "the pixel size, divided by the scale of the output grid"},
    UseEntry{"YPIXSZ", drizzle, "the pixel size, divided by the scale of the output grid"},
    UseEntry{"PIXSIZE1", drizzle, "the pixel size, divided by the scale of the output grid"},
    UseEntry{"PIXSIZE2", drizzle, "the pixel size, divided by the scale of the output grid"},
    UseEntry{"PEDESTAL", calibration,
             "the pedestal added to the frame, taken off before calibrating (the default input "
             "pedestal keyword); written by Calibration"},
    UseEntry{"DEFHOT", calibration,
             "written by Calibration, Cosmetic Correction and defect maps: hot pixels"},
    UseEntry{"DEFCOLD", calibration,
             "written by Calibration, Cosmetic Correction and defect maps: cold pixels"},
    UseEntry{"DEFNAN", calibration,
             "written by Calibration and Cosmetic Correction: pixels without a value"},
    UseEntry{"BIASMODL", calibration,
             "written by the superbias: how the master bias was modelled; replaced when a "
             "superbias is modelled again"},
    UseEntry{"BIASSRC", calibration,
             "written by the superbias: the file of the master bias it was modelled from"},
    UseEntry{"NCOMBINE", sorting, "the number of frames combined: whether a frame is a master"},
    UseEntry{"NCOMBINE", combination, "written by Integration: the number of frames combined"},
    UseEntry{"NCOMBINE", drizzle, "written by Drizzle Integration: the number of frames drizzled"},
    UseEntry{"NCOMBINE", annotation, "the frames of the exposure in the caption"},
    UseEntry{"NCOMBINE", illumination, "above 1: a stack (or a master), and its frames"},
    UseEntry{"STACKCNT", illumination, "above 1: a stack, and its frames"},
    UseEntry{"NSTACK", illumination, "above 1: a stack, and its frames"},
    UseEntry{"SNAPSHOT", illumination, "above 1: a stack, and its frames"},
    UseEntry{"STACKED", illumination, "true: a stack"},
    UseEntry{"NCOMBINE", exposure,
             "above 1: a stack, of whose EXPTIME the exposure of a frame is not known"},
    UseEntry{"STACKCNT", exposure,
             "above 1: a stack, of whose EXPTIME the exposure of a frame is not known"},
    UseEntry{"NSTACK", exposure,
             "above 1: a stack, of whose EXPTIME the exposure of a frame is not known"},
    UseEntry{"SNAPSHOT", exposure,
             "above 1: a stack, of whose EXPTIME the exposure of a frame is not known"},
    UseEntry{"TEXPTIME", exposure, "the total exposure time; read before EXPTIME"},
    UseEntry{"EXPTIME", exposure, "the exposure time of a single frame"},
    UseEntry{"EXPOSURE", exposure, "the exposure time, where EXPTIME is missing"},
    UseEntry{"CALSTAT", illumination, "containing F: the frames were divided by a flat"},
    UseEntry{"IMAGETYP", illumination, "a flat, a stack, a master light or a master"},
    UseEntry{"HISTORY", illumination,
             "the calibration (offset subtracted, flat divided, the flat's file), a stack, a "
             "mosaic, local normalisation"},
    UseEntry{"FILTER", illumination, "the master flat looked for must have the image's filter"},
    UseEntry{"INSTRUME", illumination, "the master flat looked for must have the image's camera"},
    UseEntry{"XBINNING", illumination, "the master flat looked for must have the image's binning"},
    UseEntry{"YBINNING", illumination, "the master flat looked for must have the image's binning"},
    UseEntry{"EXPTIME", annotation,
             "the exposure time in the caption, when switched on: the total where DIT or "
             "TEXPTIME is given, else that of one of NCOMBINE frames"},
    UseEntry{"TEXPTIME", annotation, "marks EXPTIME as the total exposure of a stack"},
    UseEntry{"DIT", annotation, "the exposure of each frame of a stack in the caption"},
    UseEntry{"DATE-OBS", annotation, "the date in the caption, when switched on"},
    UseEntry{"TELESCOP", annotation, "the telescope in the caption, when switched on"},
    UseEntry{"FOCALLEN", annotation, "the focal length in the caption, when switched on"},
    UseEntry{"INSTRUME", annotation, "the camera in the caption, when switched on"},
    UseEntry{"IMAGETYP", sorting, "the kind of frame (light, dark, flat, bias, master)"},
    UseEntry{"FILTER", sorting, "the filter, to group frames"},
    UseEntry{"FILTER", "Combine Channels", "the filter, to suggest the channel of an image"},
    UseEntry{"FILTER", "Narrowband Studio", "the filter, to suggest the line of an image"},
    UseEntry{"FILTER", matching, "a narrowband filter, for which no Gaia factors are taken"},
    UseEntry{"FILTER_R", matching, "a narrowband filter, for which no Gaia factors are taken"},
    UseEntry{"FILTER_G", matching, "a narrowband filter, for which no Gaia factors are taken"},
    UseEntry{"FILTER_B", matching, "a narrowband filter, for which no Gaia factors are taken"},
    UseEntry{"FILTER", "Dual-Band Separation",
             "replaced by Ha and OIII in the images of the two lines it opens"},
    UseEntry{"INSTRUME", suggestions,
             "the camera, to suggest its kind and sensor through the camera table"},
    UseEntry{"BAYERPAT", suggestions, "a colour camera, to suggest the kind of camera"},
    UseEntry{"COLORTYP", suggestions,
             "a colour camera, when it names a mosaic pattern, to suggest the kind of camera"},
    UseEntry{"FILTER", suggestions, "the filter in front of a colour camera, to suggest it"},
    UseEntry{"FILTER_R", suggestions,
             "the filter of the red channel, to suggest the channels' filters; written by "
             "Combine Channels"},
    UseEntry{"FILTER_G", suggestions,
             "the filter of the green channel, to suggest the channels' filters; written by "
             "Combine Channels"},
    UseEntry{"FILTER_B", suggestions,
             "the filter of the blue channel, to suggest the channels' filters; written by "
             "Combine Channels"},
    UseEntry{"HISTORY", suggestions,
             "a debayer recorded by Starbench: a colour camera, to suggest the kind of camera"},
    UseEntry{"READOUTM", sorting, "the readout mode, to group frames"},
    UseEntry{"PIERSIDE", "Preprocessing", "the side of the pier, when frames are kept apart by it"},
    UseEntry{"ROTATOR", "Preprocessing",
             "the angle of the rotator, when frames are kept apart by it"},
    UseEntry{"ISOSPEED", "scripts that import sirilpy",
             "the ISO speed; written when a camera raw file is opened"},
    UseEntry{"DATAMIN", "Open",
             "the least sample, divided by 65535 with the samples of an image in data numbers"},
    UseEntry{"DATAMAX", "Open",
             "the largest sample, divided by 65535 with the samples of an image in data numbers"},
    UseEntry{"OBJECT", sorting, "the object, to group light frames"},
    UseEntry{"HISTORY", calibration,
             "the history of a master: whether it was calibrated already (its Starbench lines)"},
    UseEntry{"EQUINOX", plate_solve, "the equinox of an FK5 astrometric solution"},
    UseEntry{"CALWHITE", calibrated_colour,
             "the white reference of the colour calibration; written by Spectrophotometric "
             "Colour Calibration"},
    UseEntry{"CALSENS", calibrated_colour,
             "the sensor curve of the colour calibration, for the curves of the image's "
             "channels; written by Spectrophotometric Colour Calibration"},
    UseEntry{"CALFRONT", calibrated_colour,
             "the filter in front of all channels in the colour calibration; written by "
             "Spectrophotometric Colour Calibration"},
    UseEntry{"CALRED", calibrated_colour,
             "the curve of the red channel in the colour calibration; written by "
             "Spectrophotometric Colour Calibration"},
    UseEntry{"CALGREEN", calibrated_colour,
             "the curve of the green channel in the colour calibration; written by "
             "Spectrophotometric Colour Calibration"},
    UseEntry{"CALBLUE", calibrated_colour,
             "the curve of the blue channel in the colour calibration; written by "
             "Spectrophotometric Colour Calibration"},
    UseEntry{"CALGLASS", calibrated_colour,
             "the protective glass in front of the sensor in the colour calibration (none when "
             "missing); written by Spectrophotometric Colour Calibration"},
    UseEntry{"PHOTZP", flux,
             "the AB zero point of a one-channel image per data unit, m = PHOTZP - 2.5 log(sum); "
             "written by Flux Calibration (the ESO keyword)"},
    UseEntry{"PHOTZPER", flux, "the error of PHOTZP; written by Flux Calibration"},
    UseEntry{"PHOTPLAM", flux,
             "the pivot wavelength in angstroms of a one-channel image's passband; written by "
             "Flux Calibration"},
    UseEntry{"PHOTMODE", flux, "the passband's curves; written by Flux Calibration"},
    UseEntry{"PHOTZP_R", flux, "the AB zero point of the red channel; written by Flux Calibration"},
    UseEntry{"PHOTZP_G", flux,
             "the AB zero point of the green channel; written by Flux Calibration"},
    UseEntry{"PHOTZP_B", flux,
             "the AB zero point of the blue channel; written by Flux Calibration"},
    UseEntry{"PHZPER_R", flux, "the error of PHOTZP_R; written by Flux Calibration"},
    UseEntry{"PHZPER_G", flux, "the error of PHOTZP_G; written by Flux Calibration"},
    UseEntry{"PHZPER_B", flux, "the error of PHOTZP_B; written by Flux Calibration"},
    UseEntry{"PHPLAM_R", flux, "the pivot wavelength of red; written by Flux Calibration"},
    UseEntry{"PHPLAM_G", flux, "the pivot wavelength of green; written by Flux Calibration"},
    UseEntry{"PHPLAM_B", flux, "the pivot wavelength of blue; written by Flux Calibration"},
    UseEntry{"PHMODE_R", flux, "the passband of red; written by Flux Calibration"},
    UseEntry{"PHMODE_G", flux, "the passband of green; written by Flux Calibration"},
    UseEntry{"PHMODE_B", flux, "the passband of blue; written by Flux Calibration"},
    UseEntry{"PHOTSYS", flux, "the system of the zero points, AB; written by Flux Calibration"},
    UseEntry{"FLUXCAL", flux,
             "ABSOLUTE: the image is flux calibrated; written by Flux Calibration"},
    UseEntry{"FLUXCAT", flux, "the catalogue of the flux calibration; written by Flux Calibration"},
    UseEntry{"FLUXPSCL", flux,
             "the pixel scale in arcseconds at which the zero points hold; written by Flux "
             "Calibration. Crop, Resample, Star Alignment and Reproject to Sky Grid change it "
             "with the size of the pixels, and the zero points with it"},
    UseEntry{"BUNIT", flux,
             "Jy/arcsec**2: the samples were scaled to surface brightness; written by Flux "
             "Calibration"},
    UseEntry{"SKYGRIDA", reprojection,
             "the right ascension of the sky grid's centre in degrees: the grid of a field "
             "already on one; written by both processes of the mosaic"},
    UseEntry{"SKYGRIDD", reprojection,
             "the declination of the sky grid's centre in degrees; written by both processes of "
             "the mosaic"},
    UseEntry{"SKYGRIDS", reprojection,
             "the sky grid's pixel scale in arcseconds; written by both processes of the mosaic"},
    UseEntry{"SKYGRIDR", reprojection,
             "the sky grid's rotation in degrees; written by both processes of the mosaic"},
    UseEntry{"SKYGRIDA", joining, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDD", joining, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDS", joining, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDR", joining, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDA", matching, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDD", matching, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDS", matching, "the sky grid the fields lie on, which they must share"},
    UseEntry{"SKYGRIDR", matching, "the sky grid the fields lie on, which they must share"},
    UseEntry{"XPIXSZ", reprojection, "the pixel size, scaled to the pixels of the sky grid"},
    UseEntry{"YPIXSZ", reprojection, "the pixel size, scaled to the pixels of the sky grid"},
    UseEntry{"PIXSIZE1", reprojection, "the pixel size, scaled to the pixels of the sky grid"},
    UseEntry{"PIXSIZE2", reprojection, "the pixel size, scaled to the pixels of the sky grid"},
    UseEntry{"PIXSCALE", reprojection, "the pixel scale, made that of the sky grid"},
    UseEntry{"SCALE", reprojection, "the pixel scale, made that of the sky grid"},
    UseEntry{"XPIXSZ", alignment, "the pixel size, scaled to a reference of another scale"},
    UseEntry{"YPIXSZ", alignment, "the pixel size, scaled to a reference of another scale"},
    UseEntry{"PIXSIZE1", alignment, "the pixel size, scaled to a reference of another scale"},
    UseEntry{"PIXSIZE2", alignment, "the pixel size, scaled to a reference of another scale"},
    UseEntry{"PIXSCALE", alignment, "the pixel scale, scaled to a reference of another scale"},
    UseEntry{"SCALE", alignment, "the pixel scale, scaled to a reference of another scale"},
    UseEntry{"BAYERPAT", reprojection,
             "a raw colour frame, refused: debayer it first, since resampling mixes the colours "
             "of its pattern"},
    UseEntry{"BMAJ", by_reference,
             "the reference's resolution (FWHM, degrees): a map without stars, which the image "
             "is blurred to; written to a survey's cutout"},
    UseEntry{"BMIN", by_reference,
             "the reference's resolution across BMAJ; written to a survey's cutout"},
    UseEntry{"BPA", by_reference, "removed from a survey's cutout, whose beam is round"},
    UseEntry{"FILTER", by_reference,
             "an H-alpha filter for the H-alpha all-sky map as the reference; another refused"},
};

bool is_noise_name(std::string_view name) {
    return name.size() == 7 && name.starts_with("NOISE") && detail::is_digit(name[5]) &&
           detail::is_digit(name[6]);
}

} // namespace

std::vector<KeywordUse> keyword_uses(std::string_view given) {
    const std::string name = detail::to_upper_ascii(given);
    std::vector<KeywordUse> uses;
    if (is_world_coordinate_keyword(name)) {
        uses.push_back({"Plate Solve, Spectrophotometric Colour Calibration",
                        "the astrometric solution (FITS world coordinates); without a solution "
                        "Starbench reads, CRVAL1 and CRVAL2 are the approximate centre"});
        uses.push_back({"Crop, the Move tool's turns and flips, Star Alignment, Debayer",
                        "the astrometric solution, which they move with the image or remove"});
    }
    if (is_noise_name(name)) {
        uses.push_back({"Integration", "the noise of a channel, for noise weights; written by "
                                       "Calibration and Debayer"});
    }
    if (name.size() == 8 && name.front() == 'M' && is_noise_name(name.substr(1))) {
        uses.push_back({std::string(match_fields_label),
                        "the noise of a channel measured on the stack itself, multiplied with the "
                        "channel's gain; written by Integration"});
    }
    if (name.size() == 6 && name.starts_with("SBOV") && detail::is_digit(name[4]) &&
        detail::is_digit(name[5])) {
        uses.push_back({"Calibration", "part of the overscan correction recorded in the master"});
    }
    if (name != "SSWEIGHT" && is_weight_keyword(name)) {
        uses.push_back({"Integration, Drizzle Integration", "the stored weight of a channel"});
    }
    if (name == "PSFSGTYP") {
        uses.push_back({"Integration, Drizzle Integration",
                        "the profile the PSF signal was fitted with; where the frames name "
                        "different profiles, those whose PSF signal is not of the profile "
                        "Starbench fits (Moffat4) are measured anew for PSF signal weights; "
                        "written by Calibration and Debayer"});
    } else if (is_psf_signal_keyword(name)) {
        uses.push_back({"Integration, Drizzle Integration",
                        "the PSF signal of a channel, for PSF signal weights; written by "
                        "Calibration and Debayer"});
    }
    if (is_common_area_keyword(name)) {
        uses.push_back({"Crop", "the area all frames cover, which Crop can take; written by "
                                "Integration and Drizzle Integration, moved by Crop, Rotate and "
                                "Resample, removed by Star Alignment"});
    }
    for (const UseEntry& entry : use_table) {
        if (entry.name == name) {
            uses.push_back({std::string(entry.reader), std::string(entry.purpose)});
        }
    }
    return uses;
}

std::vector<std::string> keyword_use_names() {
    std::vector<std::string> names;
    for (const UseEntry& entry : use_table) {
        if (std::find(names.begin(), names.end(), entry.name) == names.end()) {
            names.emplace_back(entry.name);
        }
    }
    names.emplace_back("NOISEnn");
    names.emplace_back("MNOISEnn");
    names.emplace_back("SBOVnn");
    names.emplace_back("SBWGTnn");
    names.emplace_back("PSFFLXnn, PSFMFLnn, PSFMSTnn, PSFNSTnn, PSFSGNnn, PSFSGTYP");
    names.emplace_back("CAREAX, CAREAY, CAREAW, CAREAH, CAREANX, CAREANY, CAREAFRM, CAREAREQ, "
                       "CAREASHR");
    names.emplace_back("the world coordinate keywords");
    return names;
}

bool holds_solution(const ImageMetadata& metadata, std::string_view name) {
    return is_world_coordinate_keyword(detail::to_upper_ascii(name)) &&
           read_world_coordinates(metadata).solution.has_value();
}

// --- Properties ---------------------------------------------------------------------------------

std::vector<ImageProperty> image_properties(const ImageMetadata& metadata, std::size_t width,
                                            std::size_t height, std::size_t channels) {
    std::vector<ImageProperty> properties{
        {"Image:Width", "UInt32", "", std::to_string(width), "width in pixels"},
        {"Image:Height", "UInt32", "", std::to_string(height), "height in pixels"},
        {"Image:Channels", "UInt32", "", std::to_string(channels), "channels"},
        {"Image:ColourSpace", "String", "", channels == 1 ? "Gray" : "RGB",
         "the colour space of the samples"},
        {"Header:Records", "UInt32", "", std::to_string(metadata.keywords.size()),
         "records of the header (FITS keywords)"},
    };
    const WorldCoordinatesReading reading = read_world_coordinates(metadata);
    if (const auto& solution = reading.solution) {
        properties.push_back({"Astrometry:ReferencePoint", "F64Vector", "2",
                              list_text({solution->reference.ra, solution->reference.dec}),
                              "right ascension and declination of the reference pixel, degrees "
                              "(CRVAL1, CRVAL2)"});
        properties.push_back(
            {"Astrometry:ReferencePixel", "F64Vector", "2",
             list_text({solution->reference_pixel.x + 0.5, solution->reference_pixel.y + 0.5}),
             "the reference pixel in FITS pixel coordinates (CRPIX1, CRPIX2)"});
        const auto& m = solution->matrix;
        properties.push_back({"Astrometry:LinearTransformation", "F64Matrix", "2x2",
                              matrix_text({{m[0], m[1]}, {m[2], m[3]}}),
                              "degrees per pixel (CD1_1, CD1_2; CD2_1, CD2_2)"});
        add_polynomial(properties, "Astrometry:DistortionA", "the distortion A",
                       solution->distortion.a);
        add_polynomial(properties, "Astrometry:DistortionB", "the distortion B",
                       solution->distortion.b);
        add_polynomial(properties, "Astrometry:InverseDistortionA", "the way back AP",
                       solution->distortion.ap);
        add_polynomial(properties, "Astrometry:InverseDistortionB", "the way back BP",
                       solution->distortion.bp);
        properties.push_back({"Astrometry:PixelScale", "Float64", "",
                              number_text(solution->pixel_scale()), "arcseconds per pixel"});
        properties.push_back({"Astrometry:Rotation", "Float64", "",
                              number_text(solution->rotation()),
                              "position angle of the image's up direction, degrees east of north"});
        properties.push_back({"Astrometry:Mirrored", "Boolean", "",
                              solution->mirrored() ? "true" : "false",
                              "whether the image is the mirror image of the sky"});
        if (width > 0 && height > 0) {
            const SkyPosition centre = solution->field_centre(width, height);
            properties.push_back({"Astrometry:Centre", "F64Vector", "2",
                                  list_text({centre.ra, centre.dec}),
                                  "right ascension and declination of the image centre, degrees"});
        }
        if (!reading.note.empty()) {
            properties.push_back({"Astrometry:Note", "String", "", reading.note,
                                  "what of the world coordinate keywords the solution leaves out"});
        }
    } else if (!reading.problem.empty()) {
        properties.push_back(
            {"Astrometry:Problem", "String", "", reading.problem,
             "why the world coordinate keywords hold no solution Starbench reads"});
    }
    if (!metadata.icc_profile.empty()) {
        // The name comes from the file, already without control characters and cut.
        const std::string name = read_colour_profile(metadata.icc_profile).name;
        properties.push_back({"ICCProfile", "ByteArray",
                              std::to_string(metadata.icc_profile.size()),
                              std::to_string(metadata.icc_profile.size()) + " bytes, " +
                                  (name.empty() ? "without a name" : "\"" + name + "\""),
                              "the embedded ICC colour profile"});
    }
    if (const auto& function = metadata.display_function) {
        std::vector<std::vector<double>> rows;
        for (const DisplayFunctionChannel& c : function->channels) {
            rows.push_back({c.midtones, c.shadows, c.highlights, c.low, c.high});
        }
        properties.push_back({"DisplayFunction", "F64Matrix", "4x5", matrix_text(rows),
                              "the stored display stretch: rows red, green, blue, lightness; "
                              "columns m, s, h, l, r"});
        if (!function->name.empty()) {
            std::string name = function->name;
            if (name.size() > shown_characters) {
                name = name.substr(0, shown_characters) + "...";
            }
            properties.push_back(
                {"DisplayFunction:Name", "String", "", name, "the name of the display function"});
        }
    }
    return properties;
}

} // namespace starbench
