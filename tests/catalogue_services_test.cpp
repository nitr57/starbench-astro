// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the services of the chain (src/catalogue/service_chain.h, src/catalogue/vizier.h)
// against answers in the services' formats, in tests/data/catalogue:
//   gaia_archive_cone_sources.csv     the Gaia archive of ESA (TAP, CSV): 19 stars with G up to
//                                     15 within 6 arcminutes of RA 56.75, Dec +24.1167
//   vizier_cone_sources.tsv           VizieR (I/355/gaiadr3) for the same stars
//   vizier_xp_sampled_one_star.tsv    VizieR (I/355/xpsample): the sampled spectrum of one of them
//   vizier_no_rows.tsv                VizieR's answer to a constraint that no row meets
//   vizier_unknown_table.tsv          VizieR's answer to a table it does not have
//   vizier_database_unreachable.tsv   a mirror of VizieR while its database could not be reached
// The files mirror the services' answers in their format, with made-up values: their layout
// (VizieR's lines of description, column descriptions and error lines, the columns' widths,
// decimals and nulls, the order of a spectrum's rows) is that of real answers, without the
// services' contact addresses and with the request lines shortened; every star and the spectrum
// are invented. Their source_ids encode their positions as Gaia's do (the HEALPix index at
// order 12 times 2^35, plus a serial number), the archive's values are doubles and floats written
// in full, VizieR's the same values with its columns' decimals. The repository holds no Gaia
// data; the comparison of real answers of both services is in the test that asks them.
//
// One test asks the real services; it runs only when the environment variable
// STARBENCH_LIVE_CATALOGUE_TESTS is set (to anything), as it needs the network and curl.

#include "catalogue_test_support.h"
#include "test_support.h"

#include "catalogue/gaia_archive.h"
#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/tile_store.h"
#include "catalogue/vizier.h"
#include "test_environment.h"
#include "text/number_text.h"

#include <starbench/star_catalogue.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CatalogueError;
using starbench::CatalogueSource;
using starbench::HttpResponse;
using starbench::SampledSpectrum;

namespace detail = starbench::detail;

namespace {

std::filesystem::path data_file(const char* name) {
    return std::filesystem::path(STARBENCH_TEST_DATA_DIR) / "catalogue" / name;
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    REQUIRE(stream);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

HttpResponse answer_in_file(const char* name, const char* content_type) {
    return {200, content_type, read_file(data_file(name))};
}

/// The made-up sources of the files: the brightest, and the one whose spectrum is given.
constexpr std::int64_t brightest_source = 66715513715163237;
constexpr std::int64_t source_with_spectrum = 65212962356330600;

/// The sky tile of a source_id.
std::int64_t tile_of(std::int64_t source_id) {
    return detail::pixel_of_source_id(detail::catalogue_tile_order, source_id);
}

/// VizieR's answer with only the rows of the sources of the tile, as VizieR answers a request
/// for one tile.
HttpResponse rows_of_tile(const HttpResponse& response, std::int64_t tile) {
    HttpResponse kept = response;
    kept.body.clear();
    bool rows = false;
    std::size_t start = 0;
    while (start < response.body.size()) {
        const std::size_t end = std::min(response.body.find('\n', start), response.body.size());
        const std::string line = response.body.substr(start, end - start);
        start = end + 1;
        if (rows && !line.empty() && line.front() != '#') {
            const auto id = detail::parse_integer(
                line.substr(0, line.find('\t')).erase(0, line.find_first_not_of(' ')));
            REQUIRE(id);
            if (tile_of(*id) != tile) {
                continue;
            }
        }
        rows = rows || line.starts_with("---");
        kept.body += line + "\n";
    }
    return kept;
}

/// The sources of VizieR's answer in the file, read as the answers to the requests for their
/// tiles down to G = 15.
std::vector<CatalogueSource> vizier_sources() {
    const HttpResponse response = answer_in_file("vizier_cone_sources.tsv", "text/plain");
    std::set<std::int64_t> tiles;
    for (const auto& row : detail::parse_asu_tsv(response, "sources").rows) {
        tiles.insert(tile_of(*detail::parse_integer(row.front())));
    }
    std::vector<CatalogueSource> sources;
    for (const std::int64_t tile : tiles) {
        const auto part =
            detail::parse_vizier_tile_response(rows_of_tile(response, tile), tile, 15.0);
        sources.insert(sources.end(), part.begin(), part.end());
    }
    return sources;
}

/// Whether two floats, as the engine keeps them, are the same or a unit of the last place of a
/// float apart: VizieR writes six decimals of the archive's magnitudes and eight significant
/// digits of its fluxes.
bool same_or_next_float(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    return a == b || std::nextafter(a, b) == b;
}

bool within(float a, float b, double tolerance) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    return std::abs(static_cast<double>(a) - static_cast<double>(b)) <= tolerance;
}

/// Checks that the answers of two services for the same stars give the same engine data: the
/// same ids, flags and missing values, the values as far as VizieR writes them (11 decimals of a
/// degree, 4 of a mas, 3 of a mas a year, 6 of a magnitude).
void check_same_sources(const std::vector<CatalogueSource>& reference,
                        const std::vector<CatalogueSource>& other) {
    REQUIRE(other.size() == reference.size());
    std::map<std::int64_t, const CatalogueSource*> by_id;
    for (const CatalogueSource& source : other) {
        by_id.emplace(source.source_id, &source);
    }
    for (const CatalogueSource& first : reference) {
        CAPTURE(first.source_id);
        REQUIRE(by_id.contains(first.source_id));
        const CatalogueSource& second = *by_id.at(first.source_id);
        CHECK(std::abs(first.position.ra - second.position.ra) <= 5.1e-12);
        CHECK(std::abs(first.position.dec - second.position.dec) <= 5.1e-12);
        CHECK(within(first.parallax, second.parallax, 5.1e-5));
        CHECK(within(first.pm_ra, second.pm_ra, 5.1e-4));
        CHECK(within(first.pm_dec, second.pm_dec, 5.1e-4));
        CHECK(same_or_next_float(first.g, second.g));
        CHECK(same_or_next_float(first.bp, second.bp));
        CHECK(same_or_next_float(first.rp, second.rp));
        CHECK(first.has_spectrum == second.has_spectrum);
    }
}

/// Checks that two spectra of the same source are the same as far as VizieR writes them.
void check_same_spectrum(const SampledSpectrum& reference, const SampledSpectrum& other) {
    for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
        CAPTURE(i);
        CHECK(same_or_next_float(reference.flux[i], other.flux[i]));
        CHECK(same_or_next_float(reference.flux_error[i], other.flux_error[i]));
    }
}

} // namespace

TEST_CASE("VizieR's tab-separated answers are read with their description, names and units",
          "[catalogue][vizier]") {
    const auto table =
        detail::parse_asu_tsv(answer_in_file("vizier_cone_sources.tsv", "text/plain"), "sources");
    CHECK(table.columns == std::vector<std::string>{"Source", "RA_ICRS", "DE_ICRS", "Plx", "pmRA",
                                                    "pmDE", "Gmag", "BPmag", "RPmag", "XPsamp"});
    CHECK(table.units == std::vector<std::string>{"", "deg", "deg", "mas", "mas/yr", "mas/yr",
                                                  "mag", "mag", "mag", ""});
    REQUIRE(table.rows.size() == 19);
    // Values without their padding; a missing value is empty.
    CHECK(table.rows[0][0] == "66715513715163237");
    CHECK(table.rows[0][1] == "056.83273816658");
    CHECK(table.rows[0][2] == "+24.16019293872");
    CHECK(table.rows[2][3].empty());
    CHECK(table.rows[2][6] == "8.671866");
    CHECK(table.rows[16][7].empty());
    CHECK(table.rows[16][8].empty());

    // No rows: no column lines at all.
    CHECK(detail::parse_asu_tsv(answer_in_file("vizier_no_rows.tsv", "text/plain"), "sources")
              .columns.empty());
    CHECK(detail::parse_vizier_tile_response(answer_in_file("vizier_no_rows.tsv", "text/plain"),
                                             474, 15.0)
              .empty());
    // An error of VizieR comes with HTTP status 200, as a line of the description.
    CHECK_THROWS_WITH(
        detail::parse_asu_tsv(answer_in_file("vizier_unknown_table.tsv", "text/plain"), "sources"),
        "VizieR refused the request for sources: Table or Catalog not found: I/9999/none");
    // So is a fault of the service itself, which may pass, before an answer of another form.
    CHECK_THROWS_AS(detail::parse_asu_tsv(
                        answer_in_file("vizier_database_unreachable.tsv", "text/plain"), "sources"),
                    starbench::CatalogueServiceError);
    CHECK_THROWS_WITH(
        detail::parse_asu_tsv(answer_in_file("vizier_database_unreachable.tsv", "text/plain"),
                              "sources"),
        "VizieR could not answer the request for sources: The database is not "
        "currently reachable.");
    // The page of a service that is unavailable is a fault of the service, which may pass.
    CHECK_THROWS_AS(detail::parse_asu_tsv({404, "text/html", "<html></html>"}, "sources"),
                    starbench::CatalogueServiceError);
    CHECK_THROWS_AS(detail::parse_asu_tsv({503, "text/html", ""}, "sources"),
                    starbench::CatalogueServiceError);
    CHECK_THROWS_WITH(detail::parse_asu_tsv({200, "text/csv", "source_id,ra\n1,2\n"}, "sources"),
                      ContainsSubstring("not an answer of VizieR's ASU interface"));
    CHECK_THROWS_WITH(detail::parse_asu_tsv({200, "text/plain", "\x1f\x8b\x08rest"}, "sources"),
                      ContainsSubstring("compressed"));
    CHECK_THROWS_WITH(detail::parse_asu_tsv({200, "text/plain", "#\nSource\n \n"}, "sources"),
                      ContainsSubstring("ends before its rows"));
    CHECK_THROWS_WITH(
        detail::parse_asu_tsv({200, "text/plain", "#\nA\tB\n\t\n---\t---\n1\t2\t3\n"}, "sources"),
        ContainsSubstring("row 1 has 3 values instead of 2"));
}

TEST_CASE("VizieR's answer for a tile is checked against the request", "[catalogue][vizier]") {
    const HttpResponse response = answer_in_file("vizier_cone_sources.tsv", "text/plain");
    const std::int64_t tile = tile_of(brightest_source);
    const HttpResponse part = rows_of_tile(response, tile);
    const auto sources = detail::parse_vizier_tile_response(part, tile, 15.0);
    REQUIRE(sources.size() == 8);
    CHECK(sources.front().source_id == brightest_source);
    CHECK(sources.front().position.ra == 56.83273816658);
    CHECK(sources.front().position.dec == 24.16019293872);
    CHECK(sources.front().parallax == static_cast<float>(7.1475));
    CHECK(sources.front().pm_ra == static_cast<float>(19.811));
    CHECK(sources.front().pm_dec == static_cast<float>(-46.334));
    CHECK(sources.front().g == static_cast<float>(6.313729));
    CHECK_FALSE(sources.front().has_spectrum);
    CHECK(sources[1].has_spectrum);
    // A two-parameter solution: no parallax and no proper motion.
    CHECK(std::isnan(sources[2].parallax));
    CHECK(std::isnan(sources[2].pm_ra));
    CHECK(std::isnan(sources[2].pm_dec));

    const auto broken = [&](const std::string& from, const std::string& to) {
        HttpResponse changed = part;
        const auto at = changed.body.find(from);
        REQUIRE(at != std::string::npos);
        changed.body.replace(at, from.size(), to);
        return changed;
    };
    // The request went to another tile.
    CHECK_THROWS_WITH(detail::parse_vizier_tile_response(part, tile + 1, 15.0),
                      ContainsSubstring("is not in the requested sky tile"));
    // Another unit, another column, rows out of order, a flag that is not one.
    CHECK_THROWS_WITH(
        detail::parse_vizier_tile_response(broken("\tmas/yr\t", "\tarcsec/yr\t"), tile, 15.0),
        ContainsSubstring("the column pmRA is in 'arcsec/yr' instead of 'mas/yr'"));
    CHECK_THROWS_WITH(
        detail::parse_vizier_tile_response(broken("\tXPsamp\n", "\tXPcont\n"), tile, 15.0),
        ContainsSubstring("the column XPsamp is missing"));
    CHECK_THROWS_WITH(
        detail::parse_vizier_tile_response(broken("\t 8.206456\t", "\t 5.206456\t"), tile, 15.0),
        ContainsSubstring("not ordered by G"));
    CHECK_THROWS_WITH(
        detail::parse_vizier_tile_response(broken("\t 6.332084\t0", "\t 6.332084\t7"), tile, 15.0),
        ContainsSubstring("the value '7' of XPsamp is not 0 or 1"));
    // A source fainter than the limit that VizieR was sent: the constraint was not applied.
    CHECK_THROWS_WITH(detail::parse_vizier_tile_response(part, tile, 13.0),
                      ContainsSubstring("beyond the requested limit"));
}

TEST_CASE("VizieR's requests ask for one tile or the spectra of a few sources",
          "[catalogue][vizier]") {
    const std::int64_t tile = 474;
    const starbench::HttpRequest request =
        detail::vizier_tile_request("vizier.cfa.harvard.edu", tile, 15.0, 50000);
    CHECK(request.url == "https://vizier.cfa.harvard.edu/viz-bin/asu-tsv");
    CHECK(request.content_type == "application/x-www-form-urlencoded");
    using starbench::test::form_value;
    CHECK(form_value(request.body, "-source") == "I/355/gaiadr3");
    CHECK(form_value(request.body, "-out") ==
          "Source,RA_ICRS,DE_ICRS,Plx,pmRA,pmDE,Gmag,BPmag,RPmag,XPsamp");
    CHECK(form_value(request.body, "Source") ==
          detail::integer_text(detail::first_source_id(6, tile)) + ".." +
              detail::integer_text(detail::last_source_id(6, tile)));
    CHECK(form_value(request.body, "Gmag") == "<=15.000000");
    CHECK(form_value(request.body, "-sort") == "Gmag");
    CHECK(form_value(request.body, "-out.max") == "50000");
    // The cone around the tile, with a decimal point in the right ascension (which VizieR would
    // otherwise read as hours) and a sign before the declination.
    const std::string centre = form_value(request.body, "-c");
    const starbench::SkyPosition middle = detail::healpix_centre(6, tile);
    CHECK(centre.find('.') < centre.find(' '));
    CHECK(centre[centre.find(' ') + 1] == '+');
    CHECK(std::stod(centre) == Catch::Approx(middle.ra).margin(1e-6));
    CHECK(std::stod(form_value(request.body, "-c.rd")) ==
          Catch::Approx(detail::healpix_radius(6, tile) + 2.0 / 60.0).margin(1e-6));

    // A spectrum by its source_id alone.
    const starbench::HttpRequest spectrum =
        detail::vizier_spectrum_request("vizier.cds.unistra.fr", source_with_spectrum);
    CHECK(spectrum.url == "https://vizier.cds.unistra.fr/viz-bin/asu-tsv");
    CHECK(spectrum.body == "-source=I%2F355%2Fxpsample&-out=Source%2Clambda%2CFlux%2Ce_Flux&"
                           "Source=65212962356330600&-out.max=344");
}

TEST_CASE("The time limits of a request suit its service and size", "[catalogue][vizier]") {
    using std::chrono::seconds;
    using Protocol = detail::CatalogueService::Protocol;
    starbench::HttpRequest request;
    detail::set_request_limits(request, 0.0, Protocol::gaia_archive);
    CHECK(request.connect_limit == seconds(10));
    CHECK(request.silence_limit == seconds(20));
    CHECK(request.time_limit == seconds(60));
    detail::set_request_limits(request, 1e9, Protocol::gaia_archive);
    CHECK(request.silence_limit == seconds(90));
    CHECK(request.time_limit == seconds(300));
    // VizieR works through a cone before it answers.
    detail::set_request_limits(request, 0.0, Protocol::vizier);
    CHECK(request.connect_limit == seconds(10));
    CHECK(request.silence_limit == seconds(90));
    CHECK(request.time_limit == seconds(180));
    detail::set_request_limits(request, 1e9, Protocol::vizier);
    CHECK(request.silence_limit == seconds(180));
    CHECK(request.time_limit == seconds(600));
}

TEST_CASE("VizieR's sampled spectra are those of the engine: 343 samples in W/m2/nm",
          "[catalogue][vizier]") {
    const HttpResponse response = answer_in_file("vizier_xp_sampled_one_star.tsv", "text/plain");
    const auto spectra = detail::parse_vizier_spectrum_response(response);
    REQUIRE(spectra.size() == 1);
    const SampledSpectrum& spectrum = spectra.at(source_with_spectrum);
    // The first and last samples, which the answer gives in another order than by wavelength.
    CHECK(spectrum.flux[0] == static_cast<float>(2.5675767e-15));
    CHECK(spectrum.flux_error[0] == static_cast<float>(1.8031532e-16));
    CHECK(spectrum.flux[1] == static_cast<float>(2.5721204e-15));
    CHECK(spectrum.flux[342] == static_cast<float>(5.2569723e-16));
    CHECK(spectrum.flux_error[342] == static_cast<float>(2.9032091e-17));
    for (std::size_t i = 0; i < SampledSpectrum::samples; ++i) {
        CHECK(std::isfinite(spectrum.flux[i]));
        CHECK(spectrum.flux_error[i] > 0.0F);
    }

    const auto changed = [&](const std::string& from, const std::string& to) {
        HttpResponse copy = response;
        const auto at = copy.body.find(from);
        REQUIRE(at != std::string::npos);
        copy.body.replace(at, from.size(), to);
        return copy;
    };
    CHECK_THROWS_WITH(detail::parse_vizier_spectrum_response(changed("\t 338\t", "\t 337\t")),
                      ContainsSubstring("the wavelength '337' of source 65212962356330600 is not "
                                        "one of 336, 338, ... 1020 nm"));
    CHECK_THROWS_WITH(detail::parse_vizier_spectrum_response(changed("\t 338\t", "\t 340\t")),
                      ContainsSubstring("has the wavelength 340 nm twice"));
    CHECK_THROWS_WITH(
        detail::parse_vizier_spectrum_response(changed("W/m2/nm\tW/m2/nm", "W/m2/nm\tmJy")),
        ContainsSubstring("the column e_Flux is in 'mJy' instead of 'W/m2/nm'"));
    // A spectrum without all its samples.
    HttpResponse short_one = response;
    const auto row = short_one.body.find("  65212962356330600\t 338\t");
    short_one.body.erase(row, short_one.body.find('\n', row) - row + 1);
    CHECK_THROWS_WITH(detail::parse_vizier_spectrum_response(short_one),
                      ContainsSubstring("has 342 of the 343 samples"));
}

TEST_CASE("The archive and VizieR give the same sources", "[catalogue][vizier]") {
    // The same 19 made-up stars in the formats of both services: the archive's doubles and
    // floats in full, VizieR's fixed decimals, nulls as empty values in both (a two-parameter
    // solution, a source without BP and RP).
    const auto from_archive =
        detail::parse_tile_response(answer_in_file("gaia_archive_cone_sources.csv", "text/csv"));
    const auto from_vizier = vizier_sources();
    REQUIRE(from_archive.size() == 19);
    check_same_sources(from_archive, from_vizier);
    // The nulls are there: in both, as check_same_sources compares them.
    CHECK(std::count_if(from_archive.begin(), from_archive.end(), [](const auto& source) {
              return std::isnan(source.parallax) && std::isnan(source.pm_dec);
          }) == 1);
    CHECK(std::count_if(from_archive.begin(), from_archive.end(), [](const auto& source) {
              return std::isnan(source.bp) && std::isnan(source.rp);
          }) == 1);
    // The source_ids encode the positions as Gaia's do, so the tiles above are those of the
    // stars; both tiles of the cone are there.
    std::set<std::int64_t> tiles;
    for (const CatalogueSource& source : from_archive) {
        CAPTURE(source.source_id);
        CHECK(detail::pixel_of_source_id(12, source.source_id) ==
              detail::healpix_pixel(12, source.position));
        tiles.insert(tile_of(source.source_id));
    }
    CHECK(tiles == std::set<std::int64_t>{463, 474});
    // Both at the epoch and in the frame of Gaia DR3: VizieR says so in its description.
    CHECK_THAT(read_file(data_file("vizier_cone_sources.tsv")),
               ContainsSubstring("#Coosys\tH_2016.000:\tICRS") &&
                   ContainsSubstring("Right ascension (ICRS) at Ep=2016.0"));
}

TEST_CASE("The tile store keeps where tiles and spectra came from", "[catalogue][vizier]") {
    const auto folder = starbench::test::fresh_directory("catalogue_origins");
    const detail::TileStore store(folder);
    detail::StoredTile tile;
    tile.index = 474;
    tile.complete_through = 15.0;
    tile.origin = detail::DataOrigin::vizier;
    tile.sources = vizier_sources();
    std::erase_if(tile.sources,
                  [](const CatalogueSource& source) { return tile_of(source.source_id) != 474; });
    store.write_tile(tile);
    const auto read = store.read_tile(474);
    REQUIRE(read);
    CHECK(read->origin == detail::DataOrigin::vizier);
    CHECK(read->sources.size() == tile.sources.size());
    tile.origin = detail::DataOrigin::gaia_archive;
    store.write_tile(tile);
    CHECK(store.read_tile(474)->origin == detail::DataOrigin::gaia_archive);

    // Spectra from both: both are named.
    const auto spectra = detail::parse_vizier_spectrum_response(
        answer_in_file("vizier_xp_sampled_one_star.tsv", "text/plain"));
    CHECK(store.spectra_origins(463) == 0);
    store.add_spectra(463, spectra, detail::origin_bit(detail::DataOrigin::vizier));
    CHECK(store.spectra_origins(463) == detail::origin_bit(detail::DataOrigin::vizier));
    std::map<std::int64_t, SampledSpectrum> other{
        {source_with_spectrum + 1, spectra.begin()->second}};
    store.add_spectra(463, other, detail::origin_bit(detail::DataOrigin::gaia_archive));
    CHECK(store.spectra_origins(463) == (detail::origin_bit(detail::DataOrigin::vizier) |
                                         detail::origin_bit(detail::DataOrigin::gaia_archive)));
    CHECK(store.read_spectra(463).size() == 2);
}

TEST_CASE("The services of the chain answer today with the same data",
          "[catalogue][vizier][live]") {
    if (!starbench::detail::test_variable_set("STARBENCH_LIVE_CATALOGUE_TESTS")) {
        SKIP("asks the real services; set STARBENCH_LIVE_CATALOGUE_TESTS to run it");
    }
    // A sky tile of the Pleiades down to G = 9 from every service, and the spectrum of one of its
    // stars: small requests. The real answers are compared as the made-up ones above are; nothing
    // of them is kept.
    using Protocol = detail::CatalogueService::Protocol;
    const auto transport = starbench::curl_transport();
    const std::int64_t tile = 474;
    std::map<std::string, std::vector<CatalogueSource>> answers;
    std::string archive_host;
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.protocol == Protocol::gaia_bulk) {
            continue; // Compared in gaia_bulk_test.cpp.
        }
        const std::string host(service.host);
        try {
            starbench::HttpRequest request =
                service.protocol == Protocol::gaia_archive
                    ? detail::tile_request(
                          {{detail::first_source_id(6, tile), detail::last_source_id(6, tile)}},
                          9.0, 1000, detail::AnswerFormat::csv)
                    : detail::vizier_tile_request(service.host, tile, 9.0, 1000);
            detail::set_request_limits(request, 10.0, service.protocol);
            const HttpResponse response = transport->post(request, nullptr);
            answers[host] = service.protocol == Protocol::gaia_archive
                                ? detail::parse_tile_response(response)
                                : detail::parse_vizier_tile_response(response, tile, 9.0);
            if (service.protocol == Protocol::gaia_archive) {
                archive_host = host;
            }
            std::cout << host << ": " << answers[host].size() << " stars\n";
        } catch (const CatalogueError& error) {
            std::cout << host << ": " << error.what() << "\n";
        }
    }
    REQUIRE_FALSE(answers.empty());
    // The archive's answer, with its values in full, is the one the others are compared with.
    const std::string reference =
        answers.contains(archive_host) ? archive_host : answers.begin()->first;
    const std::vector<CatalogueSource>& stars = answers.at(reference);
    for (const auto& [host, sources] : answers) {
        CAPTURE(reference, host);
        check_same_sources(stars, sources);
    }

    const auto with_spectrum = std::find_if(
        stars.begin(), stars.end(), [](const CatalogueSource& star) { return star.has_spectrum; });
    REQUIRE(with_spectrum != stars.end());
    const std::int64_t id = with_spectrum->source_id;
    std::map<std::string, SampledSpectrum> spectra;
    std::string archive_spectrum;
    for (const detail::CatalogueService& service : detail::catalogue_services()) {
        if (service.protocol == Protocol::gaia_bulk) {
            continue; // Compared in gaia_bulk_test.cpp.
        }
        const std::string host(service.host);
        try {
            starbench::HttpRequest request = service.protocol == Protocol::gaia_archive
                                                 ? detail::spectrum_request({id})
                                                 : detail::vizier_spectrum_request(host, id);
            detail::set_request_limits(request, 20.0, service.protocol);
            const HttpResponse response = transport->post(request, nullptr);
            const auto answer = service.protocol == Protocol::gaia_archive
                                    ? detail::parse_spectrum_response(response)
                                    : detail::parse_vizier_spectrum_response(response);
            CHECK(answer.size() == 1);
            if (answer.contains(id)) {
                spectra.emplace(host, answer.at(id));
                if (service.protocol == Protocol::gaia_archive) {
                    archive_spectrum = host;
                }
            }
            std::cout << host << ": the spectrum of " << detail::integer_text(id) << "\n";
        } catch (const CatalogueError& error) {
            std::cout << host << ": " << error.what() << "\n";
        }
    }
    REQUIRE_FALSE(spectra.empty());
    const std::string spectrum_reference =
        spectra.contains(archive_spectrum) ? archive_spectrum : spectra.begin()->first;
    for (const auto& [host, spectrum] : spectra) {
        CAPTURE(spectrum_reference, host);
        check_same_spectrum(spectra.at(spectrum_reference), spectrum);
    }
}
