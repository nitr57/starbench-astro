// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the files of Gaia DR3 for bulk download (catalogue/gaia_bulk.h) and of their place in
// the chain of services (star_catalogue.cpp): the list of files and the mapping of sky tiles to
// them, MD5, gzip as it arrives, the reading of the files' ECSV, the reading of a file in parts,
// and queries and downloads that take their stars and spectra from them.
//
// The made-up files in tests/data/catalogue/:
//   gaia_bulk_sources.csv   a file of gaia_source as the files are, before gzip: the header with
//                           the 152 columns (names, datatypes and units as the real files have
//                           them, the descriptions made up) and rows for the invented stars of
//                           gaia_archive_cone_sources.csv, plus one without G
//   gaia_bulk_spectra.csv   a file of xp_sampled_mean_spectrum: the invented spectrum of
//                           vizier_xp_sampled_one_star.tsv and one more
// The tests compress them as the files are compressed. They hold no Gaia data. The values are
// written as the files write them: reals as the shortest decimals, in the exponent form
// ("2.0E-4") where the files use it, nulls as null, booleans as "True" and "False".
//
// One test reads the start of real files and compares their stars with the archive's answers
// for the same stars; it runs only when STARBENCH_LIVE_CATALOGUE_TESTS is set.

#include "catalogue_test_support.h"
#include "test_support.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/gaia_bulk.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/tile_store.h"
#include "catalogue/vizier.h"
#include "test_environment.h"
#include "text/number_text.h"

#include <starbench/star_catalogue.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CatalogueError;
using starbench::CatalogueSource;
using starbench::ConeQuery;
using starbench::HttpPartRequest;
using starbench::HttpPartResponse;
using starbench::SampledSpectrum;
using starbench::SkyPosition;
using starbench::test::FakeArchive;

namespace detail = starbench::detail;
using detail::BulkTable;

namespace {

std::string read_data(const char* name) {
    std::ifstream stream(std::filesystem::path(STARBENCH_TEST_DATA_DIR) / "catalogue" / name,
                         std::ios::binary);
    REQUIRE(stream);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

/// The pixels of order 8 of the made-up files (their names in the tests).
constexpr std::int64_t data_first_pixel = 7410;
constexpr std::int64_t data_last_pixel = 7591;

/// The same value to the bit, or both NaN.
bool same(double a, double b) {
    return (std::isnan(a) && std::isnan(b)) ||
           std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

bool same(float a, float b) {
    return (std::isnan(a) && std::isnan(b)) ||
           std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Every field of the sources to the bit.
void check_same_source(const CatalogueSource& a, const CatalogueSource& b) {
    CAPTURE(a.source_id);
    CHECK(a.source_id == b.source_id);
    CHECK(same(a.position.ra, b.position.ra));
    CHECK(same(a.position.dec, b.position.dec));
    CHECK(same(a.parallax, b.parallax));
    CHECK(same(a.pm_ra, b.pm_ra));
    CHECK(same(a.pm_dec, b.pm_dec));
    CHECK(same(a.g, b.g));
    CHECK(same(a.bp, b.bp));
    CHECK(same(a.rp, b.rp));
    CHECK(a.has_spectrum == b.has_spectrum);
}

void check_same_spectrum(const SampledSpectrum& a, const SampledSpectrum& b) {
    for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
        CAPTURE(i);
        CHECK(same(a.flux[i], b.flux[i]));
        CHECK(same(a.flux_error[i], b.flux_error[i]));
    }
}

/// The sources of a text of gaia_source, read in pieces of the size.
std::vector<CatalogueSource> read_sources(const std::string& text, std::size_t piece,
                                          double limit = 99.0) {
    detail::BulkTableReader reader(BulkTable::sources, "GaiaSource_007410-007591.csv.gz",
                                   data_first_pixel, data_last_pixel);
    std::vector<CatalogueSource> sources;
    reader.wanted = [limit](float g) { return g <= limit; };
    reader.on_source = [&](const CatalogueSource& source) { sources.push_back(source); };
    for (std::size_t at = 0; at < text.size(); at += piece) {
        reader.add(std::string_view(text).substr(at, piece));
    }
    reader.finish();
    return sources;
}

std::map<std::int64_t, SampledSpectrum> read_spectra(const std::string& text) {
    detail::BulkTableReader reader(BulkTable::spectra, "XpSampledMeanSpectrum_007410-007591.csv.gz",
                                   data_first_pixel, data_last_pixel);
    std::map<std::int64_t, SampledSpectrum> spectra;
    reader.on_spectrum = [&](std::int64_t id, const SampledSpectrum& spectrum) {
        spectra.emplace(id, spectrum);
    };
    reader.add(text);
    reader.finish();
    return spectra;
}

/// The text with the first occurrence of from replaced.
std::string changed(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

/// A list of files: three of a table that cover the sky, with made-up checksums.
std::string index_text(std::string_view prefix) {
    const std::string p(prefix);
    return "0123456789abcdef0123456789abcdef  " + p +
           "000000-000099.csv.gz\n"
           "fedcba9876543210fedcba9876543210  " +
           p +
           "000100-000135.csv.gz\n"
           "00112233445566778899aabbccddeeff  _MD5SUM.txt\n"
           "ffeeddccbbaa99887766554433221100  " +
           p + "000136-786431.csv.gz\n";
}

/// A sender that serves a body as the CDN does, and counts the requests.
struct Server {
    std::string body;
    std::size_t requests = 0;
    std::function<void(std::size_t request)> before;

    HttpPartResponse operator()(const HttpPartRequest& request) {
        ++requests;
        if (before) {
            before(requests);
        }
        if (request.first >= body.size()) {
            return {416, "text/html", "", body.size()};
        }
        return {206, "application/octet-stream",
                body.substr(request.first,
                            std::min<std::uint64_t>(request.length, body.size() - request.first)),
                body.size()};
    }
};

const SkyPosition field{83.8, -5.4};

/// A sky with a dense field and stars all over.
const std::vector<CatalogueSource>& test_sky() {
    static const std::vector<CatalogueSource> sky = [] {
        auto all = starbench::test::random_sky(2000, 51);
        const auto patch = starbench::test::random_cone(field, 3.0, 3000, 52, 1'000'000);
        all.insert(all.end(), patch.begin(), patch.end());
        return all;
    }();
    return sky;
}

/// A fake that serves the files, with the archive's services failing (or not).
std::shared_ptr<FakeArchive> files_archive(bool archive_fails) {
    auto fake = std::make_shared<FakeArchive>(test_sky());
    fake->serve_files(true);
    if (archive_fails) {
        fake->set_host_mode("gea.esac.esa.int", FakeArchive::Mode::server_error);
    }
    return fake;
}

starbench::CatalogueSettings settings_for(const std::filesystem::path& cache,
                                          std::shared_ptr<FakeArchive> fake) {
    starbench::CatalogueSettings settings;
    settings.cache_folder = cache;
    settings.transport = std::move(fake);
    return settings;
}

ConeQuery cone(double radius, double limit, bool spectra = false) {
    ConeQuery query;
    query.centre = field;
    query.radius = radius;
    query.magnitude_limit = limit;
    query.spectra = spectra;
    return query;
}

std::vector<std::int64_t> ids_of(const starbench::ConeResult& result) {
    std::vector<std::int64_t> ids;
    for (const auto& star : result.stars) {
        ids.push_back(star.source.source_id);
    }
    return ids;
}

/// The parts that read files of a table (not the lists, not the requests for the lengths).
std::size_t reads_of(const FakeArchive& fake, std::string_view prefix) {
    std::size_t count = 0;
    for (const HttpPartRequest& request : fake.part_requests()) {
        const auto slash = request.url.rfind('/');
        if (request.url.compare(slash + 1, prefix.size(), prefix) == 0 && request.length > 1) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("The list of Gaia's files is read, and lists in another form refused", "[catalogue]") {
    const auto files = detail::parse_bulk_index(index_text("GaiaSource_"), BulkTable::sources);
    REQUIRE(files.size() == 3);
    CHECK(files[0].first_pixel == 0);
    CHECK(files[0].last_pixel == 99);
    CHECK(files[0].md5 == "0123456789abcdef0123456789abcdef");
    CHECK(files[1].name == "GaiaSource_000100-000135.csv.gz");
    CHECK(files[2].last_pixel == 786431);
    CHECK(
        detail::parse_bulk_index(index_text("XpSampledMeanSpectrum_"), BulkTable::spectra).size() ==
        3);

    // Another table's files, a gap, a checksum that is not one, a range that does not reach the
    // end of the sky.
    CHECK_THROWS_AS(detail::parse_bulk_index(index_text("GaiaSource_"), BulkTable::spectra),
                    CatalogueError);
    CHECK_THROWS_AS(
        detail::parse_bulk_index(changed(index_text("GaiaSource_"), "000100-", "000101-"),
                                 BulkTable::sources),
        CatalogueError);
    CHECK_THROWS_AS(
        detail::parse_bulk_index(changed(index_text("GaiaSource_"), "fedcba98", "fedcba9x"),
                                 BulkTable::sources),
        CatalogueError);
    CHECK_THROWS_AS(detail::parse_bulk_index(changed(index_text("GaiaSource_"), "786431", "786430"),
                                             BulkTable::sources),
                    CatalogueError);
    CHECK_THROWS_AS(detail::parse_bulk_index("<html>Not here</html>", BulkTable::sources),
                    CatalogueError);
}

TEST_CASE("Sky tiles map to the files that hold them", "[catalogue]") {
    const auto files = detail::parse_bulk_index(index_text("GaiaSource_"), BulkTable::sources);
    // Tile 6 holds the pixels 96 to 111 of order 8: in the first two files. Tile 7 (112 to 127)
    // lies in the second alone, tile 8 (128 to 143) in the second and third.
    CHECK(detail::bulk_files_of_tiles(files, {6}) == std::vector<std::size_t>{0, 1});
    CHECK(detail::bulk_files_of_tiles(files, {7}) == std::vector<std::size_t>{1});
    CHECK(detail::bulk_files_of_tiles(files, {0, 7, 8, 49151}) ==
          std::vector<std::size_t>{0, 1, 2});
    CHECK(detail::bulk_file_tiles(files[1]) == std::vector<std::int64_t>{6, 7, 8});
    CHECK(detail::bulk_tile_within(files, {1}, 7));
    CHECK_FALSE(detail::bulk_tile_within(files, {1}, 6));
    CHECK(detail::bulk_tile_within(files, {0, 1}, 6));
    // A source's file from the HEALPix index in its source_id (order 8: source_id / 2^43).
    CHECK(detail::bulk_file_of_source(files, detail::first_source_id(8, 99)) == 0);
    CHECK(detail::bulk_file_of_source(files, detail::last_source_id(8, 135)) == 1);
    CHECK(detail::bulk_file_of_source(files, detail::first_source_id(8, 136)) == 2);
}

TEST_CASE("MD5 gives the digests of RFC 1321", "[catalogue]") {
    // The test suite of RFC 1321, appendix A.5.
    CHECK(detail::md5_hex("") == "d41d8cd98f00b204e9800998ecf8427e");
    CHECK(detail::md5_hex("a") == "0cc175b9c0f1b6a831c399e269772661");
    CHECK(detail::md5_hex("abc") == "900150983cd24fb0d6963f7d28e17f72");
    CHECK(detail::md5_hex("message digest") == "f96b697d7cb7938d525a2f31aaf161d0");
    CHECK(detail::md5_hex("abcdefghijklmnopqrstuvwxyz") == "c3fcd3d76192e4007dfb496cca67e13b");
    CHECK(detail::md5_hex("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") ==
          "d174ab98d277d9f5a5611c2c9f419d9f");
    const std::string digits = "1234567890123456789012345678901234567890123456789012345678901234"
                               "5678901234567890";
    CHECK(detail::md5_hex(digits) == "57edf4a22be3c955ac49da2e2107b67a");
    // In pieces of every size, the same digest.
    for (std::size_t piece = 1; piece < 70; piece += 3) {
        detail::Md5 md5;
        for (std::size_t at = 0; at < digits.size(); at += piece) {
            md5.add(std::string_view(digits).substr(at, piece));
        }
        CHECK(md5.hex_digest() == "57edf4a22be3c955ac49da2e2107b67a");
    }
}

TEST_CASE("gzip is undone as it arrives", "[catalogue]") {
    const std::string text = read_data("gaia_bulk_spectra.csv");
    const std::string compressed = starbench::test::gzip(text);
    for (const std::size_t piece :
         {std::size_t{1}, std::size_t{7}, std::size_t{4096}, compressed.size()}) {
        detail::GzipDecoder decoder;
        std::string out;
        for (std::size_t at = 0; at < compressed.size(); at += piece) {
            CHECK_FALSE(decoder.finished());
            decoder.add(std::string_view(compressed).substr(at, piece),
                        [&](std::string_view part) { out += part; });
        }
        CHECK(decoder.finished());
        CHECK(out == text);
    }
    // Two members one after the other, as gzip writes concatenated files.
    {
        detail::GzipDecoder decoder;
        std::string out;
        decoder.add(compressed + starbench::test::gzip("more\n"),
                    [&](std::string_view part) { out += part; });
        CHECK(out == text + "more\n");
        CHECK(decoder.finished());
    }
    // A damaged byte, the end missing, no gzip at all.
    {
        std::string damaged = compressed;
        damaged[damaged.size() / 2] = static_cast<char>(damaged[damaged.size() / 2] ^ 0x10);
        detail::GzipDecoder decoder;
        CHECK_THROWS_AS(decoder.add(damaged, [](std::string_view) {}), CatalogueError);
    }
    {
        detail::GzipDecoder decoder;
        decoder.add(std::string_view(compressed).substr(0, compressed.size() - 9),
                    [](std::string_view) {});
        CHECK_FALSE(decoder.finished());
    }
    {
        detail::GzipDecoder decoder;
        CHECK_THROWS_AS(decoder.add("<html>Not found</html>", [](std::string_view) {}),
                        CatalogueError);
    }
}

TEST_CASE("A file of gaia_source gives the archive's stars to the bit", "[catalogue]") {
    const std::string text = read_data("gaia_bulk_sources.csv");
    // The archive's answer for the same made-up stars: what the chain gives from the archive.
    const auto archive =
        detail::parse_tile_response({200, "text/csv", read_data("gaia_archive_cone_sources.csv")});
    REQUIRE(archive.size() == 19);
    std::map<std::int64_t, CatalogueSource> by_id;
    for (const CatalogueSource& source : archive) {
        by_id.emplace(source.source_id, source);
    }
    for (const std::size_t piece : {std::size_t{1}, std::size_t{333}, text.size()}) {
        const auto sources = read_sources(text, piece);
        // Every star with a G, in the file's order (by source_id); the one without G is not
        // handed on.
        REQUIRE(sources.size() == 19);
        CHECK(std::is_sorted(sources.begin(), sources.end(),
                             [](const CatalogueSource& a, const CatalogueSource& b) {
                                 return a.source_id < b.source_id;
                             }));
        for (const CatalogueSource& source : sources) {
            REQUIRE(by_id.contains(source.source_id));
            check_same_source(source, by_id.at(source.source_id));
        }
    }
    // Down to a limit, as a query asks.
    const auto bright = read_sources(text, text.size(), 9.0);
    CHECK(bright.size() == 3);
    CHECK(std::all_of(bright.begin(), bright.end(),
                      [](const CatalogueSource& source) { return source.g <= 9.0F; }));
}

TEST_CASE("A file of gaia_source in another form is refused", "[catalogue]") {
    const std::string text = read_data("gaia_bulk_sources.csv");
    const auto refused = [&](const std::string& damaged, const std::string& why) {
        CAPTURE(why);
        CHECK_THROWS_WITH(read_sources(damaged, 4096),
                          ContainsSubstring("GaiaSource_007410-007591.csv.gz") &&
                              ContainsSubstring(why));
    };
    refused(changed(text, "# %ECSV 1.0", "# %XSV 1.0"), "ECSV");
    refused(changed(text, "#   name: pmra\n", "#   name: pm_ra\n"), "pmra");
    refused(changed(text, "#   name: pmra\n#   datatype: float64\n#   unit: mas.yr**-1",
                    "#   name: pmra\n#   datatype: float64\n#   unit: deg.yr**-1"),
            "mas.yr**-1");
    refused(changed(text, "# delimiter: ','", "# delimiter: ' '"), "delimiter");
    refused(changed(text, ",source_id,random_index,", ",source,random_index,"), "column names");
    refused(changed(text, ",2016.0,", ",2015.5,"), "reference epoch");
    refused(changed(text, ",\"True\",", ",\"Maybe\","), "has_xp_sampled");
    refused(changed(text, ",65212962356330600,", ",6x5212962356330600,"), "source_id");
    refused(changed(text, "56.802853636277355,", ""), "values instead of");
    refused(text.substr(0, text.find("solution_id,designation")), "column names");
    // A source outside the file's pixels.
    CHECK_THROWS_WITH(
        [&] {
            detail::BulkTableReader reader(BulkTable::sources, "GaiaSource_000000-000099.csv.gz", 0,
                                           99);
            reader.add(text);
            reader.finish();
        }(),
        ContainsSubstring("outside the pixels of the file"));
}

TEST_CASE("The files for bulk download are asked for where ESA keeps those of Gaia DR3",
          "[catalogue]") {
    CHECK(detail::bulk_folder_url(BulkTable::sources) ==
          "https://cdn.gea.esac.esa.int/Gaia/gdr3/gaia_source/");
    CHECK(detail::bulk_index_url(BulkTable::sources) ==
          "https://cdn.gea.esac.esa.int/Gaia/gdr3/gaia_source/_MD5SUM.txt");
    CHECK(detail::bulk_folder_url(BulkTable::spectra) ==
          "https://cdn.gea.esac.esa.int/Gaia/gdr3/Spectroscopy/xp_sampled_mean_spectrum/");
    CHECK(detail::bulk_index_url(BulkTable::spectra) ==
          "https://cdn.gea.esac.esa.int/Gaia/gdr3/Spectroscopy/xp_sampled_mean_spectrum/"
          "_MD5SUM.txt");
}

TEST_CASE("A file of xp_sampled_mean_spectrum gives VizieR's spectrum", "[catalogue]") {
    const std::string text = read_data("gaia_bulk_spectra.csv");
    const auto spectra = read_spectra(text);
    REQUIRE(spectra.size() == 2);
    // The invented spectrum that VizieR's file gives with its eight digits: the files write the
    // same floats, so they are equal to the bit.
    const auto vizier = detail::parse_vizier_spectrum_response(
        {200, "text/plain", read_data("vizier_xp_sampled_one_star.tsv")});
    const std::int64_t id = 65212962356330600;
    REQUIRE(vizier.contains(id));
    check_same_spectrum(spectra.at(id), vizier.at(id));
    // The second, made up as a straight line.
    const SampledSpectrum& line = spectra.at(65213099795284077);
    CHECK(line.flux[0] == 1e-15F);
    CHECK(line.flux[342] > line.flux[0]);

    CHECK_THROWS_WITH(read_spectra(changed(text, "[2.5675767E-15,", "[")),
                      ContainsSubstring("has 342 values instead of 343"));
    CHECK_THROWS_WITH(read_spectra(changed(text, "[2.5675767E-15,", "[2.5675767E-15,1,")),
                      ContainsSubstring("more than 343 values"));
    CHECK_THROWS_WITH(read_spectra(changed(text, "\"[2.5675767E-15,", "\"(2.5675767E-15,")),
                      ContainsSubstring("not a list in brackets"));
    CHECK_THROWS_WITH(read_spectra(changed(text, "W.m**-2.nm**-1", "erg.s**-1")),
                      ContainsSubstring("W.m**-2.nm**-1"));
    // A null within a list stays a missing value.
    const auto with_null = read_spectra(changed(text, "[2.5675767E-15,", "[null,"));
    CHECK(std::isnan(with_null.at(id).flux[0]));
}

TEST_CASE("Reals of the files read as the archive's parser reads them", "[catalogue]") {
    for (const char* text : {"7.0E-4", "3.0354892E-11", "56.802853636277355", "-4.9754855661893735",
                             "2016.0", "1e300", "0.1", "-0.0", "6.3137293"}) {
        CAPTURE(text);
        const auto value = detail::bulk_real(text);
        REQUIRE(value);
        const auto expected = detail::parse_real(text);
        REQUIRE(expected);
        CHECK(same(*value, *expected));
    }
    CHECK(std::isnan(*detail::bulk_real("null")));
    CHECK(std::isnan(*detail::bulk_real("NaN")));
    CHECK(std::isnan(*detail::bulk_real("")));
    CHECK_FALSE(detail::bulk_real("1.5x"));
    CHECK_FALSE(detail::bulk_real("True"));
}

TEST_CASE("A file is read in parts, checked, and asked for again where a part is late",
          "[catalogue]") {
    // More than two parts of compressed bytes: random text barely compresses.
    std::mt19937_64 random(5);
    std::string text;
    text.reserve(18U << 20U);
    while (text.size() < (18U << 20U)) {
        const auto value = random();
        text.append(reinterpret_cast<const char*>(&value), sizeof value);
    }
    Server server;
    server.body = starbench::test::gzip(text);
    REQUIRE(server.body.size() > 2 * detail::bulk_part_bytes);
    detail::BulkFile file{0, 99, "GaiaSource_000000-000099.csv.gz", detail::md5_hex(server.body)};
    const std::string url = detail::bulk_folder_url(BulkTable::sources) + file.name;
    const auto send = [&](const HttpPartRequest& request) { return server(request); };
    CHECK(detail::bulk_file_size(send, url, file.name) == server.body.size());
    server.requests = 0;

    std::string out;
    std::vector<std::uint64_t> arrived;
    detail::read_bulk_file(
        send, url, file, server.body.size(), [&](std::uint64_t bytes) { arrived.push_back(bytes); },
        [&](std::string_view part) { out += part; });
    CHECK(out == text);
    CHECK(server.requests == 3);
    CHECK(arrived.size() == 3);
    CHECK(arrived.back() == server.body.size());

    // The second part is late once: it is asked for again, from the same byte, and the file
    // reads whole.
    server.requests = 0;
    server.before = [](std::size_t request) {
        if (request == 2) {
            throw starbench::CatalogueTimeout("no answer from cdn.gea.esac.esa.int in time");
        }
    };
    out.clear();
    detail::read_bulk_file(send, url, file, server.body.size(), {},
                           [&](std::string_view part) { out += part; });
    CHECK(out == text);
    CHECK(server.requests == 4);
    // Late three times: the time-out is passed on.
    server.requests = 0;
    server.before = [](std::size_t request) {
        if (request >= 2) {
            throw starbench::CatalogueTimeout("no answer from cdn.gea.esac.esa.int in time");
        }
    };
    CHECK_THROWS_AS(
        detail::read_bulk_file(send, url, file, server.body.size(), {}, [](std::string_view) {}),
        starbench::CatalogueTimeout);
    CHECK(server.requests == 4);
    server.before = {};

    // A checksum that does not match, a length that changed.
    detail::BulkFile wrong = file;
    wrong.md5 = detail::md5_hex("other");
    CHECK_THROWS_WITH(
        detail::read_bulk_file(send, url, wrong, server.body.size(), {}, [](std::string_view) {}),
        ContainsSubstring("arrived damaged: its MD5 checksum is"));
    CHECK_THROWS_WITH(detail::read_bulk_file(send, url, file, server.body.size() + 1, {},
                                             [](std::string_view) {}),
                      ContainsSubstring("changed its length"));
}

TEST_CASE("The answers to requests for parts of files are checked", "[catalogue]") {
    HttpPartRequest request;
    request.url = detail::bulk_folder_url(BulkTable::sources) + "GaiaSource_000000-000099.csv.gz";
    request.first = 100;
    request.length = 50;
    const auto answer = [&](HttpPartResponse response) {
        return detail::get_checked_part([response](const HttpPartRequest&) { return response; },
                                        request, "the file");
    };
    CHECK(answer({206, "", std::string(50, 'x'), 1000}).body.size() == 50);
    // The end of the file: fewer bytes than asked for.
    CHECK(answer({206, "", std::string(20, 'x'), 120}).body.size() == 20);
    CHECK_THROWS_AS(answer({206, "", std::string(20, 'x'), 1000}), detail::IncompleteAnswer);
    CHECK_THROWS_WITH(answer({206, "", std::string(60, 'x'), 1000}),
                      ContainsSubstring("more bytes than the part asked for"));
    CHECK_THROWS_WITH(answer({206, "", std::string(50, 'x'), std::nullopt}),
                      ContainsSubstring("without the length of the whole file"));
    // A server that ignores the range.
    CHECK_THROWS_WITH(answer({200, "", std::string(1000, 'x'), std::nullopt}),
                      ContainsSubstring("came whole where a part of it was asked for"));
    CHECK_THROWS_AS(answer({503, "", "", std::nullopt}), starbench::CatalogueServiceError);
    CHECK_THROWS_AS(answer({429, "", "", std::nullopt}), starbench::CatalogueServiceError);
    CHECK_THROWS_WITH(answer({404, "", "", std::nullopt}), ContainsSubstring("HTTP status 404"));
    try {
        (void)answer({404, "", "", std::nullopt});
    } catch (const starbench::CatalogueServiceError&) {
        FAIL("a file that is not there is no fault of the server");
    } catch (const CatalogueError&) {
    }
    // A whole small file from its start is a whole answer.
    request.first = 0;
    request.length = 5000;
    CHECK(answer({200, "", std::string(1000, 'x'), std::nullopt}).file_size == 1000);
}

TEST_CASE("The command-line transport asks curl for parts of files", "[catalogue]") {
    const auto transport = starbench::curl_transport(STARBENCH_FAKE_CURL_PATH);
    CHECK(transport->fetches_files());
    FakeArchive files(starbench::test::fake_curl_sky());
    files.serve_files(true);
    HttpPartRequest request;
    request.url = detail::bulk_index_url(BulkTable::sources);
    request.first = 10;
    request.length = 30;
    const HttpPartResponse part = transport->get_part(request, nullptr, {});
    const std::string whole = files.served_file(request.url);
    CHECK(part.status == 206);
    CHECK(part.body == whole.substr(10, 30));
    CHECK(part.file_size == whole.size());
    // A server that sends the whole file is stopped at the length of the part.
    request.url = "https://whole.invalid/file.csv.gz";
    CHECK_THROWS_WITH(transport->get_part(request, nullptr, {}),
                      ContainsSubstring("sent more than the part of the file asked for"));
}

TEST_CASE("Stars come from Gaia's files when the archive does not answer, the same as its own",
          "[catalogue]") {
    const ConeQuery query = cone(1.0, 15.0);
    // The archive's answer.
    const auto archive_cache = starbench::test::fresh_directory("bulk_reference");
    const auto reference_fake = files_archive(false);
    const auto reference =
        starbench::open_star_catalogue(settings_for(archive_cache, reference_fake))->query(query);
    CHECK(reads_of(*reference_fake, "GaiaSource_") == 0);

    const auto cache = starbench::test::fresh_directory("bulk_stars");
    const auto fake = files_archive(true);
    std::vector<std::string> messages;
    std::size_t bulk_files = 0;
    starbench::QueryControl control;
    control.progress = [&](std::string_view message) { messages.emplace_back(message); };
    control.figures = [&](const starbench::CatalogueProgress& figures) {
        bulk_files = std::max(bulk_files, figures.bulk_files);
    };
    const auto result =
        starbench::open_star_catalogue(settings_for(cache, fake))->query(query, control);
    CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), query));
    REQUIRE(result.stars.size() == reference.stars.size());
    for (std::size_t i = 0; i < result.stars.size(); ++i) {
        check_same_source(result.stars[i].source, reference.stars[i].source);
    }
    CHECK(fake->vizier_tile_requests() == 0);
    CHECK(reads_of(*fake, "GaiaSource_") > 0);
    CHECK(bulk_files > 0);
    CHECK(std::count_if(messages.begin(), messages.end(), [](const std::string& message) {
              return message.starts_with("Downloading Gaia's stars for this region of the sky "
                                         "from cdn.gea.esac.esa.int: ") &&
                     message.find("once; later runs use the stored copy") != std::string::npos;
          }) == 1);
    // Every tile of the files read is stored, not only those of the cone, each with its origin.
    const detail::TileStore store(cache);
    const auto coverage = starbench::describe_catalogue(cache);
    CHECK(coverage.tiles > detail::healpix_cone(6, field, 1.0 + 2.0 / 60.0).size());
    for (const std::int64_t index : coverage.tile_indices) {
        const auto tile = store.read_tile(index);
        REQUIRE(tile);
        CHECK(tile->origin == detail::DataOrigin::gaia_bulk);
        CHECK(tile->complete_through == 15.0);
    }
    // A query nearby finds them stored.
    fake->reset_counts();
    const auto nearby =
        starbench::open_star_catalogue(settings_for(cache, fake))->query(cone(0.5, 14.0));
    CHECK(nearby.fetched_tiles == 0);
    CHECK(fake->requests() == 0);
    CHECK(fake->part_requests().empty());
}

TEST_CASE("Spectra come from Gaia's files, the same as the archive's", "[catalogue]") {
    const ConeQuery query = cone(1.0, 13.0, true);
    const auto reference_fake = files_archive(false);
    const auto reference =
        starbench::open_star_catalogue(
            settings_for(starbench::test::fresh_directory("bulk_spectra_reference"),
                         reference_fake))
            ->query(query);
    CHECK(reads_of(*reference_fake, "XpSampledMeanSpectrum_") == 0);

    const auto cache = starbench::test::fresh_directory("bulk_spectra");
    const auto fake = std::make_shared<FakeArchive>(test_sky());
    fake->serve_files(true);
    fake->set_spectrum_mode(FakeArchive::Mode::database_error);
    const auto result = starbench::open_star_catalogue(settings_for(cache, fake))->query(query);
    REQUIRE(result.stars.size() == reference.stars.size());
    std::size_t spectra = 0;
    for (std::size_t i = 0; i < result.stars.size(); ++i) {
        REQUIRE((result.stars[i].spectrum == nullptr) == (reference.stars[i].spectrum == nullptr));
        if (result.stars[i].spectrum) {
            check_same_spectrum(*result.stars[i].spectrum, *reference.stars[i].spectrum);
            ++spectra;
        }
    }
    CHECK(spectra > 0);
    CHECK(fake->vizier_spectrum_requests() == 0);
    CHECK(reads_of(*fake, "XpSampledMeanSpectrum_") > 0);
    // Every spectrum of the files read is stored, beyond those of the cone.
    CHECK(starbench::describe_catalogue(cache).spectra > spectra);
}

TEST_CASE("A download takes spectra from Gaia's files first", "[catalogue]") {
    const auto folder = starbench::test::fresh_directory("bulk_download");
    const auto fake = files_archive(false);
    starbench::CatalogueDownloadRequest request;
    request.centre = field;
    request.radius = 1.0;
    request.magnitude_limit = 13.0;
    request.spectra = true;
    request.spectra_limit = 13.0;
    const auto plan = starbench::plan_catalogue_download(folder, request, {});
    CHECK(plan.spectrum_files >= 1);
    CHECK(plan.spectrum_file_bytes > 0);
    starbench::CatalogueDownloadControl control;
    control.wait = [](std::chrono::milliseconds) {};
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, control);
    CHECK(fake->spectrum_requests() == 0);
    CHECK(reads_of(*fake, "XpSampledMeanSpectrum_") > 0);
    std::size_t wanted = 0;
    for (const CatalogueSource& source : fake->sky()) {
        wanted += source.has_spectrum && source.g <= 13.0F &&
                          starbench::angular_distance(source.position, field) <= 1.0
                      ? 1U
                      : 0U;
    }
    CHECK(report.spectra >= wanted);
    const detail::TileStore store(folder);
    const std::int64_t tile = detail::healpix_pixel(6, field);
    CHECK((store.spectra_origins(tile) & detail::origin_bit(detail::DataOrigin::gaia_bulk)) != 0);
}

TEST_CASE("Gaia's files are left out above the size allowed, or when the user says no",
          "[catalogue]") {
    const ConeQuery query = cone(1.0, 12.0);
    for (const int answer : {-1, 0, 1}) {
        CAPTURE(answer);
        const auto cache = starbench::test::fresh_directory("bulk_policy");
        const auto fake = files_archive(true);
        auto settings = settings_for(cache, fake);
        settings.bulk_files.ask_above = 1;
        std::vector<starbench::BulkDownloadNotice> asked;
        if (answer >= 0) {
            settings.bulk_files.ask = [&](const starbench::BulkDownloadNotice& notice) {
                asked.push_back(notice);
                return answer == 1;
            };
        }
        std::vector<std::string> messages;
        starbench::QueryControl control;
        control.progress = [&](std::string_view message) { messages.emplace_back(message); };
        const auto result = starbench::open_star_catalogue(settings)->query(query, control);
        CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), query));
        CHECK(asked.size() == (answer >= 0 ? 1U : 0U));
        if (!asked.empty()) {
            CHECK_FALSE(asked.front().spectra);
            CHECK(asked.front().host == "cdn.gea.esac.esa.int");
            std::uint64_t bytes = 0;
            for (const std::string& name : asked.front().files) {
                bytes +=
                    fake->served_file(detail::bulk_folder_url(BulkTable::sources) + name).size();
            }
            CHECK(asked.front().bytes == bytes);
        }
        if (answer == 1) {
            CHECK(reads_of(*fake, "GaiaSource_") > 0);
            CHECK(fake->vizier_tile_requests() == 0);
        } else {
            // Nothing of the files is read, and VizieR answers; the files are no failed service.
            CHECK(reads_of(*fake, "GaiaSource_") == 0);
            CHECK(fake->vizier_tile_requests() > 0);
            CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
                return message.find("cdn.gea.esac.esa.int") != std::string::npos;
            }));
        }
    }
}

TEST_CASE("A damaged file of Gaia is not used, and the next service asked", "[catalogue]") {
    const ConeQuery query = cone(1.0, 12.0);
    const auto cache = starbench::test::fresh_directory("bulk_damaged");
    const auto fake = files_archive(true);
    fake->damage_files(true);
    const auto result = starbench::open_star_catalogue(settings_for(cache, fake))->query(query);
    CHECK(ids_of(result) == starbench::test::expected_ids(fake->sky(), query));
    CHECK(fake->vizier_tile_requests() > 0);
    const detail::TileStore store(cache);
    for (const std::int64_t index : starbench::describe_catalogue(cache).tile_indices) {
        CHECK(store.read_tile(index)->origin == detail::DataOrigin::vizier);
    }

    // A server that ignores ranges, and sends a whole file where its first byte was asked for
    // (its length), is not used either.
    const auto whole_cache = starbench::test::fresh_directory("bulk_whole");
    const auto whole = files_archive(true);
    whole->ignore_ranges(true);
    CHECK(ids_of(starbench::open_star_catalogue(settings_for(whole_cache, whole))->query(query)) ==
          starbench::test::expected_ids(whole->sky(), query));
    CHECK(reads_of(*whole, "GaiaSource_") == 0);
    CHECK(whole->vizier_tile_requests() > 0);
}

TEST_CASE("Reading Gaia's files stops when the query is cancelled", "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("bulk_cancel");
    const auto fake = files_archive(true);
    std::atomic<bool> cancel{false};
    fake->cancel_on_part(&cancel);
    starbench::QueryControl control;
    control.cancel = &cancel;
    CHECK_THROWS_AS(
        starbench::open_star_catalogue(settings_for(cache, fake))->query(cone(1.0, 12.0), control),
        starbench::CatalogueCancelled);
    CHECK(fake->part_requests().size() == 1);
    CHECK(starbench::describe_catalogue(cache).tiles == 0);
}

TEST_CASE("The tiles of a file of Gaia that was read are kept when the next file is not",
          "[catalogue]") {
    const auto cache = starbench::test::fresh_directory("bulk_kept");
    const auto fake = files_archive(true);
    // A field about the last tile that begins in the first of the fake files: it reaches into the
    // second file.
    const std::int64_t last = starbench::test::fake_bulk_file_pixels / 16;
    ConeQuery query;
    query.centre = detail::healpix_centre(detail::catalogue_tile_order, last);
    query.radius = 1.0;
    query.magnitude_limit = 12.0;
    std::vector<std::int64_t> whole;
    for (const std::int64_t tile : detail::healpix_cone(detail::catalogue_tile_order, query.centre,
                                                        query.radius + 2.0 / 60.0)) {
        if (tile < last) {
            whole.push_back(tile);
        }
    }
    REQUIRE_FALSE(whole.empty());
    std::atomic<bool> cancel{false};
    starbench::QueryControl control;
    control.cancel = &cancel;
    control.figures = [&](const starbench::CatalogueProgress& figures) {
        cancel = cancel || figures.bulk_file_number == 2;
    };
    CHECK_THROWS_AS(
        starbench::open_star_catalogue(settings_for(cache, fake))->query(query, control),
        starbench::CatalogueCancelled);
    CHECK(cancel);
    const detail::TileStore store(cache);
    for (const std::int64_t tile : whole) {
        CAPTURE(tile);
        CHECK(store.read_tile(tile));
    }
}

TEST_CASE("Gaia's files give the archive's stars and spectra today", "[catalogue][live]") {
    if (!starbench::detail::test_variable_set("STARBENCH_LIVE_CATALOGUE_TESTS")) {
        SKIP("reads real files; set STARBENCH_LIVE_CATALOGUE_TESTS to run it");
    }
    // The first megabytes of the first file of each table (no more: the files are large), and
    // the archive's answer for a few of their stars and the spectrum of one. Nothing is kept.
    const auto transport = starbench::curl_transport();
    const auto start_of = [&](BulkTable table, std::string_view name, std::uint64_t bytes,
                              const std::function<void(std::string_view)>& text) {
        HttpPartRequest request;
        request.url = detail::bulk_folder_url(table) + std::string(name);
        request.first = 0;
        request.length = bytes;
        detail::set_part_limits(request);
        const HttpPartResponse part = detail::get_checked_part(
            [&](const HttpPartRequest& r) { return transport->get_part(r, nullptr, {}); }, request,
            name);
        std::cout << name << ": " << part.body.size() << " of " << part.file_size.value_or(0)
                  << " bytes\n";
        detail::GzipDecoder decoder;
        decoder.add(part.body, text);
    };

    std::vector<CatalogueSource> stars;
    {
        detail::BulkTableReader reader(BulkTable::sources, "GaiaSource_000000-003111.csv.gz", 0,
                                       3111);
        reader.wanted = [](float g) { return g <= 13.0F; };
        reader.on_source = [&](const CatalogueSource& source) { stars.push_back(source); };
        start_of(BulkTable::sources, "GaiaSource_000000-003111.csv.gz", 10'000'000,
                 [&](std::string_view text) { reader.add(text); });
    }
    std::cout << stars.size() << " stars down to G = 13 in the start of the file\n";
    REQUIRE(stars.size() >= 3);
    stars.resize(std::min<std::size_t>(stars.size(), 8));
    std::vector<detail::SourceRange> ranges;
    for (const CatalogueSource& star : stars) {
        ranges.push_back({star.source_id, star.source_id});
    }
    starbench::HttpRequest request =
        detail::tile_request(ranges, 13.0, 100, detail::AnswerFormat::csv);
    detail::set_request_limits(request, 10.0, detail::CatalogueService::Protocol::gaia_archive);
    const auto archive = detail::parse_tile_response(transport->post(request, nullptr));
    REQUIRE(archive.size() == stars.size());
    std::map<std::int64_t, CatalogueSource> by_id;
    for (const CatalogueSource& source : archive) {
        by_id.emplace(source.source_id, source);
    }
    for (const CatalogueSource& star : stars) {
        REQUIRE(by_id.contains(star.source_id));
        check_same_source(star, by_id.at(star.source_id));
    }

    std::map<std::int64_t, SampledSpectrum> spectra;
    {
        detail::BulkTableReader reader(BulkTable::spectra,
                                       "XpSampledMeanSpectrum_000000-003111.csv.gz", 0, 3111);
        reader.on_spectrum = [&](std::int64_t id, const SampledSpectrum& spectrum) {
            spectra.emplace(id, spectrum);
        };
        start_of(BulkTable::spectra, "XpSampledMeanSpectrum_000000-003111.csv.gz", 1'000'000,
                 [&](std::string_view text) { reader.add(text); });
    }
    REQUIRE_FALSE(spectra.empty());
    const auto& [id, spectrum] = *spectra.begin();
    std::cout << "the spectrum of " << detail::integer_text(id) << " from the file\n";
    // The archive's DataLink service, else VizieR, whichever answers. The archive's floats are
    // the file's to the bit; VizieR writes eight digits, which can be a unit of the ninth off.
    bool compared = false;
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.protocol == detail::CatalogueService::Protocol::gaia_bulk) {
            continue;
        }
        try {
            starbench::HttpRequest ask =
                service.protocol == detail::CatalogueService::Protocol::gaia_archive
                    ? detail::spectrum_request({id})
                    : detail::vizier_spectrum_request(service.host, id);
            detail::set_request_limits(ask, 20.0, service.protocol);
            const auto response = transport->post(ask, nullptr);
            const auto answer = service.protocol == detail::CatalogueService::Protocol::gaia_archive
                                    ? detail::parse_spectrum_response(response)
                                    : detail::parse_vizier_spectrum_response(response);
            REQUIRE(answer.contains(id));
            std::cout << service.host << ": the spectrum\n";
            if (service.protocol == detail::CatalogueService::Protocol::gaia_archive) {
                check_same_spectrum(spectrum, answer.at(id));
            } else {
                for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
                    CHECK(std::abs(spectrum.flux[i] - answer.at(id).flux[i]) <=
                          1e-7F * std::abs(spectrum.flux[i]));
                }
            }
            compared = true;
            break;
        } catch (const CatalogueError& error) {
            std::cout << service.host << ": " << error.what() << "\n";
        }
    }
    if (!compared) {
        WARN("no service gave the spectrum to compare");
    }
}
