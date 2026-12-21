// SPDX-License-Identifier: GPL-3.0-or-later

// The reader of FITS binary tables (src/catalogue/fits_table.h) on tables that the tests' own
// writer (FitsTableWriter, catalogue_test_support.h) lays out as the FITS Standard 4.0, section
// 7.3, describes them: every column type it reads, undefined values, columns it passes over or
// refuses, columns in any order, rows with padding, empty tables, other HDUs before the table,
// and bytes that end early or are no FITS file at all.

#include "catalogue_test_support.h"

#include "catalogue/fits_table.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

using Catch::Matchers::ContainsSubstring;
using starbench::detail::FitsTable;
using starbench::detail::FitsTableError;
using starbench::test::FitsTableWriter;

namespace {

/// The kind and message of the error that reading the bytes gives; fails when they are read.
std::pair<FitsTableError::Kind, std::string> refusal(const std::string& bytes) {
    try {
        const FitsTable table(bytes);
        for (std::size_t row = 0; row < table.rows(); ++row) {
            for (std::size_t c = 0; c < table.columns().size(); ++c) {
                if (table.columns()[c].type == 'L') {
                    (void)table.logical(row, c);
                }
            }
        }
    } catch (const FitsTableError& error) {
        return {error.kind(), error.what()};
    }
    FAIL("the bytes were read as a table");
    return {};
}

/// A table of the seven column types the reader reads, with nulls in its third row, and columns
/// of other types between them.
FitsTableWriter all_types() {
    FitsTableWriter writer;
    writer.add_column("flag", "L");
    writer.add_column("text", "5A");
    writer.add_column("byte", "B", {{"TNULL", "7"}});
    writer.add_column("short", "1I", {{"TNULL", "-1"}});
    writer.add_column("bits", "3X");
    writer.add_column("int", "J", {{"TNULL", "-2147483648"}});
    writer.add_column("long", "K", {{"TNULL", "-9223372036854775808"}, {"TUCD", "'meta.id'"}});
    writer.add_column("complex", "C");
    writer.add_column("single", "E", {{"TUNIT", "'mag'"}});
    writer.add_column("double", "D", {{"TUNIT", "'deg'"}});
    writer.add_column("", "J");
    writer.add_keyword("COMMENT", "");
    const auto row = [&](char flag, std::int64_t byte, std::int64_t shorter, std::int64_t integer,
                         std::int64_t longer, float single, double real) {
        writer.bytes(std::string(1, flag))
            .bytes("abcde")
            .integer(byte, 1)
            .integer(shorter, 2)
            .bytes("\xA0")
            .integer(integer, 4)
            .integer(longer, 8)
            .single(1.0F)
            .single(2.0F)
            .single(single)
            .real(real)
            .integer(99, 4);
        writer.end_row();
    };
    row('T', 255, -32768, 2147483647, 4295098369LL * 1000000007LL, 2.5036576F, 346.19050678740496);
    row('F', 0, 32767, -2147483647, std::numeric_limits<std::int64_t>::max(), -0.0F, -1e300);
    // Undefined values: 0 for a logical, TNULLn for an integer, NaN for a real (here with a sign
    // and a payload, which change nothing).
    row(0, 7, -1, std::numeric_limits<std::int32_t>::min(),
        std::numeric_limits<std::int64_t>::min(), std::bit_cast<float>(0xFFC00001U),
        std::bit_cast<double>(0x7FF0000000000001ULL));
    return writer;
}

} // namespace

TEST_CASE("A FITS binary table is read by the names of its columns", "[catalogue][fits]") {
    const std::string bytes = all_types().file();
    REQUIRE(starbench::detail::is_fits_file(bytes));
    CHECK(bytes.size() % 2880 == 0);
    const FitsTable table(bytes);
    REQUIRE(table.rows() == 3);
    CHECK(table.row_bytes() == 1 + 5 + 1 + 2 + 1 + 4 + 8 + 8 + 4 + 8 + 4);
    CHECK(table.columns().size() == 11);

    // By name, case ignored; a column without TTYPEn has none.
    CHECK(table.find("LONG") == table.find("long"));
    CHECK(table.find("double") == 9U);
    CHECK_FALSE(table.find("missing"));
    CHECK_FALSE(table.find(""));
    const std::size_t flag = table.column("flag", "L");
    const std::size_t byte = table.column("byte", "BIJK");
    const std::size_t shorter = table.column("short", "BIJK");
    const std::size_t integer = table.column("int", "BIJK");
    const std::size_t longer = table.column("long", "K");
    const std::size_t single = table.column("single", "ED");
    const std::size_t real = table.column("double", "ED");

    CHECK(table.logical(0, flag) == true);
    CHECK(table.logical(1, flag) == false);
    CHECK_FALSE(table.logical(2, flag));
    CHECK(table.integer(0, byte) == 255);
    CHECK(table.integer(1, byte) == 0);
    CHECK_FALSE(table.integer(2, byte));
    CHECK(table.integer(0, shorter) == -32768);
    CHECK(table.integer(1, shorter) == 32767);
    CHECK_FALSE(table.integer(2, shorter));
    CHECK(table.integer(0, integer) == 2147483647);
    CHECK(table.integer(1, integer) == -2147483647);
    CHECK_FALSE(table.integer(2, integer));
    CHECK(table.integer(0, longer) == 4295098369LL * 1000000007LL);
    CHECK(table.integer(1, longer) == std::numeric_limits<std::int64_t>::max());
    CHECK_FALSE(table.integer(2, longer));
    // Reals exactly, a float through a double; -0 keeps its sign.
    CHECK(table.real(0, single) == static_cast<double>(2.5036576F));
    CHECK(table.real(1, single) == 0.0);
    CHECK(std::signbit(table.real(1, single)));
    CHECK(table.real(0, real) == 346.19050678740496);
    CHECK(table.real(1, real) == -1e300);
    // Every NaN reads as the one quiet NaN.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    CHECK(std::bit_cast<std::uint64_t>(table.real(2, single)) == std::bit_cast<std::uint64_t>(nan));
    CHECK(std::bit_cast<std::uint64_t>(table.real(2, real)) == std::bit_cast<std::uint64_t>(nan));
}

TEST_CASE("The order of the columns and padding in the rows change nothing", "[catalogue][fits]") {
    FitsTableWriter forward;
    forward.add_column("id", "K");
    forward.add_column("ra", "D");
    FitsTableWriter backward;
    backward.add_column("ra", "D");
    backward.add_column("note", "8A");
    backward.add_column("ID", "K");
    for (std::int64_t i = 0; i < 40; ++i) {
        const double ra = 0.1 * static_cast<double>(i);
        forward.integer(i * 1000, 8).real(ra);
        forward.end_row();
        backward.real(ra).bytes("12345678").integer(i * 1000, 8);
        backward.end_row();
    }
    // Rows wider than their fields (NAXIS1 above their sum), the rest zeros.
    for (const std::string& bytes : {forward.file(), backward.file(), backward.file(13)}) {
        const FitsTable table(bytes);
        REQUIRE(table.rows() == 40);
        const std::size_t id = table.column("id", "K");
        const std::size_t ra = table.column("ra", "D");
        for (std::size_t row = 0; row < 40; ++row) {
            CHECK(table.integer(row, id) == static_cast<std::int64_t>(row) * 1000);
            CHECK(table.real(row, ra) == 0.1 * static_cast<double>(row));
        }
    }
    CHECK(FitsTable(backward.file(13)).row_bytes() == 8 + 8 + 8 + 13);
}

TEST_CASE("An empty table has no data blocks and its columns", "[catalogue][fits]") {
    FitsTableWriter writer;
    writer.add_column("source_id", "K");
    writer.add_column("phot_g_mean_mag", "E");
    const std::string bytes = writer.file();
    // A primary header and the table's, as the archive's empty answers are.
    CHECK(bytes.size() == 2 * 2880);
    const FitsTable table(bytes);
    CHECK(table.rows() == 0);
    CHECK(table.column("source_id", "K") == 0);
    CHECK(table.column("phot_g_mean_mag", "E") == 1);
}

TEST_CASE("The table may follow other HDUs", "[catalogue][fits]") {
    FitsTableWriter writer;
    writer.add_column("value", "J");
    writer.integer(-5, 4);
    writer.end_row();
    const std::string table_hdu = writer.file().substr(2880);
    const auto header = [](std::initializer_list<std::pair<const char*, const char*>> records) {
        std::string text;
        for (const auto& [name, value] : records) {
            text += FitsTableWriter::record(name, value);
        }
        text += FitsTableWriter::record("END", "");
        text.resize((text.size() + 2879) / 2880 * 2880, ' ');
        return text;
    };
    // A primary image of 10 x 3 16-bit values (60 bytes, one block), then an image extension of
    // 3000 bytes (two blocks), then the table.
    const std::string bytes = header({{"SIMPLE", "T"},
                                      {"BITPIX", "16"},
                                      {"NAXIS", "2"},
                                      {"NAXIS1", "10"},
                                      {"NAXIS2", "3"},
                                      {"EXTEND", "T"}}) +
                              std::string(2880, '\1') +
                              header({{"XTENSION", "'IMAGE   '"},
                                      {"BITPIX", "8"},
                                      {"NAXIS", "1"},
                                      {"NAXIS1", "3000"},
                                      {"PCOUNT", "0"},
                                      {"GCOUNT", "1"}}) +
                              std::string(2 * 2880, '\2') + table_hdu;
    const FitsTable table(bytes);
    REQUIRE(table.rows() == 1);
    CHECK(table.integer(0, table.column("value", "J")) == -5);
}

TEST_CASE("Columns the reader does not read are refused with a reason", "[catalogue][fits]") {
    FitsTableWriter writer;
    writer.add_column("text", "5A");
    writer.add_column("pair", "2D");
    writer.add_column("scaled", "J", {{"TSCAL", "2.0"}});
    writer.add_column("offset", "K", {{"TZERO", "9223372036854775808"}});
    writer.add_column("plain", "J", {{"TSCAL", "1.0"}, {"TZERO", "0"}});
    writer.add_column("flag", "L");
    writer.bytes("abcde").real(1.0).real(2.0).integer(1, 4).integer(1, 8).integer(1, 4).bytes("x");
    writer.end_row();
    const FitsTable table(writer.file());
    const auto refused = [&](std::string_view name, std::string_view types) {
        try {
            (void)table.column(name, types);
        } catch (const FitsTableError& error) {
            CHECK(error.kind() == FitsTableError::Kind::malformed);
            return std::string(error.what());
        }
        FAIL("the column was accepted");
        return std::string();
    };
    CHECK_THAT(refused("text", "DE"), ContainsSubstring("has the type A, not one of DE"));
    // A type the caller allows but the reader does not read.
    CHECK_THAT(refused("text", "A"), ContainsSubstring("has the type A"));
    CHECK_THAT(refused("pair", "DE"), ContainsSubstring("holds 2 values a row"));
    CHECK_THAT(refused("scaled", "J"), ContainsSubstring("is scaled"));
    CHECK_THAT(refused("offset", "K"), ContainsSubstring("is scaled"));
    CHECK_THAT(refused("missing", "K"), ContainsSubstring("the column missing is missing"));
    CHECK(table.integer(0, table.column("plain", "J")) == 1);
    // A logical value other than T, F and 0.
    CHECK_THROWS_WITH(table.logical(0, table.column("flag", "L")),
                      ContainsSubstring("neither T, F nor 0"));

    // Headers that are not those of a binary table this reader reads.
    FitsTableWriter unknown;
    unknown.add_column("odd", "Z");
    CHECK(refusal(unknown.file()).first == FitsTableError::Kind::malformed);
    CHECK_THAT(refusal(unknown.file()).second, ContainsSubstring("'Z' is not one of the Standard"));
    std::string narrow = all_types().file();
    const auto naxis1 = narrow.find("NAXIS1  =");
    REQUIRE(naxis1 != std::string::npos);
    narrow.replace(naxis1, 80, FitsTableWriter::record("NAXIS1", "20"));
    CHECK_THAT(refusal(narrow).second, ContainsSubstring("more than NAXIS1 = 20"));
    std::string no_form = all_types().file();
    no_form.replace(no_form.find("TFORM2  ="), 8, "TFORMX  ");
    CHECK_THAT(refusal(no_form).second, ContainsSubstring("TFORM2 is missing"));
}

TEST_CASE("Bytes that end early are an incomplete table, never a short one", "[catalogue][fits]") {
    const FitsTableWriter writer = all_types();
    const std::string bytes = writer.file();
    const std::size_t rows = writer.rows() * writer.row_width();
    // The rows take the last block; the table's header takes two.
    const std::size_t headers = bytes.size() - 2880;
    REQUIRE(headers == 3 * 2880);
    REQUIRE(headers + rows < bytes.size());
    // Without the fill after the rows, the table is whole.
    CHECK(FitsTable(bytes.substr(0, headers + rows)).rows() == 3);
    for (const std::size_t size :
         {std::size_t{100}, std::size_t{2880}, std::size_t{2880 + 800}, std::size_t{2 * 2880 + 160},
          headers, headers + rows / 2, headers + rows - 1}) {
        CAPTURE(size);
        const auto [kind, message] = refusal(bytes.substr(0, size));
        CHECK(kind == FitsTableError::Kind::incomplete);
        if (size >= headers) {
            CHECK_THAT(message, ContainsSubstring("the table ends after " +
                                                  std::to_string(size - headers) + " of the " +
                                                  std::to_string(rows) + " bytes of its 3 rows"));
        }
    }
    // A header that says more rows than the bytes hold beyond the fill.
    std::string more = bytes;
    more.replace(more.find("NAXIS2  ="), 80, FitsTableWriter::record("NAXIS2", "1000"));
    CHECK(refusal(more).first == FitsTableError::Kind::incomplete);
}

TEST_CASE("Bytes that are no FITS file are told apart", "[catalogue][fits]") {
    const std::string table = all_types().file();
    CHECK(starbench::detail::is_fits_file(table));
    std::string not_simple = table;
    not_simple.replace(0, 80, FitsTableWriter::record("SIMPLE", "F"));
    for (const std::string& bytes :
         {std::string(), std::string("SIMPLE  = "), not_simple, table.substr(1),
          std::string("source_id,ra,dec\n1,2,3\n"),
          std::string("<?xml version=\"1.0\"?>\n<VOTABLE version=\"1.4\">\n<RESOURCE>\n<INFO "
                      "name=\"QUERY_STATUS\" value=\"OK\"/>\n</RESOURCE>\n</VOTABLE>\n")}) {
        CHECK_FALSE(starbench::detail::is_fits_file(bytes));
        const auto [kind, message] = refusal(bytes);
        CHECK(kind == FitsTableError::Kind::malformed);
        CHECK_THAT(message, ContainsSubstring("do not start with SIMPLE = T"));
    }
    // A FITS file with an image and no table: the bytes end before one.
    CHECK(refusal(table.substr(0, 2880)).first == FitsTableError::Kind::incomplete);
}
