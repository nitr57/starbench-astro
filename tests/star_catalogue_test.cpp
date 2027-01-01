// SPDX-License-Identifier: GPL-3.0-or-later

// The star catalogue (starbench/star_catalogue.h) without a network: the sky tiles (HEALPix),
// the requests to the Gaia archive and the reading of its answers, the catalogue format, and the
// queries against a fake archive (catalogue_test_support.h) whose answers have the form of the
// real archive's (and of VizieR's, for the chain of services). The expected answer of a query is
// found by going through every source of the fake sky.

#include "catalogue_test_support.h"
#include "test_support.h"

#include "catalogue/csv.h"
#include "catalogue/gaia_archive.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/sky_density.h"
#include "catalogue/tile_store.h"
#include "text/number_text.h"

#include <starbench/star_catalogue.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <random>
#include <set>
#include <thread>

using Catch::Matchers::ContainsSubstring;
using starbench::CatalogueError;
using starbench::CatalogueSettings;
using starbench::CatalogueSource;
using starbench::ConeQuery;
using starbench::ConeResult;
using starbench::HttpResponse;
using starbench::SkyPosition;
using starbench::test::FakeArchive;

namespace detail = starbench::detail;

namespace {

std::vector<std::int64_t> ids_of(const ConeResult& result) {
    std::vector<std::int64_t> ids;
    for (const auto& star : result.stars) {
        ids.push_back(star.source.source_id);
    }
    return ids;
}

ConeQuery cone(const SkyPosition& centre, double radius, double limit,
               std::size_t max_sources = 0) {
    ConeQuery query;
    query.centre = centre;
    query.radius = radius;
    query.magnitude_limit = limit;
    query.max_sources = max_sources;
    return query;
}

/// A sky with dense patches at the places the tests look at: a field, the north and south poles,
/// across RA 0.
std::vector<CatalogueSource> test_sky() {
    auto sky = starbench::test::random_sky(4000, 7);
    std::int64_t serial = 1'000'000;
    for (const auto& [centre, radius] :
         {std::pair{SkyPosition{83.8, -5.4}, 2.0}, std::pair{SkyPosition{0.0, 90.0}, 2.0},
          std::pair{SkyPosition{180.0, -90.0}, 1.5}, std::pair{SkyPosition{0.1, 20.0}, 1.5}}) {
        auto patch = starbench::test::random_cone(centre, radius, 1500,
                                                  static_cast<unsigned>(serial), serial);
        sky.insert(sky.end(), patch.begin(), patch.end());
        serial += 100'000;
    }
    return sky;
}

/// The values of the sources as bits, NaN included, for comparisons to the last bit.
std::vector<std::array<std::uint64_t, 10>>
source_bits(const std::vector<CatalogueSource>& sources) {
    std::vector<std::array<std::uint64_t, 10>> bits;
    for (const CatalogueSource& s : sources) {
        bits.push_back(
            {static_cast<std::uint64_t>(s.source_id), std::bit_cast<std::uint64_t>(s.position.ra),
             std::bit_cast<std::uint64_t>(s.position.dec), std::bit_cast<std::uint32_t>(s.parallax),
             std::bit_cast<std::uint32_t>(s.pm_ra), std::bit_cast<std::uint32_t>(s.pm_dec),
             std::bit_cast<std::uint32_t>(s.g), std::bit_cast<std::uint32_t>(s.bp),
             std::bit_cast<std::uint32_t>(s.rp), s.has_spectrum ? 1U : 0U});
    }
    return bits;
}

std::shared_ptr<FakeArchive> archive() {
    static const std::vector<CatalogueSource> sky = test_sky();
    return std::make_shared<FakeArchive>(sky);
}

CatalogueSettings online_settings(const std::filesystem::path& cache,
                                  std::shared_ptr<FakeArchive> transport) {
    CatalogueSettings settings;
    settings.cache_folder = cache;
    settings.transport = std::move(transport);
    return settings;
}

} // namespace

TEST_CASE("HEALPix pixels have their known places", "[catalogue]") {
    CHECK(detail::healpix_pixels(0) == 12);
    CHECK(detail::healpix_pixels(6) == 49152);
    // The base pixels: four around the north pole centred at z = 2/3, four on the equator, four
    // around the south pole.
    const double cap = std::asin(2.0 / 3.0) * 180.0 / std::numbers::pi;
    for (int i = 0; i < 4; ++i) {
        CHECK(detail::healpix_pixel(0, {45.0 + 90.0 * i, cap}) == i);
        CHECK(detail::healpix_pixel(0, {90.0 * i, 0.0}) == 4 + i);
        CHECK(detail::healpix_pixel(0, {45.0 + 90.0 * i, -cap}) == 8 + i);
        const SkyPosition centre = detail::healpix_centre(0, i);
        CHECK(centre.ra == Catch::Approx(45.0 + 90.0 * i));
        CHECK(centre.dec == Catch::Approx(cap));
    }
    // The north pole is the last pixel of face 0 at every order (the corner ix = iy = nside - 1).
    CHECK(detail::healpix_pixel(6, {0.0, 90.0}) == 4095);
    CHECK(detail::healpix_pixel(6, {0.0, -90.0}) == 8 * 4096);
}

TEST_CASE("HEALPix pixels nest and contain their centres", "[catalogue]") {
    for (int order : {0, 2, 3}) {
        for (std::int64_t pixel = 0; pixel < detail::healpix_pixels(order); ++pixel) {
            CHECK(detail::healpix_pixel(order, detail::healpix_centre(order, pixel)) == pixel);
        }
    }
    std::mt19937_64 random(3);
    for (int i = 0; i < 2000; ++i) {
        const double z = 2.0 * static_cast<double>(random() >> 11) * 0x1.0p-53 - 1.0;
        const SkyPosition position{360.0 * static_cast<double>(random() >> 11) * 0x1.0p-53,
                                   std::asin(z) * 180.0 / std::numbers::pi};
        const std::int64_t fine = detail::healpix_pixel(12, position);
        CHECK(detail::healpix_pixel(6, position) == fine >> 12);
        CHECK(detail::healpix_pixel(0, position) == fine >> 24);
        const std::int64_t tile = fine >> 12;
        CHECK(starbench::angular_distance(position, detail::healpix_centre(6, tile)) <=
              detail::healpix_radius(6, tile));
        // Gaia's source_id carries the pixel of order 12 in its top bits.
        const std::int64_t source_id = (fine << 35) + 12345;
        CHECK(detail::pixel_of_source_id(6, source_id) == tile);
        CHECK(detail::first_source_id(6, tile) <= source_id);
        CHECK(detail::last_source_id(6, tile) >= source_id);
    }
    CHECK(detail::last_source_id(0, 11) == 6917529027641081855);
}

TEST_CASE("The tiles of a cone hold every point of it, at the poles and across RA 0",
          "[catalogue]") {
    std::mt19937_64 random(11);
    for (const auto& [centre, radius] :
         {std::pair{SkyPosition{83.8, -5.4}, 1.0}, std::pair{SkyPosition{0.0, 90.0}, 1.5},
          std::pair{SkyPosition{123.0, 89.7}, 0.6}, std::pair{SkyPosition{200.0, -89.95}, 0.4},
          std::pair{SkyPosition{359.8, 0.5}, 0.7}, std::pair{SkyPosition{0.05, -30.0}, 2.0},
          std::pair{SkyPosition{10.0, 10.0}, 0.01}, std::pair{SkyPosition{10.0, 10.0}, 40.0}}) {
        const auto tiles = detail::healpix_cone(6, centre, radius);
        REQUIRE(std::is_sorted(tiles.begin(), tiles.end()));
        const auto points =
            starbench::test::random_cone(centre, radius, 500, static_cast<unsigned>(random()), 0);
        for (const auto& point : points) {
            CHECK(std::binary_search(tiles.begin(), tiles.end(),
                                     detail::healpix_pixel(6, point.position)));
        }
        // Not wildly more than the cone needs: its area plus a ring of tiles.
        const double tile_side = 0.92;
        const double area = std::numbers::pi * std::pow(radius + 1.5 * tile_side, 2.0);
        CHECK(static_cast<double>(tiles.size()) <= area / 0.83 + 8.0);
    }
}

TEST_CASE("CSV is read as RFC 4180 has it", "[catalogue]") {
    const auto records = detail::parse_csv("a,b,c\n1,\"x, \"\"y\"\"\",\n\"multi\nline\",2,3\r\n");
    REQUIRE(records);
    REQUIRE(records->size() == 3);
    CHECK((*records)[0] == detail::CsvRecord{"a", "b", "c"});
    CHECK((*records)[1] == detail::CsvRecord{"1", "x, \"y\"", ""});
    CHECK((*records)[2] == detail::CsvRecord{"multi\nline", "2", "3"});
    CHECK(detail::parse_csv("")->empty());
    CHECK_FALSE(detail::parse_csv("a,\"b\n"));
    CHECK_FALSE(detail::parse_csv("a,b\"c\n"));
    CHECK_FALSE(detail::parse_csv("\"a\"b\n"));
}

TEST_CASE("Requests to the Gaia archive", "[catalogue]") {
    CHECK(detail::form_encode("a b&c=d/é") == "a%20b%26c%3Dd%2F%C3%A9");
    const std::int64_t first = detail::first_source_id(6, 463);
    const std::int64_t last = detail::last_source_id(6, 463);
    CHECK(first == 65161457108516864);
    CHECK(last == 65302194596872191);
    // The archive's limit of rows for anonymous queries.
    CHECK(starbench::gaia_archive_row_limit == 50000);
    CHECK(detail::tile_query({{first, last}}, 12.5, 50000) ==
          "SELECT TOP 50000 source_id, ra, dec, parallax, pmra, pmdec, phot_g_mean_mag, "
          "phot_bp_mean_mag, phot_rp_mean_mag, has_xp_sampled FROM gaiadr3.gaia_source WHERE "
          "source_id BETWEEN 65161457108516864 AND 65302194596872191 AND phot_g_mean_mag <= 12.5 "
          "ORDER BY phot_g_mean_mag ASC, source_id ASC");
    const auto tile = detail::tile_request({{first, last}}, 12.5, 50000);
    CHECK(tile.url == "https://gea.esac.esa.int/tap-server/tap/sync");
    CHECK(tile.content_type == "application/x-www-form-urlencoded");
    CHECK(
        tile.body.starts_with("REQUEST=doQuery&LANG=ADQL&FORMAT=fits&QUERY=SELECT%20TOP%2050000"));
    CHECK(starbench::test::form_value(tile.body, "QUERY") ==
          detail::tile_query({{first, last}}, 12.5, 50000));
    const auto csv = detail::tile_request({{first, last}}, 12.5, 50000, detail::AnswerFormat::csv);
    CHECK(csv.body == "REQUEST=doQuery&LANG=ADQL&FORMAT=csv" + tile.body.substr(37));
    // Tiles that do not follow each other: one range each, in parentheses.
    CHECK(detail::tile_query(
              {{first, last}, {detail::first_source_id(6, 470), detail::last_source_id(6, 471)}},
              9.0, 300) ==
          "SELECT TOP 300 source_id, ra, dec, parallax, pmra, pmdec, phot_g_mean_mag, "
          "phot_bp_mean_mag, phot_rp_mean_mag, has_xp_sampled FROM gaiadr3.gaia_source WHERE "
          "(source_id BETWEEN 65161457108516864 AND 65302194596872191 OR source_id BETWEEN "
          "66146619527004160 AND 66428094503714815) AND phot_g_mean_mag <= 9 "
          "ORDER BY phot_g_mean_mag ASC, source_id ASC");
    CHECK_THROWS_AS(detail::tile_query({}, 9.0, 300), std::invalid_argument);
    const auto spectra = detail::spectrum_request({65287454269112321, 65207705316360194});
    CHECK(spectra.url == "https://gea.esac.esa.int/data-server/data");
    CHECK(spectra.body == "RETRIEVAL_TYPE=XP_SAMPLED&ID=65287454269112321%2C65207705316360194"
                          "&RELEASE=Gaia%20DR3&FORMAT=CSV&DATA_STRUCTURE=DATAMODEL_GAIA");
    CHECK(starbench::catalogue_user_agent().starts_with("Starbench/"));
}

TEST_CASE("Answers of the Gaia archive are read, and bad ones refused", "[catalogue]") {
    // The form of a real answer: the header line, a source with every value, one without proper
    // motion (a two-parameter solution), one without BP. The values are invented.
    const std::string answer =
        "source_id,ra,dec,parallax,pmra,pmdec,phot_g_mean_mag,phot_bp_mean_mag,"
        "phot_rp_mean_mag,has_xp_sampled\n"
        "65273744733503489,56.27318406259213,24.157062815330427,6.912847354078231,"
        "17.83620977462136,-39.40517205383467,4.2731633,4.3958216,4.0827494,false\n"
        "65273744733503490,56.3,24.2,,,,12.25,12.6,11.7,false\n"
        "65273744733503491,56.4,24.3,1.5,2.5,-3.5,14.5,,14.1,true\n";
    const auto sources = detail::parse_tile_response({200, "text/csv", answer});
    REQUIRE(sources.size() == 3);
    CHECK(sources[0].source_id == 65273744733503489);
    CHECK(sources[0].position.ra == 56.27318406259213);
    CHECK(sources[0].pm_ra == 17.83620977462136F);
    CHECK(sources[0].g == 4.2731633F);
    CHECK_FALSE(sources[0].has_spectrum);
    CHECK(std::isnan(sources[1].pm_ra));
    CHECK(std::isnan(sources[1].parallax));
    CHECK(std::isnan(sources[2].bp));
    CHECK(sources[2].has_spectrum);

    const auto refused = [](const HttpResponse& response) {
        try {
            (void)detail::parse_tile_response(response);
        } catch (const CatalogueError& error) {
            return std::string(error.what());
        }
        FAIL("the answer was accepted");
        return std::string();
    };
    CHECK_THAT(refused({400, "text/xml",
                        "<VOTABLE>\n<RESOURCE type=\"results\">\n<INFO name=\"QUERY_STATUS\" "
                        "value=\"ERROR\">\nCannot parse query 'a &lt; b'\n</INFO>\n</RESOURCE>"
                        "</VOTABLE>"}),
               ContainsSubstring("refused the request for sources: Cannot parse query 'a < b'"));
    CHECK_THAT(refused({500, "text/html", "<html><body>SERVICE ERROR</body></html>"}),
               ContainsSubstring("HTTP status 500"));
    // A fault of the archive's own: what its page says, and that waiting is what helps.
    CHECK_THAT(refused({500, "text/html",
                        "<html><body><h1>SERVICE ERROR</h1><p>Context: DataRetrieval</p>\n"
                        "<p>Message: Code: -1, msg: Could not retrieve data</p>\n<p>Source: "
                        "Unable to create connection to database</p><p>Cannot process request: "
                        "'x'</p></body></html>"}),
               ContainsSubstring("HTTP status 500 (it says: Code: -1, msg: Could not retrieve "
                                 "data Source: Unable to create connection to database). That "
                                 "is a fault of the archive's own service; try again later"));
    CHECK_THAT(refused({200, "text/csv", "source_id,ra,dec\n1,2,3\n"}),
               ContainsSubstring("the column parallax is missing"));
    CHECK_THAT(refused({200, "text/csv", answer + "65273744733503492,56.4\n"}),
               ContainsSubstring("row 4 has 2 values instead of 10"));
    std::string bad_number = answer;
    bad_number.replace(bad_number.find("12.25"), 5, "12,25");
    CHECK_THAT(refused({200, "text/csv", bad_number}), ContainsSubstring("values instead of"));
    std::string bad_position = answer;
    bad_position.replace(bad_position.find("24.2"), 4, "94.2");
    CHECK_THAT(refused({200, "text/csv", bad_position}), ContainsSubstring("position"));
    CHECK_THAT(refused({200, "text/csv", std::string("\x1f\x8b\x08\x00", 4)}),
               ContainsSubstring("compressed"));
    CHECK_THAT(refused({200, "text/csv", ""}), ContainsSubstring("malformed"));
}

TEST_CASE("FITS answers of the Gaia archive are read, and bad ones refused", "[catalogue]") {
    // The layout of a real answer (the columns, their types and descriptions, nulls as NaN); the
    // values are invented.
    using starbench::test::FitsTableWriter;
    const auto layout = [](FitsTableWriter& writer, bool with_pmdec) {
        writer.add_column("source_id", "K",
                          {{"TCOMM", "'Unique source identifier'"}, {"TUCD", "'meta.id '"}});
        writer.add_column("ra", "D", {{"TUNIT", "'deg     '"}, {"TCOMM", "'Right ascension'"}});
        writer.add_column("dec", "D", {{"TUNIT", "'deg     '"}});
        writer.add_column("parallax", "D", {{"TUNIT", "'mas     '"}});
        writer.add_column("pmra", "D", {{"TUNIT", "'mas.yr**-1'"}});
        if (with_pmdec) {
            writer.add_column("pmdec", "D", {{"TUNIT", "'mas.yr**-1'"}});
        }
        for (const char* name : {"phot_g_mean_mag", "phot_bp_mean_mag", "phot_rp_mean_mag"}) {
            writer.add_column(name, "E", {{"TUNIT", "'mag     '"}});
        }
        writer.add_column("has_xp_sampled", "L", {{"TUCD", "'meta.code.status'"}});
        writer.add_keyword("DATE-HDU", "'2026-12-10T00:00:00'");
    };
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto add = [](FitsTableWriter& writer, std::int64_t id, std::array<double, 5> astrometry,
                        std::array<float, 3> photometry, char flag, bool with_pmdec) {
        writer.integer(id, 8);
        for (std::size_t i = 0; i < astrometry.size(); ++i) {
            if (i != 4 || with_pmdec) {
                writer.real(astrometry[i]);
            }
        }
        for (const float value : photometry) {
            writer.single(value);
        }
        writer.bytes(std::string(1, flag));
        writer.end_row();
    };
    const float nan_single = std::numeric_limits<float>::quiet_NaN();
    const auto answer = [&](bool with_pmdec) {
        FitsTableWriter writer;
        layout(writer, with_pmdec);
        add(writer, 65273744733503489,
            {56.27318406259213, 24.157062815330427, 6.912847354078231, 17.83620977462136,
             -39.40517205383467},
            {4.2731633F, 4.3958216F, 4.0827494F}, 'F', with_pmdec);
        add(writer, 65273744733503490, {56.3, 24.2, nan, nan, nan}, {12.25F, 12.6F, 11.7F}, 'F',
            with_pmdec);
        add(writer, 65273744733503491, {56.4, 24.3, 1.5, 2.5, -3.5}, {14.5F, nan_single, 14.1F},
            'T', with_pmdec);
        return writer.file();
    };
    const std::string table = answer(true);
    const auto sources = detail::parse_tile_response({200, "application/fits", table});
    REQUIRE(sources.size() == 3);
    CHECK(sources[0].source_id == 65273744733503489);
    CHECK(sources[0].position.ra == 56.27318406259213);
    CHECK(sources[0].pm_ra == 17.83620977462136F);
    CHECK(sources[0].g == 4.2731633F);
    CHECK_FALSE(sources[0].has_spectrum);
    CHECK(std::isnan(sources[1].pm_ra));
    CHECK(std::isnan(sources[1].parallax));
    CHECK(std::isnan(sources[2].bp));
    CHECK(sources[2].has_spectrum);
    // The same as the CSV of the same sources, to the last bit.
    const std::string csv = "source_id,ra,dec,parallax,pmra,pmdec,phot_g_mean_mag,"
                            "phot_bp_mean_mag,phot_rp_mean_mag,has_xp_sampled\n"
                            "65273744733503489,56.27318406259213,24.157062815330427,"
                            "6.912847354078231,17.83620977462136,-39.40517205383467,4.2731633,"
                            "4.3958216,4.0827494,false\n"
                            "65273744733503490,56.3,24.2,,,,12.25,12.6,11.7,false\n"
                            "65273744733503491,56.4,24.3,1.5,2.5,-3.5,14.5,,14.1,true\n";
    CHECK(source_bits(sources) == source_bits(detail::parse_tile_response({200, "text/csv", csv})));

    // Not a FITS file, and no error: the archive did not write FITS. A FITS file or an error of
    // the archive is no such answer.
    CHECK(detail::fits_not_written({200, "application/x-votable+xml",
                                    "<VOTABLE>\n<RESOURCE type=\"results\">\n<INFO "
                                    "name=\"QUERY_STATUS\" value=\"OK\"/>\n<TABLE/>\n</RESOURCE>"
                                    "\n<INFO name=\"note\">x</INFO></VOTABLE>"}));
    CHECK(detail::fits_not_written({200, "text/csv", csv}));
    CHECK(detail::fits_not_written({200, "text/html", "<html><body>?</body></html>"}));
    CHECK_FALSE(detail::fits_not_written({200, "application/fits", table}));
    const std::string error = "<VOTABLE>\n<RESOURCE type=\"results\">\n<INFO "
                              "name=\"QUERY_STATUS\" value=\"ERROR\">\nCannot parse query 'a "
                              "&lt; b'\n</INFO>\n</RESOURCE></VOTABLE>";
    CHECK_FALSE(detail::fits_not_written({400, "application/xml", error}));
    CHECK_FALSE(detail::fits_not_written({200, "application/xml", error}));
    CHECK_FALSE(detail::fits_not_written({500, "text/html", "<html>SERVICE ERROR</html>"}));
    CHECK_FALSE(detail::fits_not_written({200, "application/fits", std::string("\x1f\x8b", 2)}));

    // An answer that ends early is incomplete, to be asked for again. The rows (3 of 61 bytes)
    // take the last block.
    const std::size_t rows_at = table.size() - 2880;
    for (const std::size_t size : {std::size_t{3000}, rows_at, rows_at + 182}) {
        CAPTURE(size);
        CHECK_THROWS_AS(
            detail::parse_tile_response({200, "application/fits", table.substr(0, size)}),
            detail::IncompleteAnswer);
    }
    CHECK(detail::parse_tile_response({200, "application/fits", table.substr(0, rows_at + 183)})
              .size() == 3);
    CHECK_THROWS_WITH(
        detail::parse_tile_response({200, "application/fits", table.substr(0, rows_at + 70)}),
        ContainsSubstring("the Gaia archive's answer to the request for sources was cut off: the "
                          "table ends after 70 of the 183 bytes of its 3 rows"));
    // A table without a column, or with a column of another type, is malformed.
    CHECK_THROWS_WITH(detail::parse_tile_response({200, "application/fits", answer(false)}),
                      ContainsSubstring("is malformed: its FITS table cannot be read: the column "
                                        "pmdec is missing"));
    std::string text_id = table;
    text_id.replace(text_id.find("TFORM1  = 'K"), 12, "TFORM1  = 'A");
    text_id.replace(text_id.find("NAXIS1  ="), 80, FitsTableWriter::record("NAXIS1", "54"));
    CHECK_THROWS_WITH(detail::parse_tile_response({200, "application/fits", text_id}),
                      ContainsSubstring("the column source_id has the type A, not one of K"));
    std::string bad_position = table;
    // The dec of the second row, 24.2, made 94.2.
    const auto big_endian = [](double value) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        std::string bytes;
        for (unsigned shift = 64; shift > 0; shift -= 8) {
            bytes.push_back(static_cast<char>((bits >> (shift - 8)) & 0xFFU));
        }
        return bytes;
    };
    bad_position.replace(bad_position.find(big_endian(24.2)), 8, big_endian(94.2));
    CHECK_THROWS_WITH(detail::parse_tile_response({200, "application/fits", bad_position}),
                      ContainsSubstring("the position of source 65273744733503490 is not valid"));
    // An error of the archive, also when FITS was asked for, in its own words.
    CHECK_THROWS_WITH(detail::parse_tile_response({400, "application/xml", error}),
                      ContainsSubstring("refused the request for sources: Cannot parse query "
                                        "'a < b'"));
}

TEST_CASE("FITS and CSV answers of the fake archive give the same sources", "[catalogue]") {
    const auto fake = archive();
    // The tiles of a dense field, with sources without parallax, proper motion or BP among them.
    const auto tiles = detail::healpix_cone(6, {83.8, -5.4}, 0.6);
    const std::string query = detail::tile_query(
        {{detail::first_source_id(6, tiles.front()), detail::last_source_id(6, tiles.back())}},
        16.0, 50000);
    const auto from_fits =
        detail::parse_tile_response({200, "application/fits", fake->tile_table(query)});
    const auto from_csv = detail::parse_tile_response({200, "text/csv", fake->tile_answer(query)});
    REQUIRE(from_fits.size() > 100);
    CHECK(source_bits(from_fits) == source_bits(from_csv));
    CHECK(std::any_of(from_fits.begin(), from_fits.end(),
                      [](const CatalogueSource& source) { return std::isnan(source.pm_ra); }));
    CHECK(std::any_of(from_fits.begin(), from_fits.end(),
                      [](const CatalogueSource& source) { return std::isnan(source.bp); }));
    CHECK(std::any_of(from_fits.begin(), from_fits.end(),
                      [](const CatalogueSource& source) { return source.has_spectrum; }));
    // At most as many rows as the query asks for: a table of exactly that many.
    const std::string top = detail::tile_query(
        {{detail::first_source_id(6, tiles.front()), detail::last_source_id(6, tiles.back())}},
        16.0, 100);
    CHECK(detail::parse_tile_response({200, "application/fits", fake->tile_table(top)}).size() ==
          100);
}

TEST_CASE("Sampled spectra of the archive are read", "[catalogue]") {
    FakeArchive fake({starbench::test::make_source({10.0, 10.0}, 9.0F, 1, true),
                      starbench::test::make_source({10.1, 10.0}, 9.5F, 2, true)});
    const auto& sky = fake.sky();
    const std::string answer = fake.spectrum_answer(detail::integer_text(sky[0].source_id) + "," +
                                                    detail::integer_text(sky[1].source_id));
    CHECK(answer.starts_with("source_id,solution_id,ra,dec,flux,flux_error\n"));
    const auto spectra = detail::parse_spectrum_response({200, "text/csv", answer});
    REQUIRE(spectra.size() == 2);
    CHECK(spectra.at(sky[1].source_id) == starbench::test::fake_spectrum(sky[1].source_id));
    CHECK(detail::parse_spectrum_response({200, "text/csv", ""}).empty());

    std::string short_list = answer;
    short_list.replace(short_list.find("\"("), 2, "\"(1.0E-13, ");
    CHECK_THROWS_WITH(detail::parse_spectrum_response({200, "text/csv", short_list}),
                      ContainsSubstring("more than 343 values"));
    CHECK_THROWS_WITH(
        detail::parse_spectrum_response(
            {200, "text/csv", "source_id,solution_id,ra,dec,flux,flux_error\n5,1,2,3,(1),(2)\n"}),
        ContainsSubstring("1 values instead of 343"));
    CHECK(starbench::SampledSpectrum::wavelength(0) == 336.0);
    CHECK(starbench::SampledSpectrum::wavelength(342) == 1020.0);
}

TEST_CASE("Proper motions move sources to the epoch of an image", "[catalogue]") {
    // 100 mas/yr in right ascension for 10 years: one arcsecond on the sky, two seconds of arc
    // of right ascension at declination 60.
    CatalogueSource source =
        starbench::test::make_source({120.0, 60.0}, 10.0F, 1, false, 100.0F, 0.0F);
    const SkyPosition moved = starbench::position_at_epoch(source, 2026.0);
    CHECK(starbench::angular_distance(source.position, moved) * 3600.0 ==
          Catch::Approx(1.0).epsilon(1e-9));
    CHECK((moved.ra - 120.0) * 3600.0 == Catch::Approx(2.0).epsilon(1e-6));
    CHECK(starbench::position_angle(source.position, moved) == Catch::Approx(90.0).margin(1e-6));
    // Back in time the other way.
    CHECK((starbench::position_angle(source.position,
                                     starbench::position_at_epoch(source, 2006.0))) ==
          Catch::Approx(270.0).margin(1e-6));
    // Across RA 0.
    source = starbench::test::make_source({359.99999, 0.0}, 10.0F, 2, false, 1000.0F, 0.0F);
    const SkyPosition wrapped = starbench::position_at_epoch(source, 2116.0);
    CHECK(wrapped.ra == Catch::Approx(100.0 / 3600.0 - 0.00001).margin(1e-7));
    // Over the pole: 100 arcseconds north from 0.036 arcseconds before it.
    source = starbench::test::make_source({10.0, 89.99999}, 10.0F, 3, false, 0.0F, 1000.0F);
    const SkyPosition over = starbench::position_at_epoch(source, 2116.0);
    CHECK(starbench::angular_distance(source.position, over) * 3600.0 ==
          Catch::Approx(100.0).epsilon(1e-6));
    CHECK(over.ra == Catch::Approx(190.0).margin(1e-6));
    // Without proper motion a source stays.
    source.pm_ra = std::numeric_limits<float>::quiet_NaN();
    CHECK(starbench::position_at_epoch(source, 2030.0) == source.position);
}

TEST_CASE("The catalogue format keeps tiles and spectra exactly", "[catalogue]") {
    const auto folder = starbench::test::fresh_directory("catalogue_store");
    const detail::TileStore store(folder);
    detail::StoredTile tile;
    tile.index = 463;
    tile.complete_through = 14.5;
    tile.fetched = 1'765'000'000;
    tile.sources = {starbench::test::make_source({56.5, 24.1}, 9.0F, 2, true, 20.5F, -45.0F),
                    starbench::test::make_source({56.6, 24.2}, 7.0F, 1, false)};
    tile.sources[1].pm_ra = std::numeric_limits<float>::quiet_NaN();
    tile.sources[1].bp = std::numeric_limits<float>::quiet_NaN();
    store.write_tile(tile);
    const auto read = store.read_tile(463);
    REQUIRE(read);
    CHECK(read->complete_through == 14.5);
    CHECK(read->fetched == 1'765'000'000);
    REQUIRE(read->sources.size() == 2);
    // Sorted by G.
    CHECK(read->sources[0].source_id == tile.sources[1].source_id);
    CHECK(std::isnan(read->sources[0].pm_ra));
    CHECK(std::isnan(read->sources[0].bp));
    CHECK(read->sources[1].position == tile.sources[0].position);
    CHECK(read->sources[1].pm_dec == -45.0F);
    CHECK(read->sources[1].has_spectrum);
    CHECK(std::filesystem::file_size(store.tile_path(463)) == 64 + 2 * 52);
    CHECK(std::filesystem::exists(folder / "starbench-catalogue.txt"));
    CHECK(store.tile_path(463) == folder / "tiles" / "1" / "463.stars");

    const std::int64_t id = tile.sources[0].source_id;
    store.add_spectra(463, {{id, starbench::test::fake_spectrum(id)}});
    store.add_spectra(463, {{id + 1, starbench::test::fake_spectrum(id + 1)}});
    const auto spectra = store.read_spectra(463);
    REQUIRE(spectra.size() == 2);
    CHECK(spectra.at(id) == starbench::test::fake_spectrum(id));
    CHECK(store.spectrum_count(463) == 2);
    CHECK(std::filesystem::file_size(store.spectra_path(463)) == 32 + 2 * 2752);

    // The release the folder and its tiles say they are of, byte for byte: files written before
    // must stay readable. Bytes 40 to 47 are 2016.0, 56 to 59 the number of the release, and the
    // origin follows.
    CHECK(starbench::test::read_file(folder / "starbench-catalogue.txt") ==
          "Starbench star catalogue\nformat 1\ncatalogue Gaia DR3\ntiles HEALPix nested order 6\n");
    const std::string bytes = starbench::test::read_file(store.tile_path(463));
    CHECK(bytes.substr(40, 8) == std::string("\0\0\0\0\0\x80\x9f\x40", 8));
    CHECK(bytes.substr(56, 4) == std::string("\x01\0\0\0", 4));
    // A tile of another release or epoch counts as missing.
    for (const std::size_t at : {std::size_t{46}, std::size_t{56}}) {
        std::string other_release = bytes;
        other_release[at] = static_cast<char>(other_release[at] + 1);
        starbench::test::write_file(store.tile_path(463), other_release);
        CHECK_FALSE(store.read_summary(463));
        CHECK_FALSE(store.read_tile(463));
    }
    starbench::test::write_file(store.tile_path(463), bytes);
    CHECK(store.read_tile(463));

    // A damaged file counts as missing.
    std::filesystem::resize_file(store.tile_path(463), 64 + 52 + 10);
    CHECK_FALSE(store.read_tile(463));
    CHECK_FALSE(store.read_summary(463));

    // A folder of another format version is refused.
    const auto other = starbench::test::fresh_directory("catalogue_store_other");
    starbench::test::write_file(other / "starbench-catalogue.txt",
                                "Starbench star catalogue\nformat 2\n");
    CHECK_THROWS_WITH(detail::TileStore(other), ContainsSubstring("format 2"));
}

TEST_CASE("Clearing a catalogue deletes its files and nothing else", "[catalogue]") {
    const auto folder = starbench::test::fresh_directory("catalogue_clear");
    const detail::TileStore store(folder);
    for (std::int64_t index : {5, 300, 40000}) {
        detail::StoredTile tile;
        tile.index = index;
        tile.complete_through = 12.0;
        store.write_tile(tile);
    }
    starbench::test::write_file(folder / "tiles" / "1" / "notes.txt", "mine");
    starbench::test::write_file(folder / "readme.txt", "mine too");
    CHECK(starbench::catalogue_size(folder) == 3 * 64);
    CHECK(starbench::describe_catalogue(folder).tiles == 3);
    starbench::clear_catalogue(folder);
    CHECK(starbench::catalogue_size(folder) == 0);
    CHECK(starbench::describe_catalogue(folder).tiles == 0);
    CHECK(std::filesystem::exists(folder / "tiles" / "1" / "notes.txt"));
    CHECK(std::filesystem::exists(folder / "readme.txt"));
    CHECK_FALSE(std::filesystem::exists(folder / "tiles" / "0"));
    // A folder that does not exist is empty.
    CHECK(starbench::describe_catalogue(folder / "missing").tiles == 0);
    starbench::clear_catalogue(folder / "missing");
}

TEST_CASE("A query gives the brightest sources of the cone", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_query");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    for (const auto& query : {cone({83.8, -5.4}, 1.2, 12.0), cone({83.8, -5.4}, 1.5, 14.0, 25),
                              cone({0.0, 90.0}, 1.0, 13.0), cone({77.0, 89.6}, 0.8, 16.0),
                              cone({180.0, -90.0}, 1.2, 16.0), cone({359.6, 20.0}, 1.0, 16.0),
                              cone({0.4, 20.2}, 0.6, 11.0, 5)}) {
        const ConeResult result = catalogue->query(query);
        INFO("cone at " << query.centre.ra << ", " << query.centre.dec);
        CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), query));
        CHECK(result.complete_through == query.magnitude_limit);
        for (const auto& star : result.stars) {
            CHECK(star.distance <= query.radius);
            CHECK(star.position == star.source.position);
            CHECK(star.spectrum == nullptr);
        }
    }
    CHECK_THROWS_AS(catalogue->query(cone({10.0, 95.0}, 1.0, 12.0)), std::invalid_argument);
    CHECK_THROWS_AS(catalogue->query(cone({10.0, 5.0}, 0.0, 12.0)), std::invalid_argument);
    CHECK_THROWS_AS(catalogue->query(cone({10.0, 5.0}, 1.0, 40.0)), std::invalid_argument);
}

TEST_CASE("A field is fetched once: the cache answers again", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_cache");
    const auto fake = archive();
    auto settings = online_settings(cache, fake);
    int asked = 0;
    settings.permit_online = [&](const starbench::OnlineQueryNotice& notice) {
        ++asked;
        CHECK(notice.host == "gea.esac.esa.int");
        CHECK(notice.radius == 1.0);
        CHECK(notice.tiles > 0);
        return true;
    };
    const auto catalogue = starbench::open_star_catalogue(settings);
    const ConeQuery query = cone({83.8, -5.4}, 1.0, 13.0);
    const ConeResult first = catalogue->query(query);
    CHECK(asked == 1);
    CHECK(first.fetched_tiles > 0);
    const std::size_t requests = fake->requests();

    const ConeResult again = catalogue->query(query);
    CHECK(fake->requests() == requests);
    CHECK(asked == 1);
    CHECK(again.requests == 0);
    CHECK(again.cached_tiles == first.fetched_tiles);
    CHECK(ids_of(again) == ids_of(first));

    // A brighter limit and a smaller cone inside are answered from the cache too; a fainter
    // limit asks again.
    CHECK(ids_of(catalogue->query(cone({83.9, -5.3}, 0.5, 11.0))) ==
          starbench::test::expected_ids(fake->sky(), cone({83.9, -5.3}, 0.5, 11.0)));
    CHECK(fake->requests() == requests);
    const ConeQuery fainter = cone({83.8, -5.4}, 1.0, 15.0);
    CHECK(ids_of(catalogue->query(fainter)) == starbench::test::expected_ids(fake->sky(), fainter));
    CHECK(fake->requests() > requests);
    CHECK(asked == 2);

    // Another catalogue on the same folder (another run of the program) uses it as well.
    fake->reset_counts();
    const auto later = starbench::open_star_catalogue(online_settings(cache, fake));
    CHECK(ids_of(later->query(fainter)) == starbench::test::expected_ids(fake->sky(), fainter));
    CHECK(fake->requests() == 0);
}

TEST_CASE("Requests cover whole tiles, as many as one answer allows", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_grouping");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    const ConeQuery bright = cone({83.8, -5.4}, 6.0, 9.0);
    const ConeResult result = catalogue->query(bright);
    CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), bright));
    const auto tiles = detail::healpix_cone(6, bright.centre, bright.radius + 2.0 / 60.0);
    // Bright stars: every tile of the cone in one request, as ranges of whole tiles (the tiles
    // of a cone do not all follow each other in the nested order).
    CHECK(fake->tile_requests() == 1);
    CHECK(result.requests == 1);
    CHECK(fake->ranges().size() > 1);
    for (const auto& [first, last] : fake->ranges()) {
        CHECK(first % (std::int64_t{1} << 47) == 0);
        CHECK((last + 1) % (std::int64_t{1} << 47) == 0);
    }
    CHECK(fake->requested_tiles() == tiles);

    // Down to G = 16, the tiles of a cone of 3 degrees in the Milky Way's plane near its centre
    // are expected to hold several answers' worth; at a galactic pole, less than one answer's.
    const auto requests_for = [&](const SkyPosition& centre) {
        fake->reset_counts();
        const ConeQuery deep = cone(centre, 3.0, 16.0);
        CHECK(ids_of(catalogue->query(deep)) == starbench::test::expected_ids(fake->sky(), deep));
        // Every tile once.
        auto asked = fake->requested_tiles();
        std::sort(asked.begin(), asked.end());
        CHECK(asked == detail::healpix_cone(6, deep.centre, deep.radius + 2.0 / 60.0));
        return fake->tile_requests();
    };
    CHECK(requests_for({192.86, 27.13}) == 1);
    CHECK(requests_for({266.4, -28.9}) > 2);
}

TEST_CASE("The density of the sky by the model", "[catalogue]") {
    // The mean over the sphere is 1 at every limit: the mean over the centres of the tiles. Nowhere
    // is it more than the model's value in the galactic centre at G = 16, 6.931 by its formula.
    for (const double limit : {6.0, 9.0, 12.0, 13.5, 16.0, 19.0}) {
        double sum = 0.0;
        double most = 0.0;
        for (std::int64_t tile = 0; tile < 49152; ++tile) {
            const double density =
                detail::relative_sky_density(detail::healpix_centre(6, tile), limit);
            sum += density;
            most = std::max(most, density);
        }
        CAPTURE(limit);
        CHECK(sum / 49152.0 == Catch::Approx(1.0).epsilon(1e-3));
        CHECK(most <= 6.931);
    }
    // The model in single directions, computed apart in NumPy from the formula of
    // docs/methods/catalogue-geometry.md and the galactic pole at 192.85948, +27.12825 with the
    // pole of the sky at the galactic longitude 122.93192; given to four decimals. The galactic
    // latitudes run from 20 to 65 degrees on both sides, where sky_density.h says that the model
    // agrees with counts of Gaia sources, and through the plane. The counts are not in the
    // repository: this holds the model to its formula, not to the sky.
    struct Direction {
        SkyPosition position;
        std::array<double, 4> densities; // at G = 9, 12, 13 and 16
    };
    const std::vector<Direction> directions{
        {{248.6, -17.4}, {1.1369, 1.1328, 1.0859, 0.9960}}, // l 0, b 20
        {{263.9, 35.4}, {0.9460, 0.8289, 0.7427, 0.5775}},  // l 60, b 30
        {{10.7, 17.8}, {0.7431, 0.5714, 0.4990, 0.3601}},   // l 120, b -45
        {{136.3, 26.5}, {0.8015, 0.6391, 0.5580, 0.4025}},  // l 200, b 40
        {{103.6, -69.3}, {1.0350, 0.9536, 0.8647, 0.6943}}, // l 280, b -25
        {{204.0, 4.5}, {0.5897, 0.4051, 0.3532, 0.2535}},   // l 330, b 65
        {{318.0, 48.3}, {1.6910, 2.5946, 3.3408, 4.7710}},  // l 90, b 0
        {{86.4, 28.9}, {1.6908, 2.1950, 2.3422, 2.6242}},   // l 180, b 0
    };
    constexpr std::array<double, 4> limits{9.0, 12.0, 13.0, 16.0};
    for (const Direction& direction : directions) {
        for (std::size_t k = 0; k < limits.size(); ++k) {
            CAPTURE(direction.position.ra, direction.position.dec, limits[k]);
            CHECK(detail::relative_sky_density(direction.position, limits[k]) ==
                  Catch::Approx(direction.densities[k]).margin(1e-4));
        }
    }
    // Densest in the plane towards the galactic centre, thinnest at the galactic poles, the more
    // so the fainter the limit.
    const SkyPosition galactic_centre{266.405, -28.936};
    const SkyPosition anticentre{86.405, 28.936};
    const SkyPosition north_pole{192.859, 27.128};
    const SkyPosition south_pole{12.859, -27.128};
    for (const double limit : {12.0, 16.0}) {
        CAPTURE(limit);
        CHECK(detail::relative_sky_density(galactic_centre, limit) >
              detail::relative_sky_density(anticentre, limit));
        CHECK(detail::relative_sky_density(anticentre, limit) > 1.0);
        CHECK(detail::relative_sky_density(north_pole, limit) < 0.5);
        // The same at both poles (but for the plane's part, all but nothing there).
        CHECK(detail::relative_sky_density(north_pole, limit) ==
              Catch::Approx(detail::relative_sky_density(south_pole, limit)).margin(2e-3));
    }
    CHECK(detail::relative_sky_density(galactic_centre, 16.0) == Catch::Approx(6.9).margin(0.1));
    CHECK(detail::relative_sky_density(galactic_centre, 12.0) <
          detail::relative_sky_density(galactic_centre, 16.0));
}

TEST_CASE("A request whose answer reaches the row limit is split and asked again", "[catalogue]") {
    // Bright stars where the model expects few: the request for the tiles of the cone brings as
    // many rows as the (small) limit of the archive allows, and is split by what it held.
    const SkyPosition field{150.0, 30.0};
    auto sky = starbench::test::random_cone(field, 3.0, 200, 5, 0);
    auto cluster = starbench::test::random_cone(field, 1.2, 900, 6, 10'000);
    for (std::size_t i = 0; i < cluster.size(); ++i) {
        cluster[i].g = 6.0F + 3.0F * static_cast<float>(i) / static_cast<float>(cluster.size());
    }
    sky.insert(sky.end(), cluster.begin(), cluster.end());
    const auto fake = std::make_shared<FakeArchive>(sky);
    fake->set_row_limit(300);
    const auto cache = starbench::test::fresh_directory("catalogue_split");
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    std::vector<starbench::CatalogueProgress> seen;
    starbench::QueryControl control;
    control.figures = [&](const starbench::CatalogueProgress& figures) { seen.push_back(figures); };

    const ConeQuery query = cone(field, 2.0, 9.0);
    const ConeResult result = catalogue->query(query, control);
    CHECK(ids_of(result) == starbench::test::expected_ids(sky, query));
    CHECK(result.complete_through == 9.0);
    // Every tile of the cone was asked for in the first request and once more in the second
    // round.
    const auto tiles = detail::healpix_cone(6, query.centre, query.radius + 2.0 / 60.0);
    auto asked = fake->requested_tiles();
    CHECK(asked.size() == 2 * tiles.size());
    std::sort(asked.begin(), asked.end());
    asked.erase(std::unique(asked.begin(), asked.end()), asked.end());
    CHECK(asked == tiles);
    // The first request reached the limit; the second round asked for its tiles in smaller
    // requests, none of which did.
    const auto requests = fake->received();
    REQUIRE(requests.size() > 2);
    CHECK(result.requests == requests.size());
    for (std::size_t i = 0; i < requests.size(); ++i) {
        const std::string answer =
            fake->tile_answer(starbench::test::form_value(requests[i].body, "QUERY"));
        const auto rows = std::count(answer.begin(), answer.end(), '\n') - 1;
        CAPTURE(i);
        if (i == 0) {
            CHECK(rows == 300);
        } else {
            CHECK(rows < 300);
        }
    }
    // The second round's requests are counted as a step of their own.
    CHECK(std::any_of(seen.begin(), seen.end(), [&](const starbench::CatalogueProgress& figures) {
        return figures.requests == requests.size() - 1;
    }));

    // Asked again, the cache has it all.
    fake->reset_counts();
    CHECK(ids_of(catalogue->query(query)) == ids_of(result));
    CHECK(fake->requests() == 0);
}

/// Ordinary stars around a sky tile (order 6) that holds 2500 more than the archive returns rows
/// (2000): within spread degrees of the tile's centre, G from 10 to 17.
struct DenseTile {
    static constexpr std::size_t row_limit = 2000;
    std::vector<CatalogueSource> sky;
    SkyPosition centre;

    explicit DenseTile(double spread) {
        const SkyPosition dense{150.0, 30.0};
        sky = starbench::test::random_cone(dense, 1.5, 3000, 5, 0);
        centre = detail::healpix_centre(6, detail::healpix_pixel(6, dense));
        constexpr std::size_t cluster = row_limit + 500;
        for (std::size_t i = 0; i < cluster; ++i) {
            const SkyPosition position = starbench::offset_position(
                centre, static_cast<double>(i % 360), spread * static_cast<double>(i % 97) / 97.0);
            sky.push_back(starbench::test::make_source(
                position, 10.0F + 7.0F * static_cast<float>(i) / static_cast<float>(cluster),
                100'000 + static_cast<std::int64_t>(i)));
        }
    }

    [[nodiscard]] std::shared_ptr<FakeArchive> archive() const {
        auto fake = std::make_shared<FakeArchive>(sky);
        fake->set_row_limit(row_limit);
        return fake;
    }
};

TEST_CASE("A tile with more stars than the archive returns rows is asked for in parts",
          "[catalogue]") {
    const DenseTile dense(0.05);
    const auto fake = dense.archive();
    const auto cache = starbench::test::fresh_directory("catalogue_parts");
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));

    // The brightest 100 are in the first answer: nothing more is asked for.
    const ConeQuery brightest = cone(dense.centre, 0.3, 18.0, 100);
    const ConeResult top = catalogue->query(brightest);
    CHECK(ids_of(top) == starbench::test::expected_ids(dense.sky, brightest));
    CHECK(top.complete_through < 18.0);
    CHECK(top.complete_through > 14.0);
    CHECK(fake->ranges().size() == fake->requested_tiles().size());

    // Every star down to the limit, although no answer holds more than 2000.
    fake->reset_counts();
    const ConeQuery all = cone(dense.centre, 0.3, 18.0);
    const ConeResult result = catalogue->query(all);
    CHECK(result.complete_through == 18.0);
    CHECK(ids_of(result) == starbench::test::expected_ids(dense.sky, all));
    CHECK(result.requests == fake->requests());
    // The tile once as a whole, and then in ranges that follow each other and make it up, each
    // of whole pixels of order 12.
    const auto ranges = fake->ranges();
    REQUIRE(ranges.size() >= 3);
    const std::int64_t tile = detail::healpix_pixel(6, dense.centre);
    CHECK(ranges[0] ==
          std::pair{detail::first_source_id(6, tile), detail::last_source_id(6, tile)});
    std::int64_t next = detail::first_source_id(6, tile);
    for (std::size_t i = 1; i < ranges.size(); ++i) {
        CAPTURE(i);
        CHECK(ranges[i].first == next);
        next = ranges[i].second + 1;
        CHECK(next % (std::int64_t{1} << 35) == 0);
    }
    CHECK(next == detail::last_source_id(6, tile) + 1);

    // Asked again, the cache has it all.
    fake->reset_counts();
    CHECK(ids_of(catalogue->query(all)) == ids_of(result));
    CHECK(fake->requests() == 0);
}

TEST_CASE("The parts of a dense tile come from the other services too", "[catalogue]") {
    const DenseTile dense(0.05);
    const ConeQuery all = cone(dense.centre, 0.3, 18.0);
    // Answered from the first requests; the tiles around the dense one are then stored.
    const ConeQuery brightest = cone(dense.centre, 0.3, 18.0, 100);
    const auto expected = starbench::test::expected_ids(dense.sky, all);

    SECTION("VizieR gives them all") {
        const auto fake = dense.archive();
        fake->set_host_mode("gea.esac.esa.int", FakeArchive::Mode::unreachable);
        const auto cache = starbench::test::fresh_directory("catalogue_parts_vizier");
        const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
        const ConeResult result = catalogue->query(all);
        CHECK(result.complete_through == 18.0);
        CHECK(ids_of(result) == expected);
        CHECK(fake->vizier_tile_requests() >= 3);
        fake->reset_counts();
        CHECK(ids_of(catalogue->query(all)) == expected);
        CHECK(fake->requests() == 0);
    }
    SECTION("VizieR gives those that the archive did not answer") {
        const auto fake = dense.archive();
        const auto cache = starbench::test::fresh_directory("catalogue_parts_both");
        const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
        (void)catalogue->query(brightest);
        // The archive answers for the tile and for its first part.
        fake->reset_counts();
        fake->time_out(3, 1);
        const ConeResult result = catalogue->query(all);
        CHECK(result.complete_through == 18.0);
        CHECK(ids_of(result) == expected);
        CHECK(fake->tile_requests() == 3);
        CHECK(fake->vizier_tile_requests() >= 1);
    }
    SECTION("the files of Gaia DR3 give the whole tile") {
        const auto fake = dense.archive();
        fake->serve_files(true);
        const auto cache = starbench::test::fresh_directory("catalogue_parts_files");
        const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
        (void)catalogue->query(brightest);
        fake->reset_counts();
        fake->time_out(3, 1);
        const ConeResult result = catalogue->query(all);
        CHECK(result.complete_through == 18.0);
        CHECK(ids_of(result) == expected);
        CHECK(fake->tile_requests() == 3);
        CHECK(fake->vizier_tile_requests() == 0);
        CHECK(fake->part_requests_for("GaiaSource_") > 0);
    }
}

TEST_CASE("A dense tile keeps its brighter stars when a part of it fails", "[catalogue]") {
    const DenseTile dense(0.05);
    const auto fake = dense.archive();
    const auto cache = starbench::test::fresh_directory("catalogue_parts_failed");
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    const ConeQuery all = cone(dense.centre, 0.3, 18.0);
    // The tiles around the dense one are stored first.
    (void)catalogue->query(cone(dense.centre, 0.3, 18.0, 100));
    fake->reset_counts();
    fake->set_mode_from(3, FakeArchive::Mode::unreachable);
    CHECK_THROWS_WITH(catalogue->query(all),
                      ContainsSubstring("of a dense sky tile") &&
                          ContainsSubstring("(1 sky tile) is kept in the cache"));
    fake->set_mode_from(0, FakeArchive::Mode::normal);
    fake->reset_counts();
    // What was stored answers without a request, as deep as the archive's first answer went.
    ConeQuery stored = all;
    stored.stored_only = true;
    const ConeResult kept = catalogue->query(stored);
    CHECK(fake->requests() == 0);
    CHECK(kept.complete_through > 14.0);
    CHECK(kept.complete_through < 18.0);
    ConeQuery complete = all;
    complete.magnitude_limit = kept.complete_through;
    CHECK(ids_of(kept) == starbench::test::expected_ids(dense.sky, complete));
}

TEST_CASE("Where the archive limits the rows of the smallest part, the answer says how complete "
          "it is",
          "[catalogue]") {
    // All the stars of the cluster at one point: no range of source_id parts them.
    const DenseTile dense(0.0);
    const auto fake = dense.archive();
    const auto cache = starbench::test::fresh_directory("catalogue_capped");
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));

    const ConeQuery all = cone(dense.centre, 0.3, 18.0);
    const ConeResult result = catalogue->query(all);
    CHECK(result.complete_through < 18.0);
    CHECK(result.complete_through > 14.0);
    // Every source up to the completeness, and none fainter.
    ConeQuery complete = all;
    complete.magnitude_limit = result.complete_through;
    CHECK(ids_of(result) == starbench::test::expected_ids(dense.sky, complete));
}

TEST_CASE("Local data wins over online", "[catalogue]") {
    const auto local = starbench::test::fresh_directory("catalogue_local");
    const auto cache = starbench::test::fresh_directory("catalogue_local_cache");
    const auto builder = archive();
    starbench::CatalogueBuildRequest request;
    request.centre = {83.8, -5.4};
    request.radius = 1.5;
    request.magnitude_limit = 14.0;
    const auto report = starbench::build_local_catalogue(local, request, *builder);
    CHECK(report.tiles > 0);
    CHECK(report.fetched_tiles == report.tiles);
    CHECK(report.complete_through == 14.0);
    CHECK(starbench::catalogue_coverage_of(local, {83.8, -5.4}, 1.4) == 14.0);
    CHECK_FALSE(starbench::catalogue_coverage_of(local, {83.8, -5.4}, 3.0));
    const auto coverage = starbench::describe_catalogue(local);
    CHECK(coverage.tiles == report.tiles);
    CHECK(coverage.faintest == 14.0);
    CHECK(coverage.area == Catch::Approx(static_cast<double>(report.tiles) * 0.8393).epsilon(1e-3));

    // Building again keeps what is there.
    builder->reset_counts();
    const auto again = starbench::build_local_catalogue(local, request, *builder);
    CHECK(again.kept_tiles == again.tiles);
    CHECK(builder->requests() == 0);

    const auto online = archive();
    CatalogueSettings settings = online_settings(cache, online);
    settings.local_folder = local;
    bool asked = false;
    settings.permit_online = [&](const starbench::OnlineQueryNotice&) {
        asked = true;
        return true;
    };
    const auto catalogue = starbench::open_star_catalogue(settings);
    const ConeQuery inside = cone({83.8, -5.4}, 1.0, 13.5);
    const ConeResult result = catalogue->query(inside);
    CHECK(ids_of(result) == starbench::test::expected_ids(online->sky(), inside));
    CHECK(online->requests() == 0);
    CHECK_FALSE(asked);
    CHECK(result.local_tiles > 0);
    CHECK(result.fetched_tiles == 0);

    // Partly outside: only the tiles the local catalogue lacks are fetched.
    const ConeQuery beyond = cone({85.5, -5.4}, 1.0, 13.0);
    CHECK(ids_of(catalogue->query(beyond)) == starbench::test::expected_ids(online->sky(), beyond));
    CHECK(asked);
    const auto local_tiles = starbench::describe_catalogue(local).tile_indices;
    for (const auto& [first, last] : online->ranges()) {
        for (const std::int64_t index : local_tiles) {
            CHECK_FALSE((detail::first_source_id(6, index) >= first &&
                         detail::last_source_id(6, index) <= last));
        }
    }

    // The local catalogue alone answers what it covers and says what it lacks.
    const auto alone = starbench::open_local_catalogue(local);
    CHECK(ids_of(alone->query(inside)) == starbench::test::expected_ids(online->sky(), inside));
    CHECK_THROWS_WITH(alone->query(beyond),
                      ContainsSubstring("starbench-cli catalogue download") &&
                          ContainsSubstring("Edit > Settings > Star Catalogue > Download"));
    CHECK_THROWS_WITH(alone->query(cone({83.8, -5.4}, 1.0, 15.0)),
                      ContainsSubstring("has no stars down to G = 15") &&
                          ContainsSubstring("it has it only down to G = 14"));
}

TEST_CASE("Without local data and without online queries the error says what to do",
          "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_offline");
    CatalogueSettings settings;
    settings.cache_folder = cache;
    const auto offline = starbench::open_star_catalogue(settings);
    CHECK_THROWS_WITH(offline->query(cone({83.8, -5.4}, 1.0, 12.0)),
                      ContainsSubstring("online queries are off") &&
                          ContainsSubstring("starbench-cli catalogue download") &&
                          ContainsSubstring("down to G = 12 or fainter") &&
                          ContainsSubstring("Edit > Settings > Star Catalogue"));

    const auto fake = archive();
    settings.transport = fake;
    settings.permit_online = [](const starbench::OnlineQueryNotice&) { return false; };
    CHECK_THROWS_WITH(
        starbench::open_star_catalogue(settings)->query(cone({83.8, -5.4}, 1.0, 12.0)),
        ContainsSubstring("was not allowed"));
    CHECK(fake->requests() == 0);

    // Filled while allowed, the cache answers offline afterwards.
    settings.permit_online = {};
    (void)starbench::open_star_catalogue(settings)->query(cone({83.8, -5.4}, 1.0, 12.0));
    settings.transport = nullptr;
    CHECK(ids_of(starbench::open_star_catalogue(settings)->query(cone({83.8, -5.4}, 1.0, 12.0))) ==
          starbench::test::expected_ids(fake->sky(), cone({83.8, -5.4}, 1.0, 12.0)));
}

TEST_CASE("A query of the stored tiles alone sends nothing and says how deep they go",
          "[catalogue]") {
    const auto local = starbench::test::fresh_directory("catalogue_stored_local");
    const auto cache = starbench::test::fresh_directory("catalogue_stored_cache");
    const auto builder = archive();
    starbench::CatalogueBuildRequest request;
    request.centre = {83.8, -5.4};
    request.radius = 1.5;
    request.magnitude_limit = 12.0;
    (void)starbench::build_local_catalogue(local, request, *builder);

    const auto online = archive();
    CatalogueSettings settings = online_settings(cache, online);
    settings.local_folder = local;
    std::size_t asked = 0;
    settings.permit_online = [&](const starbench::OnlineQueryNotice&) {
        ++asked;
        return true;
    };
    const auto catalogue = starbench::open_star_catalogue(settings);
    std::vector<std::string> messages;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };

    // Deeper than the local catalogue: as deep as it goes.
    ConeQuery deep = cone({83.8, -5.4}, 1.0, 15.0);
    deep.stored_only = true;
    deep.spectra = true;
    const ConeResult result = catalogue->query(deep, control);
    CHECK(result.complete_through == 12.0);
    CHECK(ids_of(result) ==
          starbench::test::expected_ids(online->sky(), cone({83.8, -5.4}, 1.0, 12.0)));
    CHECK(result.local_tiles > 0);
    CHECK(result.cached_tiles == 0);
    CHECK(result.requests == 0);
    CHECK(std::none_of(result.stars.begin(), result.stars.end(),
                       [](const auto& star) { return star.spectrum != nullptr; }));
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages.back(), ContainsSubstring("down to G = 12 come from the local catalogue"));

    // Within what is stored, the answer is that of any query.
    ConeQuery within = cone({83.8, -5.4}, 1.0, 11.0);
    within.stored_only = true;
    const ConeResult shallow = catalogue->query(within);
    CHECK(shallow.complete_through == 11.0);
    CHECK(ids_of(shallow) ==
          starbench::test::expected_ids(online->sky(), cone({83.8, -5.4}, 1.0, 11.0)));

    // A cache that holds the tiles deeper gives them.
    CHECK(online->requests() == 0);
    (void)catalogue->query(cone({83.8, -5.4}, 0.3, 13.5));
    CHECK(online->requests() > 0);
    online->reset_counts();
    ConeQuery small = cone({83.8, -5.4}, 0.3, 15.0);
    small.stored_only = true;
    const ConeResult cached = catalogue->query(small);
    CHECK(cached.complete_through == 13.5);
    CHECK(cached.cached_tiles > 0);
    CHECK(ids_of(cached) ==
          starbench::test::expected_ids(online->sky(), cone({83.8, -5.4}, 0.3, 13.5)));

    // Where no tile is stored, there is no answer and still no request.
    messages.clear();
    ConeQuery elsewhere = cone({200.0, 40.0}, 1.0, 12.0);
    elsewhere.stored_only = true;
    const ConeResult none = catalogue->query(elsewhere, control);
    CHECK(none.stars.empty());
    CHECK(none.complete_through == -std::numeric_limits<double>::infinity());
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages.back(), ContainsSubstring("do not cover"));
    CHECK(online->requests() == 0);
    CHECK(asked == 1);
}

TEST_CASE("Positions are brought to the epoch of the image", "[catalogue]") {
    // A fast star just outside the cone at 2016 moves into it by 2036.
    const SkyPosition centre{40.0, 10.0};
    auto sky = starbench::test::random_cone(centre, 0.5, 200, 9, 0);
    const SkyPosition start = starbench::offset_position(centre, 90.0, 0.5 + 10.0 / 3600.0);
    sky.push_back(starbench::test::make_source(start, 8.0F, 5000, false, -1000.0F, 0.0F));
    const std::int64_t fast = sky.back().source_id;
    const auto fake = std::make_shared<FakeArchive>(sky);
    const auto catalogue = starbench::open_star_catalogue(
        online_settings(starbench::test::fresh_directory("catalogue_epoch"), fake));
    ConeQuery query = cone(centre, 0.5, 16.0);
    auto ids = ids_of(catalogue->query(query));
    CHECK(std::find(ids.begin(), ids.end(), fast) == ids.end());
    query.epoch = 2036.0;
    const ConeResult later = catalogue->query(query);
    CHECK(ids_of(later) == starbench::test::expected_ids(sky, query));
    const auto found = std::find_if(later.stars.begin(), later.stars.end(), [&](const auto& star) {
        return star.source.source_id == fast;
    });
    REQUIRE(found != later.stars.end());
    CHECK(found->position == starbench::position_at_epoch(found->source, 2036.0));
    CHECK(found->distance < 0.5);
}

TEST_CASE("Sampled spectra are fetched once and kept", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_spectra");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    ConeQuery query = cone({83.8, -5.4}, 1.0, 14.0);
    query.spectra = true;
    const ConeResult result = catalogue->query(query);
    std::size_t with_spectrum = 0;
    for (const auto& star : result.stars) {
        CHECK((star.spectrum != nullptr) == star.source.has_spectrum);
        if (star.spectrum) {
            ++with_spectrum;
            CHECK(*star.spectrum == starbench::test::fake_spectrum(star.source.source_id));
        }
    }
    REQUIRE(with_spectrum > 60);
    // At most 50 sources per request.
    CHECK(fake->spectrum_requests() == (with_spectrum + 49) / 50);
    for (const auto& request : fake->received()) {
        if (request.url == detail::gaia_datalink_url) {
            const std::string ids = starbench::test::form_value(request.body, "ID");
            CHECK(std::count(ids.begin(), ids.end(), ',') < 50);
        }
    }
    const std::size_t requests = fake->requests();
    const ConeResult again = catalogue->query(query);
    CHECK(fake->requests() == requests);
    for (std::size_t i = 0; i < again.stars.size(); ++i) {
        CHECK((again.stars[i].spectrum != nullptr) == (result.stars[i].spectrum != nullptr));
    }

    // A local catalogue built with spectra needs no request for them.
    const auto local = starbench::test::fresh_directory("catalogue_spectra_local");
    starbench::CatalogueBuildRequest build;
    build.centre = {83.8, -5.4};
    build.radius = 1.0;
    build.magnitude_limit = 14.0;
    build.spectra = true;
    build.spectra_limit = 15.0;
    const auto report = starbench::build_local_catalogue(local, build, *fake, cache);
    CHECK(report.copied_tiles == report.tiles);
    CHECK(starbench::describe_catalogue(local).spectra >= with_spectrum);
    const auto alone = starbench::open_local_catalogue(local);
    const ConeResult offline = alone->query(query);
    CHECK(ids_of(offline) == ids_of(result));
    for (const auto& star : offline.stars) {
        CHECK((star.spectrum != nullptr) == star.source.has_spectrum);
    }

    // Without spectra in the local catalogue and offline, the error says so.
    const auto bare = starbench::test::fresh_directory("catalogue_spectra_bare");
    build.spectra = false;
    (void)starbench::build_local_catalogue(bare, build, *fake);
    CHECK_THROWS_WITH(starbench::open_local_catalogue(bare)->query(query),
                      ContainsSubstring("with spectra"));
}

TEST_CASE("Failed and malformed answers leave the cache as it was", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_failures");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    const ConeQuery query = cone({83.8, -5.4}, 0.7, 12.0);
    for (const auto& [mode, message] :
         {std::pair{FakeArchive::Mode::refuse, "refused the request for sources: Cannot parse"},
          std::pair{FakeArchive::Mode::server_error, "HTTP status 500"},
          std::pair{FakeArchive::Mode::malformed, "malformed"},
          std::pair{FakeArchive::Mode::unreachable, "cannot reach gea.esac.esa.int"}}) {
        fake->set_mode(mode);
        CHECK_THROWS_WITH(catalogue->query(query), ContainsSubstring(message));
        CHECK(starbench::describe_catalogue(cache).tiles == 0);
    }
    fake->set_mode(FakeArchive::Mode::normal);
    CHECK(ids_of(catalogue->query(query)) == starbench::test::expected_ids(fake->sky(), query));
}

TEST_CASE("A query reports its figures as it goes", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_figures");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    using Step = starbench::CatalogueProgress::Step;
    std::vector<starbench::CatalogueProgress> seen;
    starbench::QueryControl control;
    control.figures = [&](const starbench::CatalogueProgress& figures) { seen.push_back(figures); };
    ConeQuery query = cone({83.8, -5.4}, 1.0, 15.0);
    query.spectra = true;
    const ConeResult result = catalogue->query(query, control);
    REQUIRE(!seen.empty());
    // First what is stored, last the answer; the counts only grow in between.
    CHECK(seen.front().step == Step::stored);
    CHECK(seen.front().cached_tiles == 0);
    CHECK(seen.front().tiles_to_fetch == seen.front().tiles);
    CHECK(seen.back().step == Step::answered);
    CHECK(seen.back().answer_sources == result.stars.size());
    CHECK(seen.back().magnitude_limit == 15.0);
    CHECK(seen.back().tiles_fetched == result.fetched_tiles);
    CHECK(seen.back().requests_sent == fake->requests());
    CHECK(seen.back().spectra_fetched > 0);
    CHECK(seen.back().spectra_fetched == seen.back().spectra_to_fetch);
    CHECK(seen.back().bytes > 0);
    bool stars = false;
    bool spectra = false;
    for (std::size_t i = 1; i < seen.size(); ++i) {
        CHECK(seen[i].tiles_fetched >= seen[i - 1].tiles_fetched);
        CHECK(seen[i].requests_sent >= seen[i - 1].requests_sent);
        CHECK(seen[i].bytes >= seen[i - 1].bytes);
        if (seen[i].step == Step::stars) {
            stars = true;
            CHECK(seen[i].request >= 1);
            CHECK(seen[i].request <= seen[i].requests);
            CHECK(seen[i].tiles_fetched <= seen[i].tiles_to_fetch);
        }
        if (seen[i].step == Step::spectra) {
            spectra = true;
            CHECK(seen[i].spectra_fetched <= seen[i].spectra_to_fetch);
        }
        // The transport of the fake archive tells the length of each answer once it is there.
        if (seen[i].answer.received > 0) {
            CHECK(seen[i].answer.total == seen[i].answer.received);
        }
    }
    CHECK(stars);
    CHECK(spectra);

    // Again: everything from the cache, and said so.
    seen.clear();
    std::vector<std::string> messages;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    (void)catalogue->query(query, control);
    REQUIRE(!seen.empty());
    CHECK(seen.front().cached_tiles == seen.front().tiles);
    CHECK(seen.front().tiles_to_fetch == 0);
    CHECK(seen.back().requests_sent == 0);
    CHECK(seen.back().stored_spectra == seen.back().spectra);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages.front(), ContainsSubstring("come from the cache"));
    CHECK_THAT(messages.front(), ContainsSubstring("G = 15"));
}

TEST_CASE("A query leaves out the sources it does not accept", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_accept");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    ConeQuery query = cone({83.8, -5.4}, 1.0, 14.0, 30);
    query.spectra = true;
    query.accept = [](const starbench::CatalogueStar& star) {
        return star.source.has_spectrum && star.position.dec > -5.4;
    };
    const ConeResult result = catalogue->query(query);
    REQUIRE(result.stars.size() == 30);
    for (const auto& star : result.stars) {
        CHECK(star.source.has_spectrum);
        CHECK(star.position.dec > -5.4);
        CHECK(star.spectrum != nullptr);
    }
    // Spectra only for the sources kept.
    CHECK(fake->spectrum_requests() == 1);
}

TEST_CASE("A service without an answer in time is left out, and the next one of the chain asked",
          "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_time_out");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    // Answers that stop at 500 rows: down to G = 15, one sky tile per request.
    fake->set_row_limit(500);
    const ConeQuery query = cone({83.8, -5.4}, 1.5, 15.0);
    std::vector<std::string> messages;
    std::size_t retries = 0;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    control.figures = [&](const starbench::CatalogueProgress& figures) {
        retries = figures.retries;
    };
    const auto said = [&](const std::string& text) {
        return std::count_if(messages.begin(), messages.end(), [&](const std::string& message) {
            return message.find(text) != std::string::npos;
        });
    };

    // The archive does not answer the second request in time: VizieR at the CDS answers it and
    // the rest of the query, and the archive is not asked again in this query.
    fake->time_out(2, 1);
    CHECK(ids_of(catalogue->query(query, control)) ==
          starbench::test::expected_ids(fake->sky(), query));
    CHECK(retries == 1);
    CHECK(fake->tile_requests() == 2);
    const std::size_t requests = 1 + fake->vizier_tile_requests();
    REQUIRE(requests > 4);
    CHECK(fake->requests_to("vizier.cds.unistra.fr") == requests - 1);
    const std::string total = std::to_string(requests);
    CHECK(said("The Gaia archive of ESA (gea.esac.esa.int) could not answer request 2 of " + total +
               " (no answer from gea.esac.esa.int in time (within 20 seconds)); it is left out for "
               "the rest of this query and asked last for 10 minutes; asking VizieR at the CDS in "
               "Strasbourg (vizier.cds.unistra.fr)") == 1);
    CHECK(said("The stars come from VizieR at the CDS in Strasbourg (vizier.cds.unistra.fr); the "
               "Gaia archive of ESA (gea.esac.esa.int) could not answer (no answer from "
               "gea.esac.esa.int in time") == 1);
    // Each tile says where it came from.
    const detail::TileStore store(cache);
    std::map<detail::DataOrigin, std::size_t> origins;
    for (const std::int64_t index : starbench::describe_catalogue(cache).tile_indices) {
        const auto tile = store.read_tile(index);
        REQUIRE(tile);
        ++origins[tile->origin];
    }
    CHECK(origins ==
          std::map<detail::DataOrigin, std::size_t>{{detail::DataOrigin::gaia_archive, 1},
                                                    {detail::DataOrigin::vizier, requests - 1}});

    // Later in the running program the archive is asked last: a new query begins with VizieR,
    // and says why.
    messages.clear();
    const auto later_cache = starbench::test::fresh_directory("catalogue_time_out_later");
    const auto later = starbench::open_star_catalogue(online_settings(later_cache, fake));
    fake->reset_counts();
    CHECK(ids_of(later->query(query, control)) ==
          starbench::test::expected_ids(fake->sky(), query));
    CHECK(fake->tile_requests() == 0);
    CHECK(said("The stars come from VizieR at the CDS in Strasbourg (vizier.cds.unistra.fr); the "
               "Gaia archive of ESA (gea.esac.esa.int) was left out: it could not answer less "
               "than a minute ago (no answer from gea.esac.esa.int in time") == 1);

    // No service answers the third request in time: the error names each with its reason and
    // says what was kept; the next query asks only for the rest, in the order of the chain, as
    // all of them failed lately.
    const auto silent = archive();
    silent->set_row_limit(500);
    const auto silent_cache = starbench::test::fresh_directory("catalogue_time_out_all");
    const auto failing = starbench::open_star_catalogue(online_settings(silent_cache, silent));
    silent->time_out(3, starbench::test::services_without_files());
    std::string failure;
    try {
        (void)failing->query(query);
    } catch (const CatalogueError& error) {
        failure = error.what();
    }
    CHECK_THAT(failure,
               ContainsSubstring("The request 3 of " + total +
                                 ", for the stars of 1 sky tile down to G = 15, failed: no online "
                                 "service could answer: the Gaia archive of ESA "
                                 "(gea.esac.esa.int): no answer from gea.esac.esa.int in time "
                                 "(within 20 seconds); VizieR at the CDS in Strasbourg "
                                 "(vizier.cds.unistra.fr): no answer from vizier.cds.unistra.fr "
                                 "in time (within 20 seconds); the VizieR mirror at CfA/Harvard, "
                                 "USA (vizier.cfa.harvard.edu): ") &&
                   ContainsSubstring("the VizieR mirror at IUCAA, India (vizier.iucaa.in): no "
                                     "answer from vizier.iucaa.in in time (within 20 seconds). "
                                     "What the requests before it fetched (2 sky tiles) is kept "
                                     "in the cache, so that the next query asks only for the "
                                     "rest"));
    CHECK(silent->requests() == 2 + starbench::test::services_without_files());
    CHECK(starbench::describe_catalogue(silent_cache).tiles == 2);
    silent->reset_counts();
    CHECK(ids_of(failing->query(query)) == starbench::test::expected_ids(silent->sky(), query));
    CHECK(silent->tile_requests() == requests - 2);
    CHECK(silent->vizier_tile_requests() == 0);
}

TEST_CASE("Each sky tile and each spectrum that VizieR gave is kept when a later one fails",
          "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_vizier_kept");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    // One request for all the tiles, which only VizieR at the CDS answers, one tile at a time.
    // From its fourth tile on it does not answer either.
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.host != "vizier.cds.unistra.fr") {
            fake->set_host_mode(std::string(service.host), FakeArchive::Mode::unreachable);
        }
    }
    ConeQuery query = cone({83.8, -5.4}, 1.5, 14.0);
    fake->set_mode_from(1 + 3 + 1, FakeArchive::Mode::unreachable);
    CHECK_THROWS_WITH(catalogue->query(query),
                      ContainsSubstring("The request 1 of 1, ") &&
                          ContainsSubstring("(3 sky tiles) is kept in the cache"));
    CHECK(fake->requests_to("vizier.cds.unistra.fr") == 4);
    CHECK(starbench::describe_catalogue(cache).tiles == 3);

    // The mirror asked next in the same query is asked only for the rest.
    const auto mirror_cache = starbench::test::fresh_directory("catalogue_vizier_kept_mirror");
    const auto mirrored = archive();
    mirrored->set_host_mode("gea.esac.esa.int", FakeArchive::Mode::unreachable);
    mirrored->time_out(1 + 3 + 1, 1);
    const auto tiles = starbench::open_star_catalogue(online_settings(mirror_cache, mirrored));
    const ConeResult result = tiles->query(query);
    CHECK(ids_of(result) == starbench::test::expected_ids(mirrored->sky(), query));
    CHECK(result.fetched_tiles > 4);
    CHECK(mirrored->requests_to("vizier.cds.unistra.fr") == 4);
    CHECK(mirrored->requests_to("vizier.cfa.harvard.edu") == result.fetched_tiles - 3);
    CHECK(result.requests == result.fetched_tiles);

    // A star at a time for the spectra: the stars are stored, and VizieR answers for seven.
    query = cone({83.8, -5.4}, 1.0, 14.0);
    query.spectra = true;
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.host != "vizier.cds.unistra.fr") {
            mirrored->set_host_mode(std::string(service.host), FakeArchive::Mode::unreachable);
        }
    }
    mirrored->reset_counts();
    std::size_t stored = 0;
    starbench::QueryControl control;
    std::atomic<bool> cancel{false};
    control.cancel = &cancel;
    control.figures = [&](const starbench::CatalogueProgress& figures) {
        stored = figures.spectra_fetched;
        cancel = cancel || stored == 7;
    };
    CHECK_THROWS_AS(tiles->query(query, control), starbench::CatalogueCancelled);
    CHECK(stored == 7);
    CHECK(starbench::describe_catalogue(mirror_cache).spectra == 7);
}

TEST_CASE("A tile that cannot be stored ends the query, and no service is blamed", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_not_stored");
    // A file where the folder of the tiles would be.
    starbench::test::write_file(cache / "tiles", "in the way");
    const auto fake = archive();
    fake->set_host_mode("gea.esac.esa.int", FakeArchive::Mode::unreachable);
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    CHECK_THROWS_WITH(catalogue->query(cone({83.8, -5.4}, 0.7, 12.0)),
                      ContainsSubstring("cannot create the catalogue folder") &&
                          !ContainsSubstring("no online service"));
    CHECK(fake->requests_to("vizier.cds.unistra.fr") >= 1);
    CHECK(fake->requests_to("vizier.cfa.harvard.edu") == 0);
}

TEST_CASE("The requests carry time limits for their size", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_limits");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    ConeQuery query = cone({83.8, -5.4}, 1.0, 14.0);
    query.spectra = true;
    (void)catalogue->query(query);
    using std::chrono::seconds;
    std::size_t spectra = 0;
    for (const starbench::HttpRequest& request : fake->received()) {
        CAPTURE(request.url);
        CHECK(request.connect_limit == detail::service_connect_limit);
        CHECK(request.silence_limit >= seconds(20));
        CHECK(request.silence_limit <= seconds(90));
        CHECK(request.time_limit >= seconds(60));
        CHECK(request.time_limit <= seconds(300));
        if (request.url == detail::gaia_datalink_url) {
            // 50 spectra of about 20 kB.
            const std::string ids = starbench::test::form_value(request.body, "ID");
            if (std::count(ids.begin(), ids.end(), ',') == 49) {
                CHECK(request.silence_limit == seconds(30));
                CHECK(request.time_limit == seconds(110));
            }
            ++spectra;
        }
    }
    CHECK(spectra > 0);
}

TEST_CASE("The running program remembers a failed service for a while", "[catalogue]") {
    detail::forget_service_failures();
    const auto& services = detail::catalogue_services();
    REQUIRE(services.size() == 6);
    CHECK(services[0].host == "gea.esac.esa.int");
    // The files of Gaia DR3 for bulk download come second, for a transport that can fetch them.
    CHECK(services[1].host == "cdn.gea.esac.esa.int");
    CHECK(services[1].protocol == detail::CatalogueService::Protocol::gaia_bulk);
    CHECK(services[2].host == "vizier.cds.unistra.fr");
    for (std::size_t i = 2; i < services.size(); ++i) {
        CHECK(services[i].protocol == detail::CatalogueService::Protocol::vizier);
    }
    const auto start = std::chrono::steady_clock::time_point(std::chrono::hours(100));
    const detail::CatalogueService& archive_service = services[0];
    using detail::ServiceKind;
    detail::record_service_failure(archive_service, ServiceKind::spectra, "no answer", start);
    CHECK_FALSE(detail::recent_service_failure(archive_service, ServiceKind::sources, start));
    const auto failure = detail::recent_service_failure(
        archive_service, ServiceKind::spectra, start + starbench::catalogue_service_rest / 2);
    REQUIRE(failure);
    CHECK(failure->reason == "no answer");
    CHECK(failure->when == start);
    CHECK_FALSE(detail::recent_service_failure(archive_service, ServiceKind::spectra,
                                               start + starbench::catalogue_service_rest +
                                                   std::chrono::seconds(1)));
    detail::record_service_success(archive_service, ServiceKind::spectra);
    CHECK_FALSE(detail::recent_service_failure(archive_service, ServiceKind::spectra, start));
    detail::forget_service_failures();
}

TEST_CASE("An answer that was cut off is asked for at the next service", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_cut_off");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    fake->set_row_limit(500);
    const ConeQuery query = cone({83.8, -5.4}, 1.5, 15.0);
    std::vector<std::string> messages;
    std::size_t retries = 0;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    control.figures = [&](const starbench::CatalogueProgress& figures) {
        retries = figures.retries;
    };

    // The first table ends in the middle of its rows: VizieR answers the query, and nothing of
    // the short table is kept.
    fake->truncate_tables(1);
    CHECK(ids_of(catalogue->query(query, control)) ==
          starbench::test::expected_ids(fake->sky(), query));
    CHECK(retries == 1);
    CHECK(fake->tile_requests() == 1);
    CHECK(fake->csv_requests() == 0);
    CHECK(std::count_if(messages.begin(), messages.end(), [&](const std::string& message) {
              return message.find("The Gaia archive of ESA (gea.esac.esa.int) could not answer "
                                  "request 1 of ") != std::string::npos &&
                     message.find("(the Gaia archive's answer to the request for sources was cut "
                                  "off: the table ends after ") != std::string::npos;
          }) == 1);
    const detail::TileStore store(cache);
    for (const std::int64_t index : starbench::describe_catalogue(cache).tile_indices) {
        const auto tile = store.read_tile(index);
        REQUIRE(tile);
        CHECK(tile->origin == detail::DataOrigin::vizier);
    }

    // Cut off, and VizieR cannot be reached anywhere: nothing of the request is stored, the
    // error gives each reason, and the next query asks for it again.
    const auto other_cache = starbench::test::fresh_directory("catalogue_cut_off_again");
    const auto cut = archive();
    cut->set_row_limit(500);
    const auto again = starbench::open_star_catalogue(online_settings(other_cache, cut));
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.protocol == detail::CatalogueService::Protocol::vizier) {
            cut->set_host_mode(std::string(service.host), FakeArchive::Mode::unreachable);
        }
    }
    cut->truncate_tables(1);
    CHECK_THROWS_WITH(again->query(query),
                      ContainsSubstring("The request 1 of ") &&
                          ContainsSubstring("the Gaia archive of ESA (gea.esac.esa.int): the "
                                            "Gaia archive's answer to the request for sources was "
                                            "cut off: the table ends after ") &&
                          ContainsSubstring("VizieR at the CDS in Strasbourg "
                                            "(vizier.cds.unistra.fr): cannot reach "
                                            "vizier.cds.unistra.fr: Could not resolve host"));
    CHECK(cut->tile_requests() == 1);
    CHECK(starbench::describe_catalogue(other_cache).tiles == 0);
    CHECK(ids_of(again->query(query)) == starbench::test::expected_ids(cut->sky(), query));
}

TEST_CASE("Without FITS from the archive the stars are asked for as CSV, and stored the same",
          "[catalogue]") {
    // One cache filled from FITS answers, one from CSV answers, for the same query.
    const auto fits_cache = starbench::test::fresh_directory("catalogue_answers_fits");
    const auto csv_cache = starbench::test::fresh_directory("catalogue_answers_csv");
    const auto fits_archive = archive();
    const auto csv_archive = archive();
    csv_archive->refuse_fits(true);
    // Small answers, so that the query takes several requests and a second round.
    fits_archive->set_row_limit(400);
    csv_archive->set_row_limit(400);
    const ConeQuery query = cone({83.8, -5.4}, 1.5, 15.0);
    const ConeResult from_fits =
        starbench::open_star_catalogue(online_settings(fits_cache, fits_archive))->query(query);
    std::vector<std::string> messages;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    const ConeResult from_csv =
        starbench::open_star_catalogue(online_settings(csv_cache, csv_archive))
            ->query(query, control);
    CHECK(ids_of(from_fits) == starbench::test::expected_ids(fits_archive->sky(), query));
    CHECK(ids_of(from_csv) == ids_of(from_fits));
    CHECK(from_csv.requests == from_fits.requests);

    // Every request of the first query in FITS; in the second one, the first in FITS and then,
    // once the archive did not write it, that one and all others in CSV, said once.
    REQUIRE(fits_archive->tile_requests() > 3);
    CHECK(fits_archive->fits_requests() == fits_archive->tile_requests());
    CHECK(csv_archive->fits_requests() == 1);
    CHECK(csv_archive->csv_requests() == fits_archive->tile_requests());
    CHECK(std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
              return message.find("did not write its answer to request 1 of ") !=
                         std::string::npos &&
                     message.find("as a FITS table; asking for the stars as CSV from now on") !=
                         std::string::npos;
          }) == 1);

    // The tiles stored are the same to the byte, but for the time of the fetch.
    const auto files = [](const std::filesystem::path& folder) {
        std::map<std::string, std::string> contents;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
            if (entry.is_regular_file()) {
                std::ifstream stream(entry.path(), std::ios::binary);
                std::string bytes((std::istreambuf_iterator<char>(stream)),
                                  std::istreambuf_iterator<char>());
                if (entry.path().extension() == ".stars") {
                    REQUIRE(bytes.size() >= 64);
                    bytes.replace(48, 8, 8, '\0');
                }
                contents[std::filesystem::relative(entry.path(), folder).generic_string()] =
                    std::move(bytes);
            }
        }
        return contents;
    };
    const auto fits_files = files(fits_cache);
    CHECK(fits_files.size() > 3);
    CHECK(fits_files == files(csv_cache));

    // An error of the archive, with FITS asked for, is shown in its own words and does not
    // turn to CSV.
    const auto refusing_cache = starbench::test::fresh_directory("catalogue_answers_refused");
    const auto refusing = archive();
    refusing->set_mode(FakeArchive::Mode::refuse);
    CHECK_THROWS_WITH(
        starbench::open_star_catalogue(online_settings(refusing_cache, refusing))->query(query),
        ContainsSubstring("refused the request for sources: Cannot parse query"));
    CHECK(refusing->fits_requests() == 1);
    CHECK(refusing->csv_requests() == 0);
}

TEST_CASE("A download without FITS from the archive turns to CSV once", "[catalogue]") {
    const auto folder = starbench::test::fresh_directory("catalogue_download_csv");
    const auto fake = archive();
    fake->refuse_fits(true);
    starbench::CatalogueDownloadRequest request;
    request.centre = {83.8, -5.4};
    request.radius = 1.0;
    request.magnitude_limit = 12.0;
    std::vector<std::string> messages;
    starbench::CatalogueDownloadControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    control.wait = [](std::chrono::milliseconds) {};
    fake->set_row_limit(100);
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, control);
    CHECK(report.fetched_tiles > 0);
    CHECK(fake->fits_requests() == 1);
    CHECK(fake->csv_requests() > 1);
    CHECK(std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
              return message.find("as a FITS table") != std::string::npos;
          }) == 1);
}

TEST_CASE("Spectra fetched before a failure stay in the cache", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_spectra_kept");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    ConeQuery query = cone({83.8, -5.4}, 1.0, 14.0);
    (void)catalogue->query(query);
    query.spectra = true;
    // The stars come from the cache; no service can be reached for the second request for
    // spectra.
    fake->reset_counts();
    fake->set_mode_from(2, FakeArchive::Mode::unreachable);
    CHECK_THROWS_WITH(catalogue->query(query),
                      ContainsSubstring("for the sampled spectra of 50 stars, failed: no online "
                                        "service could answer: the Gaia archive of ESA "
                                        "(gea.esac.esa.int): cannot reach gea.esac.esa.int") &&
                          ContainsSubstring("the spectra of 50 stars) is kept in the cache"));
    CHECK(fake->spectrum_requests() == 2);
    CHECK(fake->requests() == 1 + starbench::test::services_without_files());
    fake->set_mode_from(0, FakeArchive::Mode::normal);
    fake->reset_counts();
    const ConeResult result = catalogue->query(query);
    for (const auto& star : result.stars) {
        CHECK((star.spectrum != nullptr) == star.source.has_spectrum);
    }
    std::size_t with_spectrum = 0;
    for (const auto& star : result.stars) {
        with_spectrum += star.source.has_spectrum ? 1 : 0;
    }
    // Only the spectra that the first batch did not bring.
    CHECK(fake->spectrum_requests() == (with_spectrum - 50 + 49) / 50);
}

TEST_CASE("Spectra come from VizieR when the archive's spectra service does not answer",
          "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_spectra_vizier");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    // The archive gives the stars, its DataLink service no byte within the time limit.
    fake->set_spectrum_mode(FakeArchive::Mode::silent);
    ConeQuery query = cone({83.8, -5.4}, 1.0, 14.0);
    query.spectra = true;
    std::vector<std::string> messages;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    const ConeResult result = catalogue->query(query, control);
    CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), query));
    std::size_t with_spectrum = 0;
    for (const auto& star : result.stars) {
        REQUIRE((star.spectrum != nullptr) == star.source.has_spectrum);
        if (!star.spectrum) {
            continue;
        }
        ++with_spectrum;
        // VizieR writes eight significant digits: within a unit of the last of them.
        const auto expected = starbench::test::fake_spectrum(star.source.source_id);
        for (std::size_t i = 0; i < starbench::SampledSpectrum::samples; ++i) {
            CHECK(star.spectrum->flux[i] == Catch::Approx(expected.flux[i]).epsilon(1e-7));
            CHECK(star.spectrum->flux_error[i] ==
                  Catch::Approx(expected.flux_error[i]).epsilon(1e-7));
        }
    }
    REQUIRE(with_spectrum > 50);
    // The archive's spectra service was asked once, and left out for the rest of the query.
    CHECK(fake->spectrum_requests() == 1);
    CHECK(fake->vizier_spectrum_requests() > 0);
    CHECK(fake->vizier_tile_requests() == 0);
    CHECK(std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
              return message.find("The spectra come from VizieR at the CDS in Strasbourg "
                                  "(vizier.cds.unistra.fr); the Gaia archive of ESA "
                                  "(gea.esac.esa.int) could not answer (no answer from "
                                  "gea.esac.esa.int in time (no byte within 30 seconds))") !=
                     std::string::npos;
          }) == 1);
    // The cache says where the spectra came from.
    const detail::TileStore store(cache);
    std::size_t tiles_with_spectra = 0;
    for (const std::int64_t index : starbench::describe_catalogue(cache).tile_indices) {
        if (!store.read_spectra(index).empty()) {
            ++tiles_with_spectra;
            CHECK(store.spectra_origins(index) == detail::origin_bit(detail::DataOrigin::vizier));
        }
    }
    CHECK(tiles_with_spectra > 0);

    // No service gives spectra: the stars stay in the cache, and the error names each service.
    const auto bare_cache = starbench::test::fresh_directory("catalogue_spectra_none");
    const auto none = archive();
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        none->set_host_spectrum_mode(std::string(service.host),
                                     service.protocol ==
                                             detail::CatalogueService::Protocol::gaia_archive
                                         ? FakeArchive::Mode::silent
                                         : FakeArchive::Mode::unavailable);
    }
    std::string failure;
    try {
        (void)starbench::open_star_catalogue(online_settings(bare_cache, none))->query(query);
    } catch (const CatalogueError& error) {
        failure = error.what();
    }
    CHECK_THAT(failure,
               ContainsSubstring("no online service could answer: the Gaia archive of ESA "
                                 "(gea.esac.esa.int): no answer from gea.esac.esa.int in time") &&
                   ContainsSubstring("VizieR at the CDS in Strasbourg (vizier.cds.unistra.fr): "
                                     "VizieR answered the request for spectra with HTTP status "
                                     "404") &&
                   ContainsSubstring("the VizieR mirror at IUCAA, India (vizier.iucaa.in)"));
    CHECK(none->requests() == none->tile_requests() + starbench::test::services_without_files());
    CHECK(starbench::describe_catalogue(bare_cache).tiles > 0);
}

TEST_CASE("Cancelling stops a request that waits at a mirror", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_cancel_mirror");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    // The archive does not answer in time; VizieR at the CDS keeps the request waiting.
    fake->set_host_mode("gea.esac.esa.int", FakeArchive::Mode::silent);
    fake->set_host_mode("vizier.cds.unistra.fr", FakeArchive::Mode::hang);
    std::atomic<bool> cancel{false};
    starbench::QueryControl control;
    control.cancel = &cancel;
    std::thread canceller([&] {
        while (fake->requests_to("vizier.cds.unistra.fr") == 0) {
            std::this_thread::yield();
        }
        cancel = true;
    });
    const auto start = std::chrono::steady_clock::now();
    CHECK_THROWS_AS(catalogue->query(cone({83.8, -5.4}, 0.7, 12.0), control),
                    starbench::CatalogueCancelled);
    canceller.join();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(10));
    // No other mirror was asked once cancelled.
    CHECK(fake->requests() == 2);
    CHECK(starbench::describe_catalogue(cache).tiles == 0);
}

TEST_CASE("A query can be cancelled", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_cancel");
    const auto fake = archive();
    const auto catalogue = starbench::open_star_catalogue(online_settings(cache, fake));
    std::atomic<bool> cancel{true};
    starbench::QueryControl control;
    control.cancel = &cancel;
    CHECK_THROWS_AS(catalogue->query(cone({83.8, -5.4}, 0.7, 12.0), control),
                    starbench::CatalogueCancelled);
    CHECK(fake->requests() == 0);

    // While a request waits.
    cancel = false;
    fake->set_mode(FakeArchive::Mode::hang);
    std::thread canceller([&] {
        while (fake->requests() == 0) {
            std::this_thread::yield();
        }
        cancel = true;
    });
    CHECK_THROWS_AS(catalogue->query(cone({83.8, -5.4}, 0.7, 12.0), control),
                    starbench::CatalogueCancelled);
    canceller.join();
    CHECK(starbench::describe_catalogue(cache).tiles == 0);

    // While the request of another query, which goes on, holds the network.
    std::atomic<bool> other_cancel{false};
    std::atomic<bool> second_cancelled{false};
    fake->reset_counts();
    const auto ends_cancelled = [&](const SkyPosition& centre, const std::atomic<bool>& flag) {
        starbench::QueryControl own;
        own.cancel = &flag;
        try {
            (void)catalogue->query(cone(centre, 0.7, 12.0), own);
        } catch (const starbench::CatalogueCancelled&) {
            return true;
        }
        return false;
    };
    std::thread other([&] { (void)ends_cancelled({83.8, -5.4}, other_cancel); });
    while (fake->requests() == 0) {
        std::this_thread::yield();
    }
    cancel = false;
    std::thread second([&] { second_cancelled = ends_cancelled({0.1, 20.0}, cancel); });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    cancel = true;
    const auto asked = std::chrono::steady_clock::now();
    while (!second_cancelled &&
           std::chrono::steady_clock::now() - asked < std::chrono::seconds(5)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(second_cancelled);
    CHECK(fake->requests() == 1);
    other_cancel = true;
    other.join();
    second.join();

    // Between two requests: what was fetched before stays in the cache. An archive whose answers
    // stop at 500 rows: down to G = 16, one sky tile per request.
    cancel = false;
    fake->set_mode(FakeArchive::Mode::normal);
    fake->set_row_limit(500);
    fake->reset_counts();
    std::size_t messages = 0;
    control.progress = [&](std::string_view message) {
        CHECK_THAT(std::string(message), ContainsSubstring("stars"));
        if (++messages == 2) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(catalogue->query(cone({83.8, -5.4}, 2.0, 16.0), control),
                    starbench::CatalogueCancelled);
    CHECK(fake->tile_requests() == 1);
    CHECK(starbench::describe_catalogue(cache).tiles > 0);
}

TEST_CASE("The cache keeps to its size", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("catalogue_budget");
    const auto fake = archive();
    auto settings = online_settings(cache, fake);
    settings.cache_budget = 1;
    const auto catalogue = starbench::open_star_catalogue(settings);
    (void)catalogue->query(cone({83.8, -5.4}, 0.5, 14.0));
    const auto first = starbench::describe_catalogue(cache).tile_indices;
    CHECK_FALSE(first.empty());
    // The tiles of the last query stay; those of the one before go.
    (void)catalogue->query(cone({0.1, 20.0}, 0.5, 14.0));
    const auto second = starbench::describe_catalogue(cache).tile_indices;
    for (const std::int64_t index : first) {
        CHECK_FALSE(std::binary_search(second.begin(), second.end(), index));
    }
    CHECK_FALSE(second.empty());
}

TEST_CASE("The standard cache folder is in the user's cache location", "[catalogue]") {
    const auto folder = starbench::standard_catalogue_cache_folder();
    REQUIRE_FALSE(folder.empty());
    CHECK(folder.filename() == "catalogue");
    CHECK(folder.is_absolute());
}

TEST_CASE("The command-line transport runs curl", "[catalogue]") {
    const auto transport = starbench::curl_transport(STARBENCH_FAKE_CURL_PATH);

    // The arguments: no configuration file, the user agent, the form exactly as given.
    starbench::HttpRequest echo;
    echo.url = "https://echo.invalid/";
    echo.body = "@not-a-file&QUERY=a%20b \"quoted\"";
    const HttpResponse echoed = transport->post(echo, nullptr);
    CHECK(echoed.status == 200);
    CHECK(echoed.content_type == "text/plain");
    CHECK(echoed.body.starts_with("--disable\n"));
    CHECK_THAT(echoed.body,
               ContainsSubstring("\n--user-agent\n" + starbench::catalogue_user_agent() + "\n"));
    CHECK_THAT(echoed.body, ContainsSubstring("\n--data-raw\n" + echo.body + "\n"));
    CHECK_THAT(echoed.body,
               ContainsSubstring("\nContent-Type: application/x-www-form-urlencoded\n"));
    CHECK(echoed.body.ends_with("\nhttps://echo.invalid/\n"));

    // An answer of the archive arrives unchanged, a FITS table (with zero bytes) as CSV. The sky
    // tile of the fake sky's field in Orion has stars.
    const std::int64_t tile = detail::healpix_pixel(6, {83.8, -5.4});
    const std::vector<detail::SourceRange> ranges{
        {detail::first_source_id(6, tile), detail::last_source_id(6, tile)}};
    const auto request = detail::tile_request(ranges, 16.0, 50000);
    const HttpResponse answer = transport->post(request, nullptr);
    CHECK(answer.status == 200);
    CHECK(answer.content_type == "application/fits");
    CHECK(answer.body == FakeArchive(starbench::test::fake_curl_sky())
                             .tile_table(starbench::test::form_value(request.body, "QUERY")));
    CHECK(answer.body.find('\0') != std::string::npos);
    CHECK(detail::parse_tile_response(answer).size() > 10);
    const auto csv_request = detail::tile_request(ranges, 16.0, 50000, detail::AnswerFormat::csv);
    const HttpResponse csv_answer = transport->post(csv_request, nullptr);
    CHECK(csv_answer.content_type == "text/csv");
    CHECK(csv_answer.body ==
          FakeArchive(starbench::test::fake_curl_sky())
              .tile_answer(starbench::test::form_value(csv_request.body, "QUERY")));

    // The limits of a request become curl's: the connection, a byte a second at the least for
    // the silence, the whole request.
    starbench::HttpRequest limited = echo;
    detail::set_request_limits(limited, 1000.0, detail::CatalogueService::Protocol::gaia_archive);
    const HttpResponse limits = transport->post(limited, nullptr);
    CHECK_THAT(limits.body, ContainsSubstring("\n--max-time\n110\n") &&
                                ContainsSubstring("\n--connect-timeout\n10\n") &&
                                ContainsSubstring("\n--speed-limit\n1\n--speed-time\n30\n"));
    CHECK_THAT(echoed.body, ContainsSubstring("\n--max-time\n300\n"));
    CHECK_THAT(echoed.body, !ContainsSubstring("--connect-timeout"));

    starbench::HttpRequest unreachable;
    unreachable.url = "https://unreachable.invalid/";
    CHECK_THROWS_WITH(transport->post(unreachable, nullptr),
                      "cannot reach unreachable.invalid: Could not resolve host: "
                      "unreachable.invalid");
    starbench::HttpRequest silent;
    silent.url = "https://silent.invalid/";
    CHECK_THROWS_AS(transport->post(silent, nullptr), starbench::CatalogueTimeout);
    CHECK_THROWS_WITH(transport->post(silent, nullptr),
                      "no answer from silent.invalid in time (Operation too slow. Less than 1 "
                      "bytes/sec transferred the last 20 seconds)");

    // Cancelled while curl waits: it is stopped.
    starbench::HttpRequest slow;
    slow.url = "https://slow.invalid/";
    std::atomic<bool> cancel{false};
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        cancel = true;
    });
    CHECK_THROWS_AS(transport->post(slow, &cancel), starbench::CatalogueCancelled);
    canceller.join();

    const auto missing = starbench::test::fresh_directory("missing_curl") / "curl.exe";
    CHECK_THROWS_WITH(starbench::curl_transport(missing)->post(echo, nullptr),
                      ContainsSubstring("cannot run curl"));
}
