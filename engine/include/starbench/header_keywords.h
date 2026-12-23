// SPDX-License-Identifier: GPL-3.0-or-later

// The header of an image as data that can be looked at and edited: the keyword records that FITS
// files hold and XISF files carry as FITS keywords, an ordered list of edits of them, the rules
// an edit must keep, the records that the file writers write themselves, which processes read
// which keywords, and the typed properties Starbench holds about an image.
//
// Sources: the FITS Standard, version 4.0 (IAU FITS Working Group, 2018), and the XISF Version
// 1.0 Specification (its FITSKeyword element, 11.6, and its properties, chapter 8). Sections of
// the FITS Standard:
//   4.1.2.1  keyword names: up to eight characters of A-Z, 0-9, '-' and '_', in upper case;
//   4.1.2.2  the value indicator "= " in bytes 9 and 10;
//   4.1.2.3  value and comment: ASCII text from 32 to 126, the comment after a '/';
//   4.2.1.1  single-record strings: in quotes, a quote inside doubled, at most 68 characters,
//            trailing spaces not significant, leading spaces significant;
//   4.2.1.2  long strings continued over CONTINUE records (the FITS writer writes them so);
//   4.2.2    logical values T and F;
//   4.2.3    integers;
//   4.2.4    reals (with E or D exponent);
//   4.4.1.1  the mandatory keywords of a primary header, which the writer derives from the data;
//   4.4.2.1  DATE, the time at which a file was written, which the writer sets with every save;
//   4.4.2.4  the commentary keywords COMMENT, HISTORY and the blank name: no value, their text in
//            bytes 9 to 80 (at most 72 characters), and any number of them.
//
// The edit model. An edit is one operation on the list of records, in a text form of one line
// (read_header_edits, header_edit_text):
//
//   set NAME[#n] = VALUE [/ COMMENT]   the value (and the comment, if given) of the n-th record
//                                      of that name, the first without #n; a record that is not
//                                      there is added at the end (without #n only). Without
//                                      "= VALUE" only the comment changes, without "/" the
//                                      comment stays; "/" alone clears it.
//   set COMMENT[#n] 'TEXT'             the text of a commentary record (COMMENT, HISTORY, the
//                                      blank name written '', and HIERARCH records, which are
//                                      kept as text).
//   add NAME [PLACE] = VALUE [/ COMMENT]
//   add COMMENT [PLACE] 'TEXT'         a new record, at the end or at the place: "at start",
//                                      "at end", "before NAME[#n]" or "after NAME[#n]". A name
//                                      with a value is added only where the header does not have
//                                      it yet; commentary records any number of times.
//   remove NAME[#n]                    every record of the name, or the n-th; nothing when the
//                                      header has none.
//   rename NAME[#n] to NEWNAME         the name of the record (the first without #n).
//   move NAME[#n] PLACE                the record to the place, which names a record of the
//                                      header as it is before the move.
//
// VALUE is a value as a FITS record writes it: 'text' with '' for a quote inside, T or F, an
// integer, a real number (with '.', E or D), or nothing for an undefined value. #n counts the
// records of that name from 1, in the header as it is when the edit runs. Names are taken in upper
// case. Edits run in their order, each on the header the one before left; one that cannot run
// (a record it names is not there, a name that would appear twice) stops them with a message,
// and the header is left as it was. Blank lines are ignored.
//
// Rules for what an edit writes, so that the record reads back from a FITS file exactly as it is
// held (and from an XISF file, whose FITSKeyword elements hold the same text):
// - a name of up to eight characters of A-Z, 0-9, '-' and '_' (4.1.2.1); the blank name only for
//   commentary text;
// - values, comments and texts of ASCII characters from 32 to 126 (4.1.2.3), no other characters;
// - a real value is finite; an integer fits in 64 bits;
// - a string value of a keyword that the Standard reserves and that must not be continued (DATE,
//   ORIGIN, DATE-OBS, TELESCOP, INSTRUME, OBSERVER, OBJECT, AUTHOR, REFERENC, BUNIT, EXTNAME) has
//   at most 68 characters (4.2.1.1); longer strings of other keywords are continued (4.2.1.2);
// - a comment fits into the record of its keyword as the FITS writer writes it (4.1.2.3); one that
//   did not fit before the edit and that the edit does not give stays as it is;
// - commentary text has at most 72 characters (4.4.2.4);
// - the keywords that the writers write themselves (written_by_writers) are never part of the
//   header an image holds, and no edit names them;
// - the astrometric solution: in an image whose world coordinate keywords hold a solution that
//   Starbench reads (read_world_coordinates), the edits may not change those keywords one by one,
//   since a solution changed in part is a wrong solution. They may move them, change their
//   comments, or remove them all, which removes the solution, as a transform does that cannot
//   keep it. Plate Solve writes a new solution. In an image without a solution that Starbench
//   reads, the world coordinate keywords are edited like others (Plate Solve takes CRVAL1 and
//   CRVAL2 as a centre then).

#pragma once

#include <starbench/image.h>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench {

/// What an edit of the header does.
enum class HeaderEditKind { set, add, remove, rename, move };

/// Where add and move put a record.
enum class HeaderPlace { end, start, before, after };

/// A record of the header by its name and, among the records of that name, its number from 1.
struct KeywordReference {
    /// The name in upper case; empty for the blank name of commentary records.
    std::string name = {};
    /// The number among the records of the name, from 1; 0 where none is given.
    std::size_t occurrence = 0;

    friend bool operator==(const KeywordReference&, const KeywordReference&) = default;
};

/// One edit of a header (see the top of this file).
struct HeaderEdit {
    HeaderEditKind kind = HeaderEditKind::set;
    /// The record the edit acts on; for add, the name of the new record.
    KeywordReference keyword = {};
    /// For set and add: the value; nothing to keep it (set) and for commentary records. An
    /// undefined value is std::monostate.
    std::optional<HeaderValue> value = {};
    /// For set and add: the comment, or the text of a commentary record; nothing to keep it.
    std::optional<std::string> comment = {};
    /// For rename: the new name.
    std::string new_name = {};
    /// For add and move: where the record goes.
    HeaderPlace place = HeaderPlace::end;
    /// For the places before and after: the record it goes next to.
    KeywordReference anchor = {};

    friend bool operator==(const HeaderEdit&, const HeaderEdit&) = default;
};

/// The longest commentary text of one record (4.4.2.4).
inline constexpr std::size_t max_commentary_text_size = 72;

/// The longest string value that fits into one record (4.2.1.1).
inline constexpr std::size_t max_single_record_string_size = 68;

/// Whether records of the name hold text rather than a value: COMMENT, HISTORY, the blank name
/// (4.4.2.4) and HIERARCH, whose records Starbench keeps as text without reading the convention.
[[nodiscard]] bool is_text_record_name(std::string_view name);

/// The name in upper case where it is a valid keyword name (4.1.2.1), otherwise nothing. The
/// blank name is valid (as commentary).
[[nodiscard]] std::optional<std::string> normal_keyword_name(std::string_view name);

/// The value as the value field of a FITS record writes it: 'text' (quotes inside doubled), T or
/// F, the integer, the real in its shortest form that reads back as the same number (with '.' or
/// E), and an empty text for an undefined value.
[[nodiscard]] std::string header_value_text(const HeaderValue& value);

/// A value read from its text (header_value_text's form; also D for the exponent, as 4.2.4
/// allows): the value, or a message that says why the text is no value.
struct HeaderValueReading {
    std::optional<HeaderValue> value = {};
    std::string problem;
};
[[nodiscard]] HeaderValueReading read_header_value(std::string_view text);

/// What is wrong with an edit by itself, whatever the header it is applied to: a message, or
/// nothing. Names may be given in lower case.
[[nodiscard]] std::optional<std::string> header_edit_problem(const HeaderEdit& edit);

/// The edits read from their text form (see the top of this file). With a problem, the edits
/// read before it and the byte offset in the text where it lies.
struct HeaderEditsReading {
    std::vector<HeaderEdit> edits;
    std::optional<std::string> problem;
    std::size_t offset = 0;
};
[[nodiscard]] HeaderEditsReading read_header_edits(std::string_view text);

/// One edit as its line of text (without line end); read_header_edits reads it back as the same
/// edit, names in upper case.
[[nodiscard]] std::string header_edit_text(const HeaderEdit& edit);

/// The edits as text, one line each, every line ended by a line feed.
[[nodiscard]] std::string header_edits_text(std::span<const HeaderEdit> edits);

/// A few words for a list of edits, for the description of a history step: "set FILTER",
/// "set FILTER, remove HISTORY", "set FILTER, remove HISTORY and 2 more changes".
[[nodiscard]] std::string header_edits_summary(std::span<const HeaderEdit> edits);

/// Where a record of the result of apply_header_edits came from.
struct HeaderRecordOrigin {
    /// Its index in the header the edits were applied to; nothing for a record an edit added.
    std::optional<std::size_t> source = {};
    /// For a record an edit added: the index of that edit.
    std::optional<std::size_t> added_by = {};
    /// Whether an edit changed its name, value or comment.
    bool changed = false;
    /// Whether an edit moved it.
    bool moved = false;

    friend bool operator==(const HeaderRecordOrigin&, const HeaderRecordOrigin&) = default;
};

/// The header after a list of edits.
struct HeaderEditResult {
    /// The records after the edits; the input's records where an edit could not run, and the
    /// records after all edits where they ran but break the rule of the astrometric solution
    /// (solution_rule).
    std::vector<HeaderKeyword> keywords;
    /// One per record of keywords.
    std::vector<HeaderRecordOrigin> origins;
    /// Why an edit could not run (by itself or on this header); nothing when all ran.
    std::optional<std::string> problem;
    /// The index of that edit.
    std::size_t failed_edit = 0;
    /// Whether the problem is the rule of the astrometric solution: every edit ran, and the
    /// result changes the solution in part. Such edits are not applied either.
    bool solution_rule = false;
};

/// Applies the edits in their order to the keywords of the metadata (see the top of this file).
/// Never throws for a problem of the edits; the result says it.
[[nodiscard]] HeaderEditResult apply_header_edits(const ImageMetadata& metadata,
                                                  std::span<const HeaderEdit> edits);

// --- Records written by the writers -------------------------------------------------------------

/// Whether the file writers write the keyword themselves, from the image or about the file, so
/// that the header an image holds never has it: SIMPLE, XTENSION, BITPIX, NAXIS, NAXISn, EXTEND,
/// PCOUNT, GCOUNT, GROUPS, BSCALE, BZERO, BLANK, ROWORDER, DATE (the time a FITS file was
/// written, 4.4.2.1; DATE-OBS and the other times of the exposure are ordinary keywords),
/// CHECKSUM, DATASUM, CONTINUE and END. Readers leave them out.
[[nodiscard]] bool written_by_writers(std::string_view name);

/// Why the keyword cannot be edited, for a keyword written by the writers.
[[nodiscard]] std::string written_by_writers_reason(std::string_view name);

/// The records the FITS writer writes before the header of an image of the size, as they will
/// stand in the file; BITPIX without a value, since the sample format chosen when saving sets it,
/// and DATE without one, since it is the time of the save. For showing them beside the header.
[[nodiscard]] std::vector<HeaderKeyword>
records_written_by_writers(std::size_t width, std::size_t height, std::size_t channels);

// --- Keywords that Starbench reads ---------------------------------------------------------------

/// A use of a keyword by Starbench: who reads it (a process, a command or a part of the program)
/// and what for.
struct KeywordUse {
    std::string reader;
    std::string purpose;

    friend bool operator==(const KeywordUse&, const KeywordUse&) = default;
};

/// What Starbench reads the keyword for; empty for a keyword nothing reads. The table behind it
/// names every keyword that the engine reads by name (tests/image_header_test.cpp checks the
/// engine's sources against it); a keyword whose name the user chooses (the weight keyword of
/// Integration, the input pedestal of Calibration under another name) is not in it.
[[nodiscard]] std::vector<KeywordUse> keyword_uses(std::string_view name);

/// The names the table of keyword_uses lists by name, and the families it lists by pattern, as
/// text ("NOISEnn", "the world coordinate keywords"), for documentation and tests.
[[nodiscard]] std::vector<std::string> keyword_use_names();

/// Whether the keyword belongs to the astrometric solution of the metadata: the metadata has a
/// solution that read_world_coordinates reads, and the keyword is a world coordinate keyword.
[[nodiscard]] bool holds_solution(const ImageMetadata& metadata, std::string_view name);

// --- Properties ---------------------------------------------------------------------------------

/// A typed property of an image, as XISF names its types (8.3): Boolean, Int32, UInt32, Float64,
/// String, F64Vector, F64Matrix, ByteArray.
struct ImageProperty {
    /// Starbench's identifier, such as "Image:Width" or "Astrometry:LinearTransformation".
    std::string identifier;
    std::string type;
    /// The number of elements of a vector ("2") or the rows and columns of a matrix ("2x2");
    /// empty for a scalar or a text.
    std::string size;
    /// The value as text; a long vector or matrix shortened with "..." after its first elements,
    /// a long text after its first characters.
    std::string value;
    /// What it is, in a few words.
    std::string description;

    friend bool operator==(const ImageProperty&, const ImageProperty&) = default;
};

/// The typed properties Starbench holds about an image of the size with the metadata: its
/// geometry, the astrometric solution where its keywords hold one (reference point and pixel,
/// linear transformation, distortion polynomials, pixel scale, rotation, centre), the ICC
/// profile and the display function. XISF properties of a file are not kept when it is read;
/// its FITS keywords are.
[[nodiscard]] std::vector<ImageProperty> image_properties(const ImageMetadata& metadata,
                                                          std::size_t width, std::size_t height,
                                                          std::size_t channels);

} // namespace starbench
