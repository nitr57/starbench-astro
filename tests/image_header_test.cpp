// SPDX-License-Identifier: GPL-3.0-or-later

// The header edits of starbench/header_keywords.h and the process image_header: the text form, the
// rules of the FITS Standard 4.0 they keep, the records written by the writers, the solution
// rule, the history step in a document, and the way the header comes back from a FITS file.
// Headers are made up; no real observation is used.

#include "colour_profile_support.h"
#include "io/fits_format.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/header_keywords.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;

namespace starbench {
namespace {

ImageMetadata sample_header() {
    ImageMetadata metadata;
    metadata.keywords = {
        {"OBJECT", std::string("Test field"), "made up"},
        {"EXPTIME", 120.0, "seconds"},
        {"GAIN", std::int64_t{100}, ""},
        {"COMMENT", std::monostate{}, "first comment"},
        {"HISTORY", std::monostate{}, "step one"},
        {"HISTORY", std::monostate{}, "step two"},
        {"COOLED", true, "sensor cooled"},
    };
    return metadata;
}

std::vector<HeaderEdit> edits_of(std::string_view text) {
    const HeaderEditsReading reading = read_header_edits(text);
    INFO(text);
    INFO(reading.problem.value_or(""));
    REQUIRE_FALSE(reading.problem);
    return reading.edits;
}

std::vector<HeaderKeyword> applied(const ImageMetadata& metadata, std::string_view text) {
    const auto edits = edits_of(text);
    const HeaderEditResult result = apply_header_edits(metadata, edits);
    INFO(result.problem.value_or(""));
    REQUIRE_FALSE(result.problem);
    return result.keywords;
}

std::string problem_of(const ImageMetadata& metadata, std::string_view text) {
    const HeaderEditsReading reading = read_header_edits(text);
    if (reading.problem) {
        return *reading.problem;
    }
    const HeaderEditResult result = apply_header_edits(metadata, reading.edits);
    REQUIRE(result.problem);
    // The header as it was; edits that break only the rule of the solution show their result.
    if (!result.solution_rule) {
        CHECK(result.keywords == metadata.keywords);
    }
    return *result.problem;
}

std::vector<std::string> names(const std::vector<HeaderKeyword>& keywords) {
    std::vector<std::string> result;
    for (const auto& keyword : keywords) {
        result.push_back(keyword.name);
    }
    return result;
}

/// A made-up solution with distortion.
WorldCoordinates made_up_solution() {
    WorldCoordinates solution;
    solution.reference = {123.25, 45.5};
    solution.reference_pixel = {31.5, 23.5};
    solution.matrix = {-2.5e-4, 1.0e-6, 1.2e-6, 2.5e-4};
    solution.distortion.a = SipPolynomial(2);
    solution.distortion.a.set_coefficient(2, 0, 1.5e-6);
    solution.distortion.b = SipPolynomial(2);
    solution.distortion.b.set_coefficient(0, 2, -2.0e-6);
    return solution;
}

const Process& header_process() {
    const Process* process = find_process("image_header");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet header_parameters(std::string_view edits) {
    ParameterSet parameters = header_process().default_parameters();
    parameters.set("edits", std::string(edits));
    return parameters;
}

Image small_image(std::size_t channels = 1) {
    Image image(4, 3, channels);
    const auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(i) / 64.0F;
    }
    image.metadata() = sample_header();
    return image;
}

} // namespace

// --- Text form -----------------------------------------------------------------------------------

TEST_CASE("Header edits: every kind of edit reads back from its text", "[image_header]") {
    const std::string text = "set FILTER = 'Ha' / filter used\n"
                             "set EXPTIME = 300.5\n"
                             "set GAIN / no unit\n"
                             "set GAIN /\n"
                             "set HISTORY#2 'changed text'\n"
                             "set UNDEF =\n"
                             "set FLAG = T / a logical\n"
                             "set NUMBER = -9223372036854775808\n"
                             "add NOTE after OBJECT = 'it''s here' / quoted\n"
                             "add HISTORY at start 'first of all'\n"
                             "add '' before EXPTIME 'blank name text'\n"
                             "add LAST = 1E-300\n"
                             "remove COMMENT\n"
                             "remove HISTORY#1\n"
                             "rename COOLED to CCDCOOL\n"
                             "move OBJECT at end\n"
                             "move GAIN before EXPTIME\n"
                             "move NOTE after GAIN\n"
                             "move FLAG at start\n";
    const auto edits = edits_of(text);
    REQUIRE(edits.size() == 19);
    CHECK(header_edits_text(edits) == text);
    CHECK(edits_of(header_edits_text(edits)) == edits);

    CHECK(edits[0].kind == HeaderEditKind::set);
    CHECK(edits[0].keyword == KeywordReference{"FILTER", 0});
    CHECK(edits[0].value == HeaderValue{std::string("Ha")});
    CHECK(edits[0].comment == "filter used");
    CHECK_FALSE(edits[2].value);
    CHECK(edits[2].comment == "no unit");
    CHECK(edits[3].comment == "");
    CHECK(edits[4].keyword == KeywordReference{"HISTORY", 2});
    CHECK(edits[4].comment == "changed text");
    CHECK(edits[5].value == HeaderValue{std::monostate{}});
    CHECK_FALSE(edits[5].comment);
    CHECK(edits[6].value == HeaderValue{true});
    CHECK(edits[7].value == HeaderValue{std::int64_t{INT64_MIN}});
    CHECK(edits[8].value == HeaderValue{std::string("it's here")});
    CHECK(edits[8].place == HeaderPlace::after);
    CHECK(edits[8].anchor == KeywordReference{"OBJECT", 0});
    CHECK(edits[10].keyword.name.empty());
    CHECK(edits[11].value == HeaderValue{1e-300});
    CHECK(edits[14].new_name == "CCDCOOL");
}

TEST_CASE("Header edits: names and verbs in lower case, blank lines, line ends", "[image_header]") {
    const auto edits = edits_of("  SET filter = 'L'\r\n\n\tRemove  airmass  \n");
    REQUIRE(edits.size() == 2);
    CHECK(edits[0].keyword.name == "FILTER");
    CHECK(edits[1].kind == HeaderEditKind::remove);
    CHECK(edits[1].keyword.name == "AIRMASS");
    CHECK(edits_of("").empty());
    CHECK(edits_of("\n  \n").empty());
}

TEST_CASE("Header edits: values in every FITS form", "[image_header]") {
    const auto value = [](std::string_view text) {
        const HeaderValueReading reading = read_header_value(text);
        INFO(text);
        REQUIRE(reading.value);
        return *reading.value;
    };
    CHECK(value("") == HeaderValue{std::monostate{}});
    CHECK(value("''") == HeaderValue{std::string()});
    CHECK(value("'  lead'") == HeaderValue{std::string("  lead")});
    CHECK(value("'a''b'") == HeaderValue{std::string("a'b")});
    CHECK(value("T") == HeaderValue{true});
    CHECK(value("F") == HeaderValue{false});
    CHECK(value("+42") == HeaderValue{std::int64_t{42}});
    CHECK(value("4.0D+2") == HeaderValue{400.0});
    CHECK(value("-2E-3") == HeaderValue{-2e-3});
    CHECK(value("0.1") == HeaderValue{0.1});
    for (const std::string_view wrong :
         {"'open", "'a' b", "abc", "1.5.2", "(1, 2)", "1E999", "99999999999999999999x"}) {
        INFO(wrong);
        const HeaderValueReading reading = read_header_value(wrong);
        CHECK_FALSE(reading.value);
        CHECK_FALSE(reading.problem.empty());
    }
    // The text of each value reads back as the same value.
    for (const HeaderValue& v :
         {HeaderValue{std::monostate{}}, HeaderValue{true}, HeaderValue{std::int64_t{-7}},
          HeaderValue{0.1}, HeaderValue{-3.0000000000000004}, HeaderValue{1e300}, HeaderValue{2.0},
          HeaderValue{std::string("x'y")}}) {
        CHECK(value(header_value_text(v)) == v);
    }
    CHECK(header_value_text(2.0).find_first_of(".E") != std::string::npos);
}

TEST_CASE("Header edits: mistakes in the text name the place", "[image_header]") {
    const auto mistake = [](std::string_view text) {
        const HeaderEditsReading reading = read_header_edits(text);
        INFO(text);
        REQUIRE(reading.problem);
        return reading;
    };
    CHECK_THAT(*mistake("change X = 1").problem, ContainsSubstring("set, add, remove"));
    CHECK(mistake("set A = 1\nset B = abc").offset == 18);
    CHECK(mistake("set A = 1\nset B = abc").edits.size() == 1);
    CHECK_THAT(*mistake("set FILTER").problem, ContainsSubstring("set needs"));
    CHECK_THAT(*mistake("add FILTER").problem, ContainsSubstring("add needs"));
    CHECK_THAT(*mistake("add X#2 = 1").problem, ContainsSubstring("no number"));
    CHECK_THAT(*mistake("set X#0 = 1").problem, ContainsSubstring("from 1"));
    CHECK_THAT(*mistake("set HISTORY = 1").problem, ContainsSubstring("quotes"));
    CHECK_THAT(*mistake("add HISTORY 'open").problem, ContainsSubstring("not closed"));
    CHECK_THAT(*mistake("rename A B").problem, ContainsSubstring("rename NAME to"));
    CHECK_THAT(*mistake("move A").problem, ContainsSubstring("at start"));
    CHECK_THAT(*mistake("move A at middle").problem, ContainsSubstring("'start' or 'end'"));
    CHECK_THAT(*mistake("remove A B").problem, ContainsSubstring("unexpected"));
}

// --- Rules ---------------------------------------------------------------------------------------

TEST_CASE("Header edits: keyword names follow 4.1.2.1", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    CHECK(normal_keyword_name("date-obs") == "DATE-OBS");
    CHECK(normal_keyword_name("A_B-9") == "A_B-9");
    CHECK(normal_keyword_name("") == "");
    CHECK_FALSE(normal_keyword_name("TOOLONGNAME"));
    CHECK_FALSE(normal_keyword_name("A B"));
    CHECK_FALSE(normal_keyword_name("A.B"));
    CHECK_FALSE(normal_keyword_name("\xc3\x84"));
    CHECK_THAT(problem_of(metadata, "set TOOLONGNAME = 1"), ContainsSubstring("4.1.2.1"));
    CHECK_THAT(problem_of(metadata, "set A.B = 1"), ContainsSubstring("eight characters"));
    // Lower case is taken as upper case.
    const auto keywords = applied(metadata, "set exptime = 60.0");
    CHECK(keywords[1] == HeaderKeyword{"EXPTIME", 60.0, "seconds"});
}

TEST_CASE("Header edits: records the writers write cannot be edited", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    for (const std::string_view name :
         {"SIMPLE", "BITPIX", "NAXIS", "NAXIS1", "NAXIS3", "EXTEND", "BZERO", "BSCALE", "BLANK",
          "ROWORDER", "DATE", "CHECKSUM", "DATASUM", "CONTINUE", "END", "XTENSION", "PCOUNT",
          "GCOUNT", "GROUPS"}) {
        INFO(name);
        CHECK(written_by_writers(name));
        CHECK_FALSE(written_by_writers_reason(name).empty());
        CHECK(problem_of(metadata, "set " + std::string(name) + " = 1") ==
              written_by_writers_reason(name));
        CHECK(problem_of(metadata, "rename EXPTIME to " + std::string(name)) ==
              written_by_writers_reason(name));
    }
    CHECK_FALSE(written_by_writers("EXPTIME"));
    CHECK(written_by_writers("bitpix"));
    // The time the file was written is the writer's; the times of the exposure are the image's.
    CHECK_THAT(written_by_writers_reason("DATE"), ContainsSubstring("4.4.2.1"));
    for (const std::string_view name : {"DATE-OBS", "DATE-END", "DATE-AVG", "DATE-LOC"}) {
        INFO(name);
        CHECK_FALSE(written_by_writers(name));
    }

    const auto records = records_written_by_writers(5, 4, 3);
    CHECK(names(records) == std::vector<std::string>{"SIMPLE", "BITPIX", "NAXIS", "NAXIS1",
                                                     "NAXIS2", "NAXIS3", "ROWORDER", "DATE"});
    CHECK(records[3].value == HeaderValue{std::int64_t{5}});
    // The save sets it: no value before.
    CHECK(records.back().value == HeaderValue{});
    CHECK(names(records_written_by_writers(5, 4, 1)).size() == 7);
    // The list matches what the FITS writer writes before the header.
    for (const auto& record : records) {
        CHECK(written_by_writers(record.name));
    }
}

TEST_CASE("Header edits: only ASCII text from 32 to 126", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    CHECK_THAT(problem_of(metadata, "set OBJECT = 'Caf\xc3\xa9'"), ContainsSubstring("ASCII"));
    CHECK_THAT(problem_of(metadata, "set OBJECT / caf\xc3\xa9"), ContainsSubstring("ASCII"));
    CHECK_THAT(problem_of(metadata, "add HISTORY 'tab\there'"), ContainsSubstring("ASCII"));
    HeaderEdit edit{.kind = HeaderEditKind::set, .keyword = {"NOTE", 0}};
    edit.value = std::string("line\nend");
    CHECK(header_edit_problem(edit));
}

TEST_CASE("Header edits: string lengths of 4.2.1 and commentary of 4.4.2.4", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    // A reserved keyword holds at most 68 characters.
    const std::string sixty_eight(68, 'a');
    CHECK(applied(metadata, "set OBJECT = '" + sixty_eight + "' /")[0].value ==
          HeaderValue{sixty_eight});
    CHECK_THAT(problem_of(metadata, "set OBJECT = '" + sixty_eight + "b'"),
               ContainsSubstring("68"));
    // Quotes count twice in the record.
    CHECK(applied(metadata, "set OBJECT = '" + std::string(68, '\'') + "' /")[0].value ==
          HeaderValue{std::string(34, '\'')});
    CHECK_THAT(problem_of(metadata, "set OBJECT = '" + std::string(70, '\'') + "'"),
               ContainsSubstring("a quote counts twice"));
    // Other keywords are continued over CONTINUE records.
    const std::string long_value(200, 'x');
    CHECK(applied(metadata, "set NOTE = '" + long_value + "' / a long one")[7] ==
          HeaderKeyword{"NOTE", long_value, "a long one"});
    // Commentary text holds at most 72 characters.
    const std::string seventy_two(72, 'c');
    CHECK(applied(metadata, "add HISTORY '" + seventy_two + "'").back().comment == seventy_two);
    CHECK_THAT(problem_of(metadata, "add HISTORY '" + seventy_two + "c'"), ContainsSubstring("72"));
    CHECK_THAT(problem_of(metadata, "add '' ''"), ContainsSubstring("blank name and no text"));
    // Trailing spaces of strings and texts are not significant and are dropped; leading ones stay.
    CHECK(applied(metadata, "set NOTE = '  x  '")[7].value == HeaderValue{std::string("  x")});
    CHECK(applied(metadata, "add COMMENT '  y  '").back().comment == "  y");
}

TEST_CASE("Header edits: an empty string differs from no value", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    const auto keywords = applied(metadata, "set EMPTY = ''\nset NONE =");
    CHECK(keywords[7] == HeaderKeyword{"EMPTY", std::string(), ""});
    CHECK(keywords[8] == HeaderKeyword{"NONE", std::monostate{}, ""});
    // Both come back from a FITS file as they were.
    for (const auto& keyword : {keywords[7], keywords[8]}) {
        const auto back = detail::read_fits_keyword_records(detail::fits_keyword_records(keyword));
        REQUIRE(back.size() == 1);
        CHECK(back[0] == keyword);
    }
}

TEST_CASE("Header edits: a comment must fit into its record", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    // A fixed value fills bytes 11 to 30; " / " and the comment follow (4.1.2.3).
    const std::string fits(47, 'k');
    CHECK(applied(metadata, "set GAIN / " + fits)[2].comment == fits);
    const std::string message = problem_of(metadata, "set GAIN / " + fits + "k");
    CHECK_THAT(message, ContainsSubstring("48 characters, and only 47 fit"));
    // A comment that did not fit before is no reason to refuse an edit that does not give one: it
    // stays as it is held, and the FITS writer cuts it as it does without the edit.
    ImageMetadata held = metadata;
    held.keywords[2].comment = fits + "kkk";
    const auto changed = applied(held, "set GAIN = 21.0");
    CHECK(changed[2].value == starbench::HeaderValue(21.0));
    CHECK(changed[2].comment == fits + "kkk");
    CHECK(applied(held, "rename GAIN to EGAIN")[2].comment == fits + "kkk");
    CHECK_THAT(problem_of(held, "set GAIN = 21.0 / " + fits + "k"),
               ContainsSubstring("48 characters, and only 47 fit"));
    // A continued string continues its comment too.
    std::string long_comment;
    while (long_comment.size() < 150) {
        long_comment += "word, ";
    }
    long_comment += "end";
    CHECK(applied(metadata, "set NOTE = '" + std::string(100, 'v') + "' / " + long_comment)[7]
              .comment == long_comment);
    CHECK_THAT(problem_of(metadata,
                          "set NOTE = '" + std::string(100, 'v') + "' / " + std::string(70, 'w')),
               ContainsSubstring("single spaces"));
    CHECK_THAT(problem_of(metadata, "set OBJECT = '" + std::string(68, 'v') + "'"),
               ContainsSubstring("no comment fits"));
}

TEST_CASE("Header edits: set, add and duplicates", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    // set changes value and comment where given and keeps the rest.
    auto keywords = applied(metadata, "set EXPTIME = 60.5");
    CHECK(keywords[1] == HeaderKeyword{"EXPTIME", 60.5, "seconds"});
    keywords = applied(metadata, "set EXPTIME / exposure");
    CHECK(keywords[1] == HeaderKeyword{"EXPTIME", 120.0, "exposure"});
    keywords = applied(metadata, "set GAIN = 'high' /");
    CHECK(keywords[2] == HeaderKeyword{"GAIN", std::string("high"), ""});
    // A missing keyword is added at the end by set, but needs a value.
    keywords = applied(metadata, "set FILTER = 'R'");
    CHECK(keywords.back() == HeaderKeyword{"FILTER", std::string("R"), ""});
    CHECK_THAT(problem_of(metadata, "set FILTER / just a comment"),
               ContainsSubstring("give it a value"));
    CHECK_THAT(problem_of(metadata, "set GAIN#2 = 3"), ContainsSubstring("not 2"));
    // add refuses a second record of a keyword with a value; commentary any number of times.
    CHECK_THAT(problem_of(metadata, "add GAIN = 3"), ContainsSubstring("already"));
    keywords = applied(metadata, "add COMMENT 'again'\nadd COMMENT after COMMENT 'between'");
    CHECK(keywords[3].comment == "first comment");
    CHECK(keywords[4].comment == "between");
    CHECK(keywords.back().comment == "again");
    // A header read from a file may hold duplicates; #n reaches each.
    ImageMetadata duplicates = metadata;
    duplicates.keywords.push_back({"GAIN", std::int64_t{200}, "second"});
    keywords = applied(duplicates, "set GAIN#2 = 300");
    CHECK(keywords[2].value == HeaderValue{std::int64_t{100}});
    CHECK(keywords.back().value == HeaderValue{std::int64_t{300}});
    CHECK_THAT(problem_of(duplicates, "rename EXPTIME to GAIN"), ContainsSubstring("already"));
}

TEST_CASE("Header edits: COMMENT and HISTORY keep their order", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    auto keywords = applied(metadata, "add HISTORY 'step three'\nset HISTORY#1 'step zero'");
    CHECK(keywords[4].comment == "step zero");
    CHECK(keywords[5].comment == "step two");
    CHECK(keywords[7].comment == "step three");
    keywords = applied(metadata, "remove HISTORY#1");
    CHECK(names(keywords) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "COMMENT", "HISTORY", "COOLED"});
    CHECK(keywords[4].comment == "step two");
    keywords = applied(metadata, "move HISTORY#2 before HISTORY#1");
    CHECK(keywords[4].comment == "step two");
    CHECK(keywords[5].comment == "step one");
    // The anchor names the record of the header before the move.
    keywords = applied(metadata, "move HISTORY#1 after HISTORY#2");
    CHECK(keywords[4].comment == "step two");
    CHECK(keywords[5].comment == "step one");
    CHECK(applied(metadata, "move HISTORY#1 before HISTORY#2") == metadata.keywords);
    keywords = applied(metadata, "remove HISTORY");
    CHECK(names(keywords) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "COMMENT", "COOLED"});
    // Removing what is not there does nothing.
    CHECK(applied(metadata, "remove AIRMASS\nremove HISTORY#5") == metadata.keywords);
}

TEST_CASE("Header edits: rename and move", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    auto keywords = applied(metadata, "rename cooled to ccdcool");
    CHECK(keywords[6] == HeaderKeyword{"CCDCOOL", true, "sensor cooled"});
    keywords = applied(metadata, "rename COMMENT to HISTORY");
    CHECK(keywords[3] == HeaderKeyword{"HISTORY", std::monostate{}, "first comment"});
    CHECK_THAT(problem_of(metadata, "rename COMMENT to NOTE"), ContainsSubstring("holds text"));
    CHECK_THAT(problem_of(metadata, "rename GAIN to HISTORY"), ContainsSubstring("holds a value"));
    CHECK_THAT(problem_of(metadata, "rename AIRMASS to X"), ContainsSubstring("has no AIRMASS"));
    CHECK(applied(metadata, "rename GAIN to GAIN") == metadata.keywords);

    keywords = applied(metadata, "move COOLED at start");
    CHECK(names(keywords).front() == "COOLED");
    keywords = applied(metadata, "move OBJECT at end");
    CHECK(names(keywords).back() == "OBJECT");
    keywords = applied(metadata, "move OBJECT after GAIN");
    CHECK(names(keywords) == std::vector<std::string>{"EXPTIME", "GAIN", "OBJECT", "COMMENT",
                                                      "HISTORY", "HISTORY", "COOLED"});
    keywords = applied(metadata, "move COOLED before EXPTIME");
    CHECK(names(keywords)[1] == "COOLED");
    CHECK_THAT(problem_of(metadata, "move AIRMASS at start"), ContainsSubstring("has no AIRMASS"));
    CHECK_THAT(problem_of(metadata, "move GAIN after AIRMASS"),
               ContainsSubstring("has no AIRMASS"));
    CHECK_THAT(problem_of(metadata, "move GAIN after GAIN"), ContainsSubstring("itself"));
}

TEST_CASE("Header edits: all or nothing, with the edit that failed", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    const auto edits = edits_of("set A = 1\nset B = 2\nrename MISSING to C\nset D = 4");
    const HeaderEditResult result = apply_header_edits(metadata, edits);
    REQUIRE(result.problem);
    CHECK(result.failed_edit == 2);
    CHECK(result.keywords == metadata.keywords);
    CHECK(result.origins.size() == metadata.keywords.size());
}

TEST_CASE("Header edits: where each record of the result came from", "[image_header]") {
    const ImageMetadata metadata = sample_header();
    const auto edits =
        edits_of("set GAIN = 5\nadd NOTE at start = 1\nremove COMMENT\nmove COOLED after NOTE");
    const HeaderEditResult result = apply_header_edits(metadata, edits);
    REQUIRE_FALSE(result.problem);
    CHECK(names(result.keywords) == std::vector<std::string>{"NOTE", "COOLED", "OBJECT", "EXPTIME",
                                                             "GAIN", "HISTORY", "HISTORY"});
    REQUIRE(result.origins.size() == 7);
    CHECK_FALSE(result.origins[0].source);
    // Added by the second edit.
    CHECK(result.origins[0].added_by == std::size_t{1});
    CHECK(result.origins[1] == HeaderRecordOrigin{6, std::nullopt, false, true});
    CHECK(result.origins[2] == HeaderRecordOrigin{0, std::nullopt, false, false});
    CHECK(result.origins[4] == HeaderRecordOrigin{2, std::nullopt, true, false});
    // A value set to what it was is no change.
    CHECK_FALSE(apply_header_edits(metadata, edits_of("set GAIN = 100")).origins[2].changed);
}

TEST_CASE("Header edits: a short summary for the history", "[image_header]") {
    CHECK(header_edits_summary(edits_of("set FILTER = 'L'")) == "set FILTER");
    CHECK(header_edits_summary(edits_of("set FILTER = 'L'\nremove HISTORY\nadd '' ' x'")) ==
          "set FILTER, remove HISTORY, add ''");
    CHECK(header_edits_summary(edits_of("remove A\nremove B\nremove C\nremove D")) ==
          "remove A, remove B and 2 more changes");
    CHECK(header_edits_summary({}) == "no changes");
}

// --- The astrometric solution
// ---------------------------------------------------------------------

TEST_CASE("Header edits: a solution is kept whole or removed whole", "[image_header]") {
    ImageMetadata metadata = sample_header();
    write_world_coordinates(metadata, made_up_solution());
    REQUIRE(read_world_coordinates(metadata).solution);
    CHECK(holds_solution(metadata, "CRVAL1"));
    CHECK(holds_solution(metadata, "a_2_0"));
    CHECK_FALSE(holds_solution(metadata, "EXPTIME"));

    const std::string refused = problem_of(metadata, "set EXPTIME = 1\nset CRVAL1 = 10.0");
    CHECK_THAT(refused, ContainsSubstring("CRVAL1 is part of the astrometric solution"));
    CHECK_THAT(refused, ContainsSubstring("Plate Solve"));
    const HeaderEditResult partial =
        apply_header_edits(metadata, edits_of("set EXPTIME = 1\nset CRVAL1 = 10.0"));
    CHECK(partial.failed_edit == 1);
    // The edits ran: the result is there to be shown, and says which rule it breaks.
    CHECK(partial.solution_rule);
    CHECK(partial.keywords != metadata.keywords);
    CHECK(partial.origins.size() == partial.keywords.size());
    // Another problem leaves the header as it was.
    const HeaderEditResult missing =
        apply_header_edits(metadata, edits_of("rename NOWHERE to ELSE"));
    CHECK(missing.problem);
    CHECK_FALSE(missing.solution_rule);
    CHECK(missing.keywords == metadata.keywords);
    CHECK_THAT(problem_of(metadata, "remove CD1_1"), ContainsSubstring("CD1_1"));
    CHECK_THAT(problem_of(metadata, "rename EXPTIME to CDELT1"), ContainsSubstring("CDELT1"));
    CHECK_THAT(problem_of(metadata, "add PC1_1 = 1.0"), ContainsSubstring("PC1_1"));

    // Comments, places and the same values are fine.
    auto keywords = applied(metadata, "set CRVAL1 / changed comment\nmove CRPIX2 at start");
    CHECK(read_world_coordinates(ImageMetadata{keywords, {}, {}}).solution ==
          read_world_coordinates(metadata).solution);
    // Removing every world coordinate keyword removes the solution.
    std::string remove_all;
    for (const auto& keyword : metadata.keywords) {
        if (is_world_coordinate_keyword(keyword.name)) {
            remove_all += "remove " + keyword.name + "\n";
        }
    }
    keywords = applied(metadata, remove_all);
    CHECK_FALSE(read_world_coordinates(ImageMetadata{keywords, {}, {}}).solution);
    CHECK(keywords == sample_header().keywords);

    // Without a solution that Starbench reads, the keywords are free.
    ImageMetadata unsolved = sample_header();
    unsolved.keywords.push_back({"CTYPE1", std::string("RA---TAN"), ""});
    unsolved.keywords.push_back({"CTYPE2", std::string("DEC--TAN"), ""});
    unsolved.keywords.push_back({"CRVAL1", 10.0, ""});
    unsolved.keywords.push_back({"CRVAL2", 20.0, ""});
    REQUIRE_FALSE(read_world_coordinates(unsolved).solution);
    CHECK_FALSE(holds_solution(unsolved, "CRVAL1"));
    CHECK(applied(unsolved, "set CRVAL1 = 11.0")[9].value == HeaderValue{11.0});
}

TEST_CASE("Header edits: a solution that is read stays readable", "[image_header]") {
    // EQUINOX is no world coordinate keyword, but says what FK5 or no reference system means.
    ImageMetadata solved = sample_header();
    write_world_coordinates(solved, made_up_solution());
    ImageMetadata fk5 = solved;
    ImageMetadata unnamed = solved;
    std::erase_if(unnamed.keywords,
                  [](const HeaderKeyword& keyword) { return keyword.name == "RADESYS"; });
    for (HeaderKeyword& keyword : fk5.keywords) {
        if (keyword.name == "RADESYS") {
            keyword.value = std::string("FK5");
        }
    }
    for (const ImageMetadata& metadata : {fk5, unnamed}) {
        REQUIRE(read_world_coordinates(metadata).solution);
        const auto edits =
            edits_of("set EQUINOX = 2000.0 / kept\nset EQUINOX = 1950.0\nset EXPTIME = 1");
        const HeaderEditResult result = apply_header_edits(metadata, edits);
        REQUIRE(result.problem);
        CHECK_THAT(*result.problem, ContainsSubstring("astrometric solution"));
        CHECK_THAT(*result.problem, ContainsSubstring("equinox 1950"));
        CHECK(result.failed_edit == 1);
        // The result is there to be shown, as for a solution changed in part.
        CHECK(result.solution_rule);
        CHECK(result.keywords != metadata.keywords);

        // What leaves the solution readable is free, and so is the edit once it is removed.
        CHECK(
            read_world_coordinates(ImageMetadata{applied(metadata, "set EQUINOX = 2000.0"), {}, {}})
                .solution);
        std::string remove_all = "set EQUINOX = 1950.0\n";
        for (const auto& keyword : metadata.keywords) {
            if (is_world_coordinate_keyword(keyword.name)) {
                remove_all += "remove " + keyword.name + "\n";
            }
        }
        applied(metadata, remove_all);
    }
    // ICRS has no equinox: the solution is read whatever the keyword says.
    applied(solved, "set EQUINOX = 1950.0");
    // A header without a solution that is read is free.
    ImageMetadata old = fk5;
    old.keywords.push_back({"EQUINOX", 1950.0, ""});
    REQUIRE_FALSE(read_world_coordinates(old).solution);
    applied(old, "set EQUINOX = 1975.0");
}

// --- Keywords Starbench reads --------------------------------------------------------------------

TEST_CASE("Keyword uses: the table says who reads a keyword", "[image_header]") {
    CHECK_FALSE(keyword_uses("FOCALLEN").empty());
    CHECK_THAT(keyword_uses("FOCALLEN")[0].reader, ContainsSubstring("Plate Solve"));
    CHECK_FALSE(keyword_uses("pedestal").empty());
    CHECK_FALSE(keyword_uses("NOISE03").empty());
    CHECK_FALSE(keyword_uses("SBOVCNT").empty());
    CHECK_FALSE(keyword_uses("SBOV00").empty());
    CHECK_FALSE(keyword_uses("SSWEIGHT").empty());
    CHECK_FALSE(keyword_uses("SBWGT02").empty());
    CHECK(keyword_uses("SBOV0").empty());
    CHECK(keyword_uses("SBWGT0X").empty());
    CHECK_FALSE(keyword_uses("CRVAL2").empty());
    CHECK_FALSE(keyword_uses("A_1_1").empty());
    CHECK(keyword_uses("NOISE3").empty());
    CHECK(keyword_uses("WINDSPD").empty());
    // Read by a list of names, a pattern or a script, which the check of the sources below cannot
    // see.
    for (const char* name : {"MNOISE00", "PIERSIDE", "ROTATOR", "DATAMIN", "DATAMAX", "DATE-BEG",
                             "MJD-BEG", "TIME-OBS", "ISOSPEED"}) {
        INFO(name);
        CHECK_FALSE(keyword_uses(name).empty());
    }
    CHECK(keyword_uses("MNOISE0").empty());
    const auto read_by = [](std::string_view name, std::string_view reader) {
        const auto uses = keyword_uses(name);
        return std::any_of(uses.begin(), uses.end(), [&](const KeywordUse& use) {
            return use.reader.find(reader) != std::string::npos;
        });
    };
    CHECK(read_by("SKYGRIDA", "Match Fields"));
    CHECK(read_by("SKYGRIDR", "Match Fields"));
    CHECK(read_by("HISTORY", "Dual-Band Separation"));
    CHECK(read_by("CRVAL1", "Star Alignment"));
    CHECK(read_by("FLUXPSCL", "Flux Calibration"));
    CHECK(read_by("CALSENS", "Dual-Band Separation"));
    CHECK(read_by("NSTACK", "Exposure Analysis"));
    const auto names = keyword_use_names();
    CHECK(std::find(names.begin(), names.end(), "EXPTIME") != names.end());
    for (const auto& name : names) {
        CHECK_FALSE(written_by_writers(name));
    }
}

// Every keyword name that the sources of the engine and of the program's preprocessing read by
// a fixed name is in the table of keyword_uses. The check looks for the ways the sources read a
// keyword (numeric_keyword, find, find_keyword, has_keyword, keyword_text, keyword_number,
// first_number, angle_keyword, comparisons of keyword.name, lists of names to try) and takes the
// names in quotes on those lines. It fails when a new reader of a keyword appears and the table
// does not list the keyword; it cannot see a name that a source builds from parts.
TEST_CASE("Keyword uses: the table lists every keyword the sources read by name",
          "[image_header]") {
    const std::filesystem::path root = STARBENCH_SOURCE_ROOT;
    REQUIRE(std::filesystem::is_directory(root / "engine" / "src"));
    const std::regex reading(
        R"((numeric_keyword\(|find\(metadata, "|find_keyword\(|has_keyword\(|keyword_text\()"
        R"(|keyword_number\(|first_number\(|first_of\(|angle_keyword\(|keyword\.name == ")"
        R"(|offset\(metadata, "|sexagesimal\("|axis\("|std::string_view name : \{"))");
    const std::regex quoted_name(R"re("([A-Z][A-Z0-9_-]{0,7})")re");
    // Files that write keywords or read other formats: the writers, the readers of the formats,
    // the catalogue's tables and the world coordinate code (whose keywords count as a family).
    const std::set<std::string> skipped{
        "fits_format.cpp",  "xisf_format.cpp",  "tiff_format.cpp",
        "header_text.cpp",  "fits_table.cpp",   "world_coordinate_keywords.cpp",
        "registration.cpp", "image_header.cpp", "crop.cpp"};
    std::set<std::string> found;
    std::size_t files = 0;
    for (const auto& directory : {root / "engine" / "src", root / "app" / "src"}) {
        for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
            if (entry.path().extension() != ".cpp" ||
                skipped.contains(entry.path().filename().string())) {
                continue;
            }
            if (directory.filename() == "src" && directory.parent_path().filename() == "app" &&
                !entry.path().filename().string().starts_with("preprocessing")) {
                continue;
            }
            ++files;
            std::ifstream file(entry.path());
            std::string line;
            while (std::getline(file, line)) {
                if (line.find("//") != std::string::npos &&
                    line.find_first_not_of(' ') == line.find("//")) {
                    continue;
                }
                if (!std::regex_search(line, reading)) {
                    continue;
                }
                for (std::sregex_iterator i(line.begin(), line.end(), quoted_name), end; i != end;
                     ++i) {
                    // A name that ends in '-' is the start of a value, such as "RA--".
                    if (!(*i)[1].str().ends_with('-')) {
                        found.insert((*i)[1].str());
                    }
                }
            }
        }
    }
    CHECK(files > 50);
    CHECK(found.contains("FOCALLEN"));
    CHECK(found.contains("BAYERPAT"));
    for (const std::string& name : found) {
        INFO(name);
        CHECK(
            (!keyword_uses(name).empty() || written_by_writers(name) || is_text_record_name(name)));
    }
}

// --- Properties ----------------------------------------------------------------------------------

TEST_CASE("Image properties: geometry, solution, profile, display function", "[image_header]") {
    ImageMetadata metadata = sample_header();
    auto properties = image_properties(metadata, 64, 48, 3);
    const auto find = [&](std::string_view identifier) -> const ImageProperty* {
        for (const auto& property : properties) {
            if (property.identifier == identifier) {
                return &property;
            }
        }
        return nullptr;
    };
    REQUIRE(find("Image:Width") != nullptr);
    CHECK(find("Image:Width")->value == "64");
    CHECK(find("Image:ColourSpace")->value == "RGB");
    CHECK(find("Header:Records")->value == "7");
    CHECK(find("Astrometry:ReferencePoint") == nullptr);

    write_world_coordinates(metadata, made_up_solution());
    metadata.icc_profile.assign(132, std::byte{1});
    metadata.display_function = DisplayFunction{};
    properties = image_properties(metadata, 64, 48, 3);
    REQUIRE(find("Astrometry:ReferencePoint") != nullptr);
    CHECK(find("Astrometry:ReferencePoint")->type == "F64Vector");
    CHECK(find("Astrometry:ReferencePoint")->size == "2");
    CHECK(find("Astrometry:ReferencePoint")->value == "123.25, 45.5");
    CHECK(find("Astrometry:ReferencePixel")->value == "32, 24");
    CHECK(find("Astrometry:LinearTransformation")->size == "2x2");
    CHECK(find("Astrometry:LinearTransformation")->value == "[-0.00025, 1E-06] [1.2E-06, 0.00025]");
    REQUIRE(find("Astrometry:DistortionA") != nullptr);
    CHECK(find("Astrometry:DistortionA")->size == "3x3");
    CHECK(find("Astrometry:Mirrored")->type == "Boolean");
    // The name the profile gives itself; these bytes are none.
    CHECK(find("ICCProfile")->value == "132 bytes, without a name");
    CHECK(find("ICCProfile")->size == "132");
    const auto profile = starbench::test::profile_bytes(starbench::test::matrix_profile(
        "Invented\nRGB", starbench::test::adobe_rgb_colorants, starbench::test::gamma_curve(563)));
    metadata.icc_profile = profile;
    for (const std::size_t channels : {1U, 3U}) {
        properties = image_properties(metadata, 64, 48, channels);
        REQUIRE(find("ICCProfile") != nullptr);
        CHECK(find("ICCProfile")->value ==
              std::to_string(profile.size()) + " bytes, \"InventedRGB\"");
    }
    REQUIRE(find("DisplayFunction") != nullptr);
    CHECK(find("DisplayFunction")->size == "4x5");
    CHECK_THAT(find("DisplayFunction")->value, ContainsSubstring("..."));

    // Keywords without a solution Starbench reads say why.
    ImageMetadata wrong = sample_header();
    wrong.keywords.push_back({"CTYPE1", std::string("RA---SIN"), ""});
    wrong.keywords.push_back({"CTYPE2", std::string("DEC--SIN"), ""});
    properties = image_properties(wrong, 64, 48, 1);
    CHECK(find("Astrometry:Problem") != nullptr);
}

// --- The process
// -----------------------------------------------------------------------------------

TEST_CASE("Image Header: the declaration", "[image_header]") {
    const ProcessDeclaration& declaration = header_process().declaration();
    CHECK(declaration.label == "Image Header");
    CHECK(declaration.header_only);
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.makes_selection);
    CHECK_FALSE(declaration.gpu);
    CHECK(header_process().check(header_parameters("set X = 1\nmove X at start")) == std::nullopt);
    const auto problem = header_process().check_problem(header_parameters("set A = 1\nset B ="
                                                                          "\nset C = what"));
    REQUIRE(problem);
    CHECK_THAT(problem->message, ContainsSubstring("mistake"));
    REQUIRE(problem->position);
    CHECK(problem->position->offset == 26);
}

TEST_CASE("Image Header: changes the header and leaves the samples where they are",
          "[image_header]") {
    Image image = small_image();
    const float* before = image.samples().data();
    const std::vector<float> samples(image.samples().begin(), image.samples().end());
    header_process().apply(image, header_parameters("set FILTER = 'Ha'\nremove HISTORY"));
    CHECK(image.samples().data() == before);
    CHECK(std::equal(samples.begin(), samples.end(), image.samples().begin()));
    CHECK(names(image.metadata().keywords) ==
          std::vector<std::string>{"OBJECT", "EXPTIME", "GAIN", "COMMENT", "COOLED", "FILTER"});

    Image other = small_image();
    CHECK_THROWS_WITH(header_process().apply(other, header_parameters("rename NONE to X")),
                      ContainsSubstring("edit 1 (rename NONE to X): the header has no NONE"));
    CHECK(other.metadata() == sample_header());
    const ImageMetadata metadata = header_process().apply_to_metadata(
        sample_header(), header_parameters("remove GAIN"), ImageSize{4, 3, 1});
    CHECK(metadata.keywords.size() == 6);
    CHECK(header_process().change_summary(header_parameters("remove GAIN")) == "remove GAIN");
    CHECK_THROWS_AS(
        find_process("invert")->apply_to_metadata(
            sample_header(), find_process("invert")->default_parameters(), ImageSize{4, 3, 1}),
        std::logic_error);
}

TEST_CASE("Image Header in a document: one metadata step, undo, redo, replay", "[image_header]") {
    Document document(small_image(3));
    const std::size_t steps = document.history().size();
    document.apply(header_process(), header_parameters("set FILTER = 'Ha'\nadd HISTORY 'edited'"));
    REQUIRE(document.history().size() == steps + 1);
    const HistoryStep& step = document.history().back();
    CHECK(step.kind == StepKind::set_metadata);
    CHECK(step.description == "Image Header (set FILTER, add HISTORY)");
    CHECK(step.replayable);
    CHECK_FALSE(step.target);
    REQUIRE(step.process);
    CHECK(step.process->process == "image_header");
    CHECK(document.metadata().keywords.back() == HeaderKeyword{"HISTORY", {}, "edited"});
    const ImageMetadata edited = document.metadata();

    document.undo();
    CHECK(document.metadata() == sample_header());
    document.redo();
    CHECK(document.metadata() == edited);

    // Replayed on another document, the same edits apply to its header.
    Image second_image = small_image();
    second_image.metadata().keywords.erase(second_image.metadata().keywords.begin());
    Document second(std::move(second_image));
    second.replay(process_sequence(document.history()));
    CHECK(second.history().back().kind == StepKind::set_metadata);
    CHECK(second.metadata().keywords.back() == HeaderKeyword{"HISTORY", {}, "edited"});
    CHECK(second.metadata().keywords.size() == 8);

    // A replay that cannot run leaves the document as it was.
    Document third(small_image());
    const std::size_t third_steps = third.history().size();
    ProcessSequence failing;
    failing.steps.push_back(
        ProcessStep::from_parameters(header_parameters("rename NONE to X"), "Image Header"));
    CHECK_THROWS_AS(third.replay(failing), ProcessError);
    CHECK(third.history().size() == third_steps);
    CHECK(third.metadata() == sample_header());

    // A target does not matter: the header belongs to the document.
    document.apply(header_process(), header_parameters("remove FILTER"), document.target());
    CHECK(document.history().back().kind == StepKind::set_metadata);

    // It is no pixel operation.
    CHECK_THROWS_WITH(
        document.add_adjustment_layer(header_process(), header_parameters(""), "Header", 1),
        ContainsSubstring("not its pixels"));
}

// --- Files
// -----------------------------------------------------------------------------------------

TEST_CASE("Image Header: edits survive a FITS file", "[image_header]") {
    const auto directory = test::fresh_directory("image_header_fits");
    Image image = small_image();
    header_process().apply(image, header_parameters("set NOTE = '" + std::string(150, 'n') +
                                                    "' / long string\n"
                                                    "set QUOTE = 'it''s'\n"
                                                    "set EMPTY = ''\n"
                                                    "set NONE = / undefined\n"
                                                    "set REAL = 0.1\n"
                                                    "set TINY = 1E-300\n"
                                                    "set ODD = -3.0000000000000004\n"
                                                    "set BIG = 9223372036854775807\n"
                                                    "set NO = F\n"
                                                    "add HISTORY at start '  indented history'\n"
                                                    "add '' after GAIN 'blank name'\n"
                                                    "set OBJECT = '" +
                                                    std::string(68, 'o') +
                                                    "' /\n"
                                                    "set GAIN / " +
                                                    std::string(47, 'g') +
                                                    "\n"
                                                    "move COOLED before OBJECT"));
    for (const auto format : {SampleFormat::float32, SampleFormat::uint16}) {
        const auto path = directory / "header.fits";
        SaveOptions options;
        options.sample_format = format;
        save_image(image, path, options);
        const Image loaded = load_image(path);
        CHECK(loaded.metadata().keywords == image.metadata().keywords);
    }
}

} // namespace starbench
