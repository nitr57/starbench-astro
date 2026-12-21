// SPDX-License-Identifier: GPL-3.0-or-later

// The surveys of starbench/sky_survey.h: the request for a cutout (its grid by the grid rule, for
// turned, mirrored and wide fields, at RA 0 and near a pole, and what its URL sends), the reading
// of the answer, the cache, the refusals offline and when the service fails, cancellation, and
// how finely a cutout resolves the sky. The service is the fake hips2fits of
// survey_test_support.h; nothing goes to the network.

#include "survey_test_support.h"
#include "test_support.h"

#include <starbench/sky_survey.h>
#include <starbench/star_catalogue.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::CatalogueError;
using starbench::CatalogueSettings;
using starbench::SkyPosition;
using starbench::SurveyCutoutRequest;
using starbench::WorldCoordinates;
using starbench::test::FakeSurvey;

namespace {

const starbench::SkySurvey& halpha() {
    const starbench::SkySurvey* survey = starbench::find_sky_survey("halpha_survey");
    REQUIRE(survey != nullptr);
    return *survey;
}

/// The determinant of a solution's matrix: its sign is the parity.
double determinant(const WorldCoordinates& solution) {
    const auto& m = solution.matrix;
    return m[0] * m[3] - m[1] * m[2];
}

/// Checks that the grid holds every point of the image's edges with at least margin pixels to
/// spare, that its pixel follows the grid rule, and that it keeps the image's orientation and
/// parity.
void check_holds(const SurveyCutoutRequest& request, const WorldCoordinates& solution,
                 std::size_t width, std::size_t height, double margin) {
    const auto extent = starbench::field_extent(solution, width, height);
    const double pixel = starbench::survey_pixel_scale(halpha(), std::max(extent[0], extent[1]));
    CHECK_THAT(request.grid.pixel_scale(), WithinAbs(pixel, 1e-6 * pixel));
    CHECK((determinant(request.grid) > 0.0) == (determinant(solution) > 0.0));
    CHECK(request.grid.mirrored() == solution.mirrored());
    double turn = std::fmod(request.grid.rotation() - solution.rotation() + 540.0, 360.0) - 180.0;
    CHECK(std::abs(turn) < 0.05);
    const SkyPosition centre = solution.field_centre(width, height);
    CHECK(starbench::angular_distance(request.grid.reference, centre) < 1e-9);
    CHECK(request.grid.reference_pixel.x == static_cast<double>(request.width) / 2.0);
    CHECK(request.grid.reference_pixel.y == static_cast<double>(request.height) / 2.0);
    double closest = std::numeric_limits<double>::max();
    const double w = static_cast<double>(width);
    const double h = static_cast<double>(height);
    for (int k = 0; k <= 100; ++k) {
        const double t = k / 100.0;
        for (const starbench::PixelPosition at :
             {starbench::PixelPosition{t * w, 0.0}, starbench::PixelPosition{t * w, h},
              starbench::PixelPosition{0.0, t * h}, starbench::PixelPosition{w, t * h}}) {
            const auto there = request.grid.sky_to_pixel(solution.pixel_to_sky(at));
            REQUIRE(there);
            closest = std::min({closest, there->x, there->y,
                                static_cast<double>(request.width) - there->x,
                                static_cast<double>(request.height) - there->y});
        }
    }
    CHECK(closest >= margin);
    // Not much more than that either.
    CHECK(closest < margin + 3.0);
}

/// The names of the parameters of a URL's query.
std::set<std::string> query_names(const std::string& url) {
    std::set<std::string> names;
    std::size_t at = url.find('?');
    while (at != std::string::npos) {
        const std::size_t equals = url.find('=', at + 1);
        names.insert(url.substr(at + 1, equals - at - 1));
        at = url.find('&', equals);
    }
    return names;
}

CatalogueSettings online(const std::filesystem::path& cache,
                         std::shared_ptr<starbench::HttpTransport> transport) {
    CatalogueSettings settings;
    settings.cache_folder = cache;
    settings.transport = std::move(transport);
    return settings;
}

/// A request for a field of 5 x 3.5 degrees at 18 arcseconds around Orion's belt.
SurveyCutoutRequest orion_request() {
    const auto solution =
        WorldCoordinates::from_pointing({83.8, -1.0}, 1000, 700, 18.0, 20.0, false);
    return starbench::survey_cutout_request(halpha(), solution, 1000, 700);
}

/// The sky of the plain test sky around the centre at a resolution of 1 degree: three broad
/// Gaussians.
double coarse_sky(const SkyPosition& at) {
    const auto blob = [&](const SkyPosition& where, double peak, double sigma) {
        const double distance = starbench::angular_distance(at, where);
        return peak * std::exp(-0.5 * distance * distance / (sigma * sigma));
    };
    return 2.0 + blob({83.0, -1.5}, 8.0, 1.2) + blob({85.0, 0.0}, 4.0, 0.9) +
           blob({84.0, -2.5}, 3.0, 1.5);
}

} // namespace

TEST_CASE("A survey cutout follows the grid rule and the image's orientation and parity",
          "[survey]") {
    const auto& survey = halpha();
    // The pixel: half the finest resolution, and no finer than 1024 along the longer side.
    CHECK(starbench::survey_pixel_scale(survey, 2.0) == 180.0);
    CHECK(starbench::survey_pixel_scale(survey, 51.0) == 180.0);
    CHECK(starbench::survey_pixel_scale(survey, 100.0) == 100.0 * 3600.0 / 1024.0);

    SECTION("a plain field") {
        const auto solution =
            WorldCoordinates::from_pointing({83.8, 22.0}, 1000, 700, 20.0, 0.0, false);
        const auto request = starbench::survey_cutout_request(survey, solution, 1000, 700);
        // 1000 x 20 / 180 = 111.1 pixels, 700 x 20 / 180 = 77.8, with 2 to spare on each side.
        CHECK(request.width == 116);
        CHECK(request.height == 82);
        CHECK(request.survey == "halpha_survey");
        check_holds(request, solution, 1000, 700, 2.0);
    }
    SECTION("turned and mirrored") {
        const auto solution =
            WorldCoordinates::from_pointing({210.0, -40.0}, 1200, 800, 15.0, 37.0, true);
        const auto request = starbench::survey_cutout_request(survey, solution, 1200, 800);
        CHECK(request.grid.mirrored());
        check_holds(request, solution, 1200, 800, 2.0);
    }
    SECTION("across RA 0") {
        const auto solution =
            WorldCoordinates::from_pointing({0.2, 30.0}, 1000, 1000, 20.0, -15.0, false);
        const auto request = starbench::survey_cutout_request(survey, solution, 1000, 1000);
        check_holds(request, solution, 1000, 1000, 2.0);
        // The URL gives the centre between 0 and 360 degrees.
        const auto west =
            WorldCoordinates::from_pointing({-0.2, 30.0}, 1000, 1000, 20.0, -15.0, false);
        const auto other = starbench::survey_cutout_request(survey, west, 1000, 1000);
        const auto grid = starbench::test::hips2fits_grid(
            starbench::survey_cutout_url(survey, other, "alasky.cds.unistra.fr"));
        REQUIRE(grid);
        CHECK_THAT(grid->grid.reference.ra, WithinAbs(359.8, 1e-9));
    }
    SECTION("around a pole") {
        const auto solution =
            WorldCoordinates::from_pointing({40.0, 89.0}, 900, 600, 24.0, 70.0, false);
        const auto request = starbench::survey_cutout_request(survey, solution, 900, 600);
        check_holds(request, solution, 900, 600, 2.0);
        const auto south =
            WorldCoordinates::from_pointing({300.0, -88.5}, 900, 600, 24.0, -10.0, true);
        check_holds(starbench::survey_cutout_request(survey, south, 900, 600), south, 900, 600,
                    2.0);
    }
    SECTION("a field too wide for one cutout") {
        const auto solution =
            WorldCoordinates::from_pointing({83.8, 22.0}, 1000, 1000, 3000.0, 0.0, false);
        CHECK_THROWS_AS(starbench::survey_cutout_request(survey, solution, 1000, 1000),
                        std::invalid_argument);
        CHECK_THROWS_AS(starbench::survey_cutout_request(survey, WorldCoordinates{}, 10, 10),
                        std::invalid_argument);
    }
}

TEST_CASE("A survey request sends the field's grid and nothing else", "[survey]") {
    const auto& survey = halpha();
    const SurveyCutoutRequest request = orion_request();
    const std::string url = starbench::survey_cutout_url(survey, request, "alasky.cds.unistra.fr");
    CHECK(url.starts_with("https://alasky.cds.unistra.fr/hips-image-services/hips2fits?"
                          "hips=CDS%2FP%2FFinkbeiner&width="));
    CHECK(query_names(url) == std::set<std::string>{"hips", "width", "height", "format", "wcs"});
    CHECK_THAT(url, ContainsSubstring("&format=fits&"));
    // The service reads the grid back exactly: centre, reference pixel and matrix.
    const auto grid = starbench::test::hips2fits_grid(url);
    REQUIRE(grid);
    CHECK(grid->hips == "CDS/P/Finkbeiner");
    CHECK(grid->width == request.width);
    CHECK(grid->height == request.height);
    CHECK(grid->grid.reference == request.grid.reference);
    CHECK(grid->grid.reference_pixel == request.grid.reference_pixel);
    CHECK(grid->grid.matrix == request.grid.matrix);
    // The same query for each host; the cache file is named after it.
    CHECK(starbench::survey_cutout_url(survey, request, "alaskybis.cds.unistra.fr")
              .ends_with(starbench::survey_cutout_query(survey, request)));
    const auto file = starbench::survey_cache_file("cache", request);
    CHECK(file.parent_path() == std::filesystem::path("cache") / "surveys");
    CHECK(file.filename().string().starts_with("CDS_P_Finkbeiner-"));
    CHECK(file.filename().string().size() == std::string("CDS_P_Finkbeiner-").size() + 16 + 5);
}

TEST_CASE("A survey cutout is read from the service's FITS file", "[survey]") {
    const SurveyCutoutRequest request = orion_request();
    const auto grid = starbench::test::hips2fits_grid(
        starbench::survey_cutout_url(halpha(), request, "alasky.cds.unistra.fr"));
    REQUIRE(grid);
    const auto sky = [](const SkyPosition& at) {
        return at.dec > 0.5 ? std::numeric_limits<double>::quiet_NaN() : at.ra + 10.0 * at.dec;
    };
    const std::string bytes = starbench::test::survey_fits(*grid, sky);
    const starbench::Image image = starbench::read_survey_cutout(bytes, request);
    REQUIRE(image.width() == request.width);
    REQUIRE(image.height() == request.height);
    REQUIRE(image.channels() == 1);
    // Rows in the order of the grid's y, NaN where the map has no value.
    for (const auto& [x, y] : {std::pair<std::size_t, std::size_t>{0, 0},
                               {17, 3},
                               {request.width - 1, request.height - 1},
                               {request.width / 2, 40}}) {
        const double expected = sky(request.grid.pixel_to_sky(
            {static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5}));
        const auto value = static_cast<double>(image.at(x, y));
        if (std::isnan(expected)) {
            CHECK(std::isnan(value));
        } else {
            CHECK(value == static_cast<double>(static_cast<float>(expected)));
        }
    }
    const auto solution = starbench::read_world_coordinates(image.metadata()).solution;
    REQUIRE(solution);
    CHECK(starbench::angular_distance(solution->reference, request.grid.reference) < 1e-12);

    // Another grid, another size and a short file are refused.
    auto shifted = *grid;
    shifted.grid.reference.dec += 0.01;
    CHECK_THROWS_WITH(
        starbench::read_survey_cutout(starbench::test::survey_fits(shifted, sky), request),
        ContainsSubstring("another grid than the one asked for"));
    auto smaller = *grid;
    smaller.width -= 2;
    CHECK_THROWS_WITH(
        starbench::read_survey_cutout(starbench::test::survey_fits(smaller, sky), request),
        ContainsSubstring("not hold an image of the size asked for"));
    CHECK_THROWS_WITH(starbench::read_survey_cutout(bytes.substr(0, 2880 * 2), request),
                      ContainsSubstring("ended within the samples"));
    CHECK_THROWS_WITH(starbench::read_survey_cutout("{\"title\": \"Unknown HiPS\"}", request),
                      ContainsSubstring("not a FITS file"));
}

TEST_CASE("A survey cutout is asked for once and then taken from the cache", "[survey]") {
    const auto cache = starbench::test::fresh_directory("survey_cache");
    const auto fake = std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky);
    const SurveyCutoutRequest request = orion_request();
    std::vector<std::string> said;
    starbench::QueryControl control;
    control.progress = [&said](std::string_view text) { said.emplace_back(text); };

    const auto catalogue = starbench::open_star_catalogue(online(cache, fake));
    const starbench::SurveyCutout first = catalogue->survey_cutout(request, control);
    CHECK_FALSE(first.from_cache);
    CHECK(first.host == "alasky.cds.unistra.fr");
    CHECK(fake->urls().size() == 1);
    REQUIRE(said.size() == 2);
    // What is sent, said before it is sent.
    CHECK(said[0].starts_with("Asking hips2fits at the CDS (alasky.cds.unistra.fr) for the "
                              "H-alpha all-sky map of Finkbeiner (2003) (CDS/P/Finkbeiner): sent "
                              "are the centre of the field, RA 83.8°, Dec -1°, its size, "));
    CHECK_THAT(said[0], ContainsSubstring("and its orientation, with the name and version of "
                                          "Starbench."));
    CHECK_THAT(said[1], ContainsSubstring("kB, kept in the cache."));
    CHECK(std::filesystem::exists(starbench::survey_cache_file(cache, request)));
    // The unit is stated.
    const auto unit = std::find_if(
        first.image.metadata().keywords.begin(), first.image.metadata().keywords.end(),
        [](const starbench::HeaderKeyword& keyword) { return keyword.name == "BUNIT"; });
    REQUIRE(unit != first.image.metadata().keywords.end());
    CHECK(std::get<std::string>(unit->value) == "rayleighs");

    // The second time nothing is asked, also offline.
    said.clear();
    CatalogueSettings offline;
    offline.cache_folder = cache;
    const auto again = starbench::open_star_catalogue(offline)->survey_cutout(request, control);
    CHECK(again.from_cache);
    CHECK(fake->urls().size() == 1);
    REQUIRE(said.size() == 1);
    CHECK(said[0] == "Took the H-alpha all-sky map of Finkbeiner (2003) for this field from the "
                     "cache; nothing was sent.");
    CHECK(starbench::test::identical(again.image, first.image));

    // A damaged file is asked for again.
    starbench::test::write_file(starbench::survey_cache_file(cache, request), "SIMPLE");
    const auto fetched = catalogue->survey_cutout(request);
    CHECK_FALSE(fetched.from_cache);
    CHECK(fake->urls().size() == 2);
}

TEST_CASE("A survey cutout is refused offline and when the service fails", "[survey]") {
    const auto cache = starbench::test::fresh_directory("survey_refusals");
    const SurveyCutoutRequest request = orion_request();

    SECTION("offline, with nothing in the cache") {
        CatalogueSettings offline;
        offline.cache_folder = cache;
        CHECK_THROWS_WITH(
            starbench::open_star_catalogue(offline)->survey_cutout(request),
            "The H-alpha all-sky map of Finkbeiner (2003) for the field around RA 83.8°, Dec -1° "
            "is not in the cache, and online queries are off. Allow them (in the program in "
            "Edit > Settings > Star Catalogue, on the command line without --offline, in Python "
            "with online=True), or choose an image as the reference.");
    }
    SECTION("the user does not allow the query") {
        auto settings =
            online(cache, std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky));
        std::optional<starbench::OnlineQueryNotice> asked;
        settings.permit_online = [&asked](const starbench::OnlineQueryNotice& notice) {
            asked = notice;
            return false;
        };
        CHECK_THROWS_WITH(starbench::open_star_catalogue(settings)->survey_cutout(request),
                          ContainsSubstring("is not in the cache, and the online query was not "
                                            "allowed."));
        REQUIRE(asked);
        CHECK(asked->survey == "the H-alpha all-sky map of Finkbeiner (2003)");
        CHECK(asked->host == "alasky.cds.unistra.fr");
        CHECK(asked->hosts ==
              std::vector<std::string>{"alasky.cds.unistra.fr", "alaskybis.cds.unistra.fr"});
        CHECK(asked->centre == request.grid.reference);
        CHECK_THAT(asked->width, WithinAbs(request.grid.pixel_scale() / 3600.0 *
                                               static_cast<double>(request.width),
                                           1e-9));
    }
    SECTION("the first host fails, its mirror answers") {
        const auto fake = std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky,
                                                       FakeSurvey::Mode::first_host_down);
        const auto cutout =
            starbench::open_star_catalogue(online(cache, fake))->survey_cutout(request);
        CHECK(cutout.host == "alaskybis.cds.unistra.fr");
        REQUIRE(fake->urls().size() == 2);
        CHECK(fake->urls()[1].starts_with("https://alaskybis.cds.unistra.fr/"));
    }
    SECTION("both hosts fail") {
        const auto fake = std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky,
                                                       FakeSurvey::Mode::both_down);
        CHECK_THROWS_AS(starbench::open_star_catalogue(online(cache, fake))->survey_cutout(request),
                        starbench::CatalogueServiceError);
        CHECK_THROWS_WITH(
            starbench::open_star_catalogue(online(cache, fake))->survey_cutout(request),
            ContainsSubstring("Hips2fits at the CDS could not give the H-alpha all-sky map of "
                              "Finkbeiner (2003) for the field around RA 83.8°, Dec -1° "
                              "(alasky.cds.unistra.fr: HTTP 503"));
        CHECK_FALSE(std::filesystem::exists(starbench::survey_cache_file(cache, request)));
    }
    SECTION("the service refuses the request") {
        const auto fake = std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky,
                                                       FakeSurvey::Mode::refuse);
        CHECK_THROWS_WITH(
            starbench::open_star_catalogue(online(cache, fake))->survey_cutout(request),
            "Hips2fits at the CDS (alasky.cds.unistra.fr) refused the request for "
            "the H-alpha all-sky map of Finkbeiner (2003) (HTTP 400): Bad request: "
            "The request was refused.");
        // The mirror is not asked: it would refuse the same.
        CHECK(fake->urls().size() == 1);
    }
}

TEST_CASE("A survey request stops when it is cancelled", "[survey]") {
    const auto cache = starbench::test::fresh_directory("survey_cancel");
    const SurveyCutoutRequest request = orion_request();
    std::atomic<bool> flag{false};
    starbench::QueryControl control;
    control.cancel = &flag;
    const auto fake =
        std::make_shared<FakeSurvey>(starbench::test::plain_survey_sky, FakeSurvey::Mode::cancel);
    fake->cancel(&flag);
    const auto catalogue = starbench::open_star_catalogue(online(cache, fake));
    // While the request runs: the mirror is not asked then.
    CHECK_THROWS_AS(catalogue->survey_cutout(request, control), starbench::CatalogueCancelled);
    CHECK(fake->urls().size() == 1);
    // Before it: nothing is asked.
    CHECK_THROWS_AS(catalogue->survey_cutout(request, control), starbench::CatalogueCancelled);
    CHECK(fake->urls().size() == 1);
}

TEST_CASE("A survey cutout tells how finely the survey resolves the field", "[survey]") {
    const auto& survey = halpha();
    // North up, so that a meridian east of the centre stays in the eastern half.
    const auto solution =
        WorldCoordinates::from_pointing({83.8, -1.0}, 1000, 700, 18.0, 0.0, false);
    const SurveyCutoutRequest request =
        starbench::survey_cutout_request(survey, solution, 1000, 700);
    const auto grid = starbench::test::hips2fits_grid(
        starbench::survey_cutout_url(survey, request, "alasky.cds.unistra.fr"));
    REQUIRE(grid);
    const auto clumps = [](const SkyPosition& at) {
        return starbench::test::plain_survey_sky({at.ra, at.dec + 23.0});
    };
    const auto cutout = [&](const starbench::test::SurveySky& sky) {
        return starbench::read_survey_cutout(starbench::test::survey_fits(*grid, sky), request);
    };
    const double pixel = request.grid.pixel_scale();
    REQUIRE(pixel == 180.0);
    // Clumps of a few arcminutes at 6': the finest resolution everywhere.
    const starbench::Image fine = cutout(clumps);
    CHECK(starbench::survey_resolution(fine, survey, pixel) == starbench::SurveyResolution::finest);
    // Smooth over degrees: the coarsest.
    const starbench::Image coarse = cutout(coarse_sky);
    CHECK(starbench::survey_resolution(coarse, survey, pixel) ==
          starbench::SurveyResolution::coarsest);
    // Clumps east of the centre only: mixed.
    const starbench::Image mixed = cutout([&](const SkyPosition& at) {
        return at.ra > request.grid.reference.ra + 0.3 ? coarse_sky(at) + clumps(at) - 3.0
                                                       : coarse_sky(at);
    });
    CHECK(starbench::survey_resolution(mixed, survey, pixel) == starbench::SurveyResolution::mixed);
    // Pixels coarser than half the finest resolution do not tell.
    CHECK(starbench::survey_resolution(fine, survey, 400.0) ==
          starbench::SurveyResolution::unknown);
}

TEST_CASE("A survey's resolution is written as a beam and read back", "[survey]") {
    starbench::ImageMetadata metadata;
    CHECK_FALSE(starbench::read_beam(metadata));
    starbench::write_beam(metadata, 360.0);
    starbench::write_beam(metadata, 3600.0);
    CHECK(std::count_if(
              metadata.keywords.begin(), metadata.keywords.end(),
              [](const starbench::HeaderKeyword& keyword) { return keyword.name == "BMAJ"; }) == 1);
    REQUIRE(starbench::read_beam(metadata));
    CHECK_THAT(*starbench::read_beam(metadata), WithinAbs(3600.0, 1e-9));
    metadata.keywords = {{"BMAJ", 0.2, ""}, {"BMIN", 0.05, ""}};
    CHECK_THAT(*starbench::read_beam(metadata), WithinAbs(0.1 * 3600.0, 1e-9));
    metadata.keywords = {{"BMAJ", -1.0, ""}};
    CHECK_FALSE(starbench::read_beam(metadata));
}

TEST_CASE("A survey's credits name the data and the service", "[survey]") {
    const auto credits = starbench::survey_credits(halpha(), "survey reference");
    REQUIRE(credits.size() == 2);
    for (const auto& credit : credits) {
        CHECK(credit.kind == starbench::CreditKind::data);
        CHECK(credit.part == "survey reference");
    }
    CHECK_THAT(credits[0].author, ContainsSubstring("Finkbeiner"));
    CHECK_THAT(credits[0].author, ContainsSubstring("VTSS, SHASSA and WHAM"));
    CHECK(credits[1].licence == "ODbL-1.0");
    CHECK(credits[1].address == "https://doi.org/10.26093/cds/aladin/3a4t-avb");
}
