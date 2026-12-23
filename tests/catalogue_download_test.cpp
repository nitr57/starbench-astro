// SPDX-License-Identifier: GPL-3.0-or-later

// Downloading the star catalogue (plan_catalogue_download and download_catalogue of
// starbench/star_catalogue.h) against the fake archive (catalogue_test_support.h): the plan's
// figures before anything is sent, a download that is cancelled or fails half-way and is started
// again, tiles stored further down that are kept, the cache's limit that never touches what was
// downloaded, the pauses between requests (a wait of the test's that only records them, with a
// clock that moves by them alone), the stop after repeated faults of the archive's service,
// spectra for a region and their refusal for the whole sky, and the plate solver and the colour
// calibration without a network inside and outside the downloaded region. Nothing waits for real.

#include "catalogue_test_support.h"
#include "plate_test_support.h"
#include "test_support.h"

#include "catalogue/healpix.h"
#include "catalogue/service_chain.h"
#include "catalogue/sky_density.h"

#include <starbench/catalogue_colour_calibration.h>
#include <starbench/plate_solver.h>
#include <starbench/star_catalogue.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CatalogueCancelled;
using starbench::CatalogueDownloadControl;
using starbench::CatalogueDownloadPlan;
using starbench::CatalogueDownloadRequest;
using starbench::CatalogueError;
using starbench::CatalogueSource;
using starbench::ConeQuery;
using starbench::SkyPosition;
using starbench::test::FakeArchive;

namespace detail = starbench::detail;

namespace {

constexpr SkyPosition field_centre{83.8, -5.4};
/// Near the galactic centre, where the sky is densest: down to G = 16 a request covers a few sky
/// tiles only, so that a region of a few degrees takes many requests.
constexpr SkyPosition dense_centre{266.4, -28.9};

/// Stars all over the sky, and dense patches around the fields the tests download.
std::shared_ptr<FakeArchive> archive() {
    static const std::vector<CatalogueSource> sky = [] {
        auto all = starbench::test::random_sky(3000, 31);
        const auto patch = starbench::test::random_cone(field_centre, 2.5, 4000, 32, 1'000'000);
        all.insert(all.end(), patch.begin(), patch.end());
        const auto dense = starbench::test::random_cone(dense_centre, 4.5, 3000, 33, 2'000'000);
        all.insert(all.end(), dense.begin(), dense.end());
        return all;
    }();
    return std::make_shared<FakeArchive>(sky);
}

CatalogueDownloadRequest region(double limit, double radius, SkyPosition centre = field_centre) {
    CatalogueDownloadRequest request;
    request.centre = centre;
    request.radius = radius;
    request.magnitude_limit = limit;
    return request;
}

/// A region near the galactic centre down to G = 16: many requests of a few tiles each.
CatalogueDownloadRequest dense_region(double radius) { return region(16.0, radius, dense_centre); }

/// The text of a failure that says what the requests before it kept.
std::string kept_tiles_text(std::size_t tiles) {
    return "(" + std::to_string(tiles) + (tiles == 1 ? " sky tile" : " sky tiles") +
           ") is kept in the local catalogue";
}

CatalogueDownloadRequest whole_sky(double limit) {
    CatalogueDownloadRequest request;
    request.whole_sky = true;
    request.magnitude_limit = limit;
    return request;
}

ConeQuery cone(const SkyPosition& centre, double radius, double limit) {
    ConeQuery query;
    query.centre = centre;
    query.radius = radius;
    query.magnitude_limit = limit;
    return query;
}

/// The tiles of a region as the download chooses them.
std::vector<std::int64_t> region_tiles(const CatalogueDownloadRequest& request) {
    return detail::healpix_cone(6, request.centre, request.radius + 2.0 / 60.0);
}

/// Waits that are only recorded, and a clock that moves by them alone.
struct Waits {
    std::vector<std::chrono::milliseconds> pauses;
    std::chrono::steady_clock::time_point time{};
    std::function<void(std::chrono::milliseconds)> on_pause;

    Waits() = default;
    Waits(const Waits&) = delete;
    Waits& operator=(const Waits&) = delete;
    Waits(Waits&&) = delete;
    Waits& operator=(Waits&&) = delete;
    ~Waits() = default;

    [[nodiscard]] CatalogueDownloadControl control() {
        CatalogueDownloadControl control;
        control.wait = [this](std::chrono::milliseconds pause) {
            pauses.push_back(pause);
            time += pause;
            if (on_pause) {
                on_pause(pause);
            }
        };
        control.clock = [this] { return time; };
        return control;
    }
};

/// The message of the std::invalid_argument that work throws; empty if it throws none.
std::string failure_of(const std::function<void()>& work) {
    try {
        work();
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return {};
}

std::vector<std::int64_t> ids_of(const starbench::ConeResult& result) {
    std::vector<std::int64_t> ids;
    for (const auto& star : result.stars) {
        ids.push_back(star.source.source_id);
    }
    return ids;
}

} // namespace

TEST_CASE("A download plan says what it takes before anything is sent", "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_plan");

    SECTION("the whole sky") {
        // 49152 tiles of order 6, grouped in their order into requests that are expected, by
        // the model of the sky's density, to bring at most four fifths of the archive's limit of
        // 50000 rows each. The table in docs/user/star-catalogue.md, which
        // docs/procedures/star_catalogue.md repeats, has those for 10, 12, 14 and 16.
        constexpr std::array<std::pair<double, std::size_t>, 7> requests{
            {{6.0, 1}, {8.0, 2}, {10.0, 9}, {12.0, 63}, {14.0, 356}, {15.0, 759}, {16.0, 1635}}};
        for (const auto& [limit, expected] : requests) {
            CAPTURE(limit);
            const CatalogueDownloadPlan plan =
                starbench::plan_catalogue_download(folder, whole_sky(limit));
            CHECK(plan.tiles == 49152);
            CHECK(plan.stored_tiles == 0);
            CHECK(plan.cached_tiles == 0);
            CHECK(plan.missing_tiles == 49152);
            CHECK(plan.requests == expected);
            // At least the stars over four fifths of the row limit.
            const double stars = detail::estimated_sky_sources(limit);
            CHECK(static_cast<double>(plan.requests) >= stars / 40000.0);
            CHECK(plan.missing_stars == Catch::Approx(stars).epsilon(1e-3));
            CHECK(plan.region_stars == plan.missing_stars);
            CHECK(plan.missing_bytes == static_cast<std::uint64_t>(std::llround(
                                            64.0 * 49152.0 + 52.0 * plan.missing_stars)));
            CHECK(plan.pause_seconds == static_cast<double>(expected - 1));
            CHECK(plan.spectra == 0);
            CHECK(plan.folder_bytes == 0);
        }
        // The figures those two pages give.
        const auto at = [&](double limit) {
            return starbench::plan_catalogue_download(folder, whole_sky(limit));
        };
        CHECK(std::llround(at(10.0).missing_stars / 1e3) == 355);
        CHECK(std::llround(static_cast<double>(at(10.0).missing_bytes) / 1e6) == 22);
        CHECK(std::llround(at(12.0).missing_stars / 1e5) == 25);
        CHECK(std::llround(static_cast<double>(at(12.0).missing_bytes) / 1e6) == 134);
        CHECK(std::llround(at(14.0).missing_stars / 1e5) == 141);
        CHECK(std::llround(static_cast<double>(at(14.0).missing_bytes) / 1e6) == 738);
        CHECK(std::llround(at(16.0).missing_stars / 1e6) == 63);
        // Fainter, the download would be much larger, and tiles of the Milky Way hold more than
        // one request returns.
        CHECK_THROWS_AS(at(16.5), std::invalid_argument);
        CHECK_THROWS_AS(at(-3.0), std::invalid_argument);
    }

    SECTION("a region of 3 degrees down to G = 15 with spectra, as docs/user/star-catalogue.md "
            "gives it") {
        CatalogueDownloadRequest request = region(15.0, 3.0);
        request.spectra = true;
        const CatalogueDownloadPlan plan = starbench::plan_catalogue_download(folder, request);
        CHECK(plan.tiles == 54);
        CHECK(plan.requests == 1);
        CHECK(std::llround(plan.region_stars / 1e3) == 27);
        CHECK(plan.spectra == 20000);
        CHECK(plan.spectra_through == Catch::Approx(14.6));
        CHECK(plan.spectrum_requests == 400);
        CHECK(plan.pause_seconds == 400.0);
        // Near the galactic centre the same region is about six times as dense.
        request.centre = dense_centre;
        const CatalogueDownloadPlan dense = starbench::plan_catalogue_download(folder, request);
        CHECK(dense.requests == 5);
        CHECK(std::llround(dense.region_stars / 1e4) == 17);
    }

    SECTION("a region, with what the folder and the cache hold") {
        const auto fake = archive();
        const CatalogueDownloadRequest request = region(14.0, 1.5);
        const auto tiles = region_tiles(request);
        const CatalogueDownloadPlan plan = starbench::plan_catalogue_download(folder, request);
        CHECK(plan.tiles == tiles.size());
        CHECK(plan.missing_tiles == tiles.size());
        CHECK(plan.requests == 1);
        double stars = 0.0;
        for (const std::int64_t tile : tiles) {
            stars += detail::estimated_sky_sources(14.0) / 49152.0 *
                     detail::relative_sky_density(detail::healpix_centre(6, tile), 14.0);
        }
        CHECK(plan.region_stars == Catch::Approx(stars));
        CHECK(fake->requests() == 0);

        Waits waits;
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        // As planned: no request of this sky reaches the row limit.
        CHECK(fake->tile_requests() == plan.requests);
        CHECK(report.requests == plan.requests);
        CHECK(report.fetched_tiles == tiles.size());
        CHECK(report.complete_through == 14.0);
        CHECK(report.bytes > 0);

        // Near the galactic centre, many requests of a few tiles each, as planned.
        const auto dense_folder = starbench::test::fresh_directory("download_plan_dense");
        const CatalogueDownloadPlan dense_plan =
            starbench::plan_catalogue_download(dense_folder, dense_region(3.0));
        CHECK(dense_plan.requests > 8);
        CHECK(dense_plan.requests < dense_plan.tiles);
        fake->reset_counts();
        const auto dense = starbench::download_catalogue(dense_folder, dense_region(3.0), *fake, {},
                                                         waits.control());
        CHECK(fake->tile_requests() == dense_plan.requests);
        CHECK(dense.fetched_tiles == dense_plan.tiles);

        const CatalogueDownloadPlan after = starbench::plan_catalogue_download(folder, request);
        CHECK(after.stored_tiles == tiles.size());
        CHECK(after.missing_tiles == 0);
        CHECK(after.requests == 0);
        CHECK(after.missing_bytes == 0);
        CHECK(after.pause_seconds == 0.0);
        CHECK(after.folder_bytes == starbench::catalogue_size(folder));

        // A wider region lacks only the ring around the first.
        const CatalogueDownloadRequest wider = region(14.0, 2.5);
        const CatalogueDownloadPlan ring = starbench::plan_catalogue_download(folder, wider);
        CHECK(ring.stored_tiles == tiles.size());
        CHECK(ring.missing_tiles == region_tiles(wider).size() - tiles.size());

        // Tiles that the cache holds down to the limit are copied without a request.
        const auto cache = starbench::test::fresh_directory("download_plan_cache");
        starbench::CatalogueSettings settings;
        settings.cache_folder = cache;
        settings.transport = fake;
        (void)starbench::open_star_catalogue(settings)->query(cone({86.0, -5.4}, 0.5, 15.0));
        const CatalogueDownloadPlan cached =
            starbench::plan_catalogue_download(folder, wider, cache);
        CHECK(cached.cached_tiles > 0);
        CHECK(cached.cached_tiles + cached.missing_tiles == ring.missing_tiles);
        CHECK(cached.requests <= ring.requests);
    }
}

TEST_CASE("A cancelled download resumes with only what is missing", "[catalogue][download]") {
    const CatalogueDownloadRequest request = dense_region(3.0);
    const auto reference = starbench::test::fresh_directory("download_uninterrupted");
    const auto reference_archive = archive();
    Waits reference_waits;
    (void)starbench::download_catalogue(reference, request, *reference_archive, {},
                                        reference_waits.control());
    const std::size_t total = reference_archive->requests();
    REQUIRE(total == starbench::plan_catalogue_download(
                         starbench::test::fresh_directory("download_uninterrupted_plan"), request)
                         .requests);
    REQUIRE(total >= 8);

    const auto folder = starbench::test::fresh_directory("download_cancelled");
    const auto fake = archive();
    std::atomic<bool> cancel{false};
    Waits waits;
    CatalogueDownloadControl control = waits.control();
    control.cancel = &cancel;
    // Cancelled during the pause after the fifth answer.
    waits.on_pause = [&](std::chrono::milliseconds) {
        if (waits.pauses.size() == 5) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::download_catalogue(folder, request, *fake, {}, control),
                    CatalogueCancelled);
    CHECK(fake->requests() == 5);
    const auto first_ranges = fake->ranges();
    const std::size_t stored = fake->requested_tiles().size();
    CHECK(stored > 5);
    CHECK(starbench::describe_catalogue(folder).tiles == stored);

    // The plan finds what is missing ...
    const CatalogueDownloadPlan plan = starbench::plan_catalogue_download(folder, request);
    CHECK(plan.stored_tiles == stored);
    CHECK(plan.requests == total - 5);

    // ... and the download, started again, asks only for that.
    fake->reset_counts();
    cancel = false;
    waits.on_pause = {};
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, control);
    CHECK(fake->requests() == total - 5);
    CHECK(report.stored_tiles == stored);
    CHECK(report.fetched_tiles == region_tiles(request).size() - stored);
    for (const auto& range : fake->ranges()) {
        CHECK(std::find(first_ranges.begin(), first_ranges.end(), range) == first_ranges.end());
    }
    // It ends where a download without a break ends.
    const auto resumed = starbench::describe_catalogue(folder);
    const auto whole = starbench::describe_catalogue(reference);
    CHECK(resumed.tile_indices == whole.tile_indices);
    CHECK(resumed.sources == whole.sources);
    CHECK(resumed.bytes == whole.bytes);
    const ConeQuery query = cone(dense_centre, 3.0, 16.0);
    REQUIRE_FALSE(starbench::test::expected_ids(fake->sky(), query).empty());
    CHECK(ids_of(starbench::open_local_catalogue(folder)->query(query)) ==
          starbench::test::expected_ids(fake->sky(), query));
}

TEST_CASE("A download that fails half-way keeps what it stored", "[catalogue][download]") {
    const CatalogueDownloadRequest request = dense_region(3.0);
    const auto folder = starbench::test::fresh_directory("download_failed");
    const std::size_t total = starbench::plan_catalogue_download(folder, request).requests;
    const auto fake = archive();
    fake->set_mode_from(4, FakeArchive::Mode::unreachable);
    Waits waits;
    std::string failure;
    try {
        (void)starbench::download_catalogue(folder, request, *fake, {}, waits.control());
    } catch (const CatalogueError& error) {
        failure = error.what();
    }
    // The requests before the failure, whose tiles are kept.
    const std::size_t kept = fake->requested_tiles().size();
    CHECK_THAT(failure, ContainsSubstring("The request 4 of " + std::to_string(total)) &&
                            ContainsSubstring("no online service could answer") &&
                            ContainsSubstring("cannot reach gea.esac.esa.int") &&
                            ContainsSubstring("cannot reach vizier.cds.unistra.fr") &&
                            ContainsSubstring(kept_tiles_text(kept)) &&
                            ContainsSubstring("the download, started again, asks only for the "
                                              "rest"));
    // No service could be reached, which is not a fault of a service: no second round.
    CHECK(fake->requests() == 3 + starbench::test::services_without_files());
    CHECK(starbench::describe_catalogue(folder).tiles == kept);

    fake->set_mode_from(0, FakeArchive::Mode::normal);
    fake->reset_counts();
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, waits.control());
    CHECK(fake->requests() == total - 3);
    CHECK(report.complete_through == 16.0);
}

TEST_CASE("A download splits a request whose answer reaches the row limit",
          "[catalogue][download]") {
    // An archive with a small row limit: the planned requests of the region bring more than it
    // returns, and their tiles are asked for again in smaller requests until each answer is
    // whole.
    const auto folder = starbench::test::fresh_directory("download_split");
    const auto fake = archive();
    fake->set_row_limit(120);
    Waits waits;
    const CatalogueDownloadRequest request = region(9.0, 3.0);
    const auto tiles = region_tiles(request);
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, waits.control());
    CHECK(report.fetched_tiles == tiles.size());
    CHECK(report.complete_through == 9.0);
    CHECK(report.requests > 2);
    CHECK(waits.pauses.size() == report.requests - 1);
    const ConeQuery query = cone(field_centre, 3.0, 9.0);
    CHECK(ids_of(starbench::open_local_catalogue(folder)->query(query)) ==
          starbench::test::expected_ids(fake->sky(), query));
}

TEST_CASE("A download asks for a tile in parts when it holds more stars than the row limit",
          "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_parts");
    const auto fake = archive();
    fake->set_row_limit(40);
    Waits waits;
    const CatalogueDownloadRequest request = region(16.0, 1.0);
    const auto tiles = region_tiles(request);
    const auto report = starbench::download_catalogue(folder, request, *fake, {}, waits.control());
    CHECK(report.fetched_tiles == tiles.size());
    CHECK(report.complete_through == 16.0);
    // More requests than tiles, each after its pause.
    CHECK(report.requests > 2 * tiles.size());
    CHECK(waits.pauses.size() == report.requests - 1);
    const ConeQuery query = cone(field_centre, 1.0, 16.0);
    CHECK(ids_of(starbench::open_local_catalogue(folder)->query(query)) ==
          starbench::test::expected_ids(fake->sky(), query));
}

TEST_CASE("The cache's limit never deletes what was downloaded", "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_kept");
    const auto fake = archive();
    Waits waits;
    (void)starbench::download_catalogue(folder, region(14.0, 1.0), *fake, {}, waits.control());
    const auto before = starbench::describe_catalogue(folder);
    REQUIRE(before.tiles > 0);

    // Queries elsewhere fill a cache whose budget is a byte: the cache is trimmed, the
    // downloaded catalogue is not touched.
    const auto cache = starbench::test::fresh_directory("download_kept_cache");
    starbench::CatalogueSettings settings;
    settings.local_folder = folder;
    settings.cache_folder = cache;
    settings.cache_budget = 1;
    settings.transport = fake;
    for (const SkyPosition centre : {SkyPosition{200.0, 40.0}, SkyPosition{300.0, -40.0},
                                     SkyPosition{83.8, -5.4}, SkyPosition{20.0, 10.0}}) {
        (void)starbench::open_star_catalogue(settings)->query(cone(centre, 1.0, 12.0));
    }
    const auto cached = starbench::describe_catalogue(cache);
    CHECK(cached.tiles < before.tiles * 3);
    const auto after = starbench::describe_catalogue(folder);
    CHECK(after.tile_indices == before.tile_indices);
    CHECK(after.bytes == before.bytes);

    // A cache in the folder of the downloaded catalogue keeps everything.
    settings.cache_folder = folder;
    for (const SkyPosition centre : {SkyPosition{200.0, 40.0}, SkyPosition{300.0, -40.0}}) {
        (void)starbench::open_star_catalogue(settings)->query(cone(centre, 1.0, 12.0));
    }
    const auto grown = starbench::describe_catalogue(folder);
    CHECK(grown.tiles > before.tiles);
    for (const std::int64_t index : before.tile_indices) {
        CHECK(std::binary_search(grown.tile_indices.begin(), grown.tile_indices.end(), index));
    }
}

TEST_CASE("A download keeps tiles stored further down, and copies from the cache",
          "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_further");
    const auto fake = archive();
    Waits waits;
    const auto tiles = region_tiles(region(15.0, 1.0));
    (void)starbench::download_catalogue(folder, region(15.0, 1.0), *fake, {}, waits.control());
    fake->reset_counts();

    const CatalogueDownloadPlan plan =
        starbench::plan_catalogue_download(folder, region(12.0, 1.0));
    CHECK(plan.stored_tiles == tiles.size());
    CHECK(plan.requests == 0);
    const auto report =
        starbench::download_catalogue(folder, region(12.0, 1.0), *fake, {}, waits.control());
    CHECK(fake->requests() == 0);
    CHECK(report.stored_tiles == tiles.size());
    CHECK(report.fetched_tiles == 0);
    CHECK(report.complete_through == 15.0);
    CHECK(starbench::describe_catalogue(folder).faintest_common == 15.0);

    // Tiles stored less far are fetched again, down to the new limit.
    const CatalogueDownloadPlan deeper =
        starbench::plan_catalogue_download(folder, region(16.0, 1.0));
    CHECK(deeper.missing_tiles == tiles.size());
    (void)starbench::download_catalogue(folder, region(16.0, 1.0), *fake, {}, waits.control());
    CHECK(fake->requests() == deeper.requests);
    CHECK(fake->requested_tiles() == tiles);
    CHECK(starbench::describe_catalogue(folder).faintest_common == 16.0);

    // A region of which the cache holds part down to the limit: that part is copied.
    const auto elsewhere = starbench::test::fresh_directory("download_from_cache");
    const auto cache = starbench::test::fresh_directory("download_from_cache_cache");
    starbench::CatalogueSettings settings;
    settings.cache_folder = cache;
    settings.transport = fake;
    (void)starbench::open_star_catalogue(settings)->query(cone(field_centre, 0.5, 16.0));
    fake->reset_counts();
    const CatalogueDownloadPlan partly =
        starbench::plan_catalogue_download(elsewhere, region(16.0, 1.0), cache);
    const auto copied =
        starbench::download_catalogue(elsewhere, region(16.0, 1.0), *fake, cache, waits.control());
    CHECK(copied.copied_tiles > 0);
    CHECK(copied.copied_tiles == partly.cached_tiles);
    CHECK(copied.copied_tiles + copied.fetched_tiles == tiles.size());
    CHECK(fake->requests() == partly.requests);
    CHECK(fake->requested_tiles().size() == copied.fetched_tiles);
    const ConeQuery query = cone(field_centre, 1.0, 16.0);
    CHECK(ids_of(starbench::open_local_catalogue(elsewhere)->query(query)) ==
          starbench::test::expected_ids(fake->sky(), query));
}

TEST_CASE("A download pauses between its requests and tells the time", "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_pauses");
    const auto fake = archive();
    Waits waits;
    CatalogueDownloadControl control = waits.control();
    std::vector<starbench::CatalogueProgress> seen;
    control.figures = [&](const starbench::CatalogueProgress& figures) { seen.push_back(figures); };
    const auto report =
        starbench::download_catalogue(folder, dense_region(4.0), *fake, {}, control);
    REQUIRE(report.requests > 12);
    // A pause after every answer but the last; none before the first request.
    CHECK(waits.pauses.size() == report.requests - 1);
    for (const auto pause : waits.pauses) {
        CHECK(pause == starbench::catalogue_download_pause);
    }
    REQUIRE_FALSE(seen.empty());
    CHECK(seen.back().step == starbench::CatalogueProgress::Step::answered);
    CHECK(seen.back().elapsed == Catch::Approx(static_cast<double>(report.requests - 1)));
    CHECK(seen.back().tiles_fetched == report.fetched_tiles);
    bool estimated = false;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const auto& figures = seen[i];
        CAPTURE(i, figures.requests_sent, figures.elapsed);
        if (i > 0) {
            CHECK(figures.elapsed >= seen[i - 1].elapsed);
        }
        if (figures.step != starbench::CatalogueProgress::Step::stars) {
            CHECK_FALSE(figures.remaining);
            continue;
        }
        // Only once ten answers have shown how long a request takes.
        if (figures.requests_sent < 10) {
            CHECK_FALSE(figures.remaining);
        } else if (figures.requests_sent < figures.requests) {
            REQUIRE(figures.remaining);
            estimated = true;
            CHECK(*figures.remaining ==
                  Catch::Approx(figures.elapsed / static_cast<double>(figures.requests_sent) *
                                static_cast<double>(figures.requests - figures.requests_sent)));
        }
    }
    CHECK(estimated);
}

TEST_CASE("Repeated faults of the archive's service stop a download", "[catalogue][download]") {
    const CatalogueDownloadRequest request = dense_region(3.0);
    const std::size_t tiles = region_tiles(request).size();
    const auto folder = starbench::test::fresh_directory("download_faults");
    const std::size_t total = starbench::plan_catalogue_download(folder, request).requests;
    const auto fake = archive();
    Waits waits;
    using std::chrono::milliseconds;
    const milliseconds pause = starbench::catalogue_download_pause;
    const milliseconds error_pause = starbench::catalogue_download_error_pause;

    SECTION("three in a row") {
        fake->set_mode_from(3, FakeArchive::Mode::database_error);
        std::string failure;
        try {
            (void)starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        } catch (const CatalogueError& error) {
            failure = error.what();
        }
        const std::size_t kept = fake->requested_tiles().size();
        CHECK_THAT(failure,
                   ContainsSubstring("The request 3 of " + std::to_string(total)) &&
                       ContainsSubstring("could not answer 3 times in a row, so the download "
                                         "stops") &&
                       ContainsSubstring("Unable to create connection to database") &&
                       ContainsSubstring("try again later") &&
                       ContainsSubstring(kept_tiles_text(kept)));
        // Each time every service of the chain.
        CHECK(fake->requests() == 2 + 3 * starbench::test::services_without_files());
        CHECK(waits.pauses == std::vector<milliseconds>{pause, pause, error_pause, error_pause});
        CHECK(starbench::describe_catalogue(folder).tiles == kept);
    }
    SECTION("one, after which the archive answers again") {
        fake->set_mode_from(3, FakeArchive::Mode::database_error);
        waits.on_pause = [&](milliseconds waited) {
            if (waited == error_pause) {
                fake->set_mode_from(0, FakeArchive::Mode::normal);
            }
        };
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(report.service_errors == 1);
        CHECK(fake->requests() == total + starbench::test::services_without_files());
        CHECK(report.fetched_tiles == tiles);
        CHECK(std::count(waits.pauses.begin(), waits.pauses.end(), error_pause) == 1);
    }
    SECTION("no answer in time from the archive and the CDS") {
        // The mirror at CfA answers that request and the rest of the download, a tile per
        // request; the two are not asked again in this download.
        fake->time_out(3, 2);
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(report.service_errors == 0);
        CHECK(report.fetched_tiles == tiles);
        CHECK(fake->requests_to("gea.esac.esa.int") == 3);
        CHECK(fake->requests_to("vizier.cds.unistra.fr") == 1);
        CHECK(fake->requests_to("vizier.cfa.harvard.edu") > 0);
        CHECK(std::count(waits.pauses.begin(), waits.pauses.end(), error_pause) == 0);
    }
}

TEST_CASE("A download of a region fetches spectra; the whole sky has none",
          "[catalogue][download]") {
    const auto folder = starbench::test::fresh_directory("download_spectra");
    const auto fake = archive();
    Waits waits;
    CatalogueDownloadRequest request = region(16.0, 1.0);
    request.spectra = true;
    const auto tiles = region_tiles(request);
    // The stars of the region's tiles with a spectrum down to G = 15, brightest first.
    std::vector<const CatalogueSource*> with_spectrum;
    for (const CatalogueSource& source : fake->sky()) {
        if (source.has_spectrum && source.g <= 15.0F &&
            std::binary_search(tiles.begin(), tiles.end(),
                               detail::pixel_of_source_id(6, source.source_id))) {
            with_spectrum.push_back(&source);
        }
    }
    std::sort(with_spectrum.begin(), with_spectrum.end(), [](const auto* a, const auto* b) {
        return a->g != b->g ? a->g < b->g : a->source_id < b->source_id;
    });
    REQUIRE(with_spectrum.size() > 100);

    SECTION("all of them") {
        const CatalogueDownloadPlan plan = starbench::plan_catalogue_download(folder, request);
        CHECK(plan.spectra_estimated);
        CHECK(plan.spectra > 0);
        CHECK(plan.spectrum_requests == (plan.spectra + 49) / 50);
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(report.spectra == with_spectrum.size());
        CHECK(fake->spectrum_requests() == (with_spectrum.size() + 49) / 50);
        CHECK(starbench::describe_catalogue(folder).spectra == with_spectrum.size());
        // Exact, now that the tiles are there.
        const CatalogueDownloadPlan after = starbench::plan_catalogue_download(folder, request);
        CHECK_FALSE(after.spectra_estimated);
        CHECK(after.spectra == with_spectrum.size());
        CHECK(after.stored_spectra == with_spectrum.size());
        CHECK(after.missing_spectra == 0);
        CHECK(after.spectrum_requests == 0);
        // Offline, a query with spectra has them all.
        ConeQuery query = cone(field_centre, 1.0, 15.0);
        query.spectra = true;
        const auto result = starbench::open_local_catalogue(folder)->query(query);
        REQUIRE_FALSE(result.stars.empty());
        for (const auto& star : result.stars) {
            if (star.source.has_spectrum) {
                REQUIRE(star.spectrum);
                CHECK(*star.spectrum == starbench::test::fake_spectrum(star.source.source_id));
            }
        }
        fake->reset_counts();
        (void)starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(fake->requests() == 0);
    }
    SECTION("at most the brightest few") {
        request.most_spectra = 30;
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(report.spectra == 30);
        CHECK(fake->spectrum_requests() == 1);
        CHECK(starbench::describe_catalogue(folder).spectra == 30);
        const CatalogueDownloadPlan after = starbench::plan_catalogue_download(folder, request);
        CHECK(after.spectra == 30);
        CHECK(after.stored_spectra == 30);
        CHECK(after.spectra_through == static_cast<double>(with_spectrum[29]->g));
    }
    SECTION("not for the whole sky") {
        CatalogueDownloadRequest everything = whole_sky(12.0);
        everything.spectra = true;
        for (const std::string& refusal :
             {failure_of([&] { (void)starbench::plan_catalogue_download(folder, everything); }),
              failure_of(
                  [&] { (void)starbench::download_catalogue(folder, everything, *fake); })}) {
            CHECK_THAT(refusal, ContainsSubstring("spectra are downloaded for a region only") &&
                                    ContainsSubstring("about 2.5 million stars with a spectrum") &&
                                    ContainsSubstring("6.9 GB"));
        }
        CHECK(fake->requests() == 0);
    }
    SECTION("while the archive's spectra service fails") {
        // VizieR gives them.
        fake->set_spectrum_mode(FakeArchive::Mode::database_error);
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(report.spectra == with_spectrum.size());
        CHECK(fake->spectrum_requests() == 1);
        CHECK(fake->vizier_spectrum_requests() > 0);
        CHECK(starbench::describe_catalogue(folder).spectra == with_spectrum.size());
    }
    SECTION("while no service gives spectra") {
        for (const detail::CatalogueService& service : detail::catalogue_services()) {
            fake->set_host_spectrum_mode(std::string(service.host),
                                         FakeArchive::Mode::database_error);
        }
        CHECK_THROWS_WITH(
            starbench::download_catalogue(folder, request, *fake, {}, waits.control()),
            ContainsSubstring("for the sampled spectra of 50 stars") &&
                ContainsSubstring("Unable to create connection to database") &&
                ContainsSubstring("VizieR answered the request for spectra with HTTP status 500") &&
                ContainsSubstring("so the download stops"));
        CHECK(fake->spectrum_requests() == 3);
        CHECK(fake->vizier_spectrum_requests() ==
              3 * (starbench::test::services_without_files() - 1));
        // The stars stay; started again, only the spectra are asked for.
        CHECK(starbench::describe_catalogue(folder).tiles == tiles.size());
        for (const detail::CatalogueService& service : detail::catalogue_services()) {
            fake->set_host_spectrum_mode(std::string(service.host), FakeArchive::Mode::normal);
        }
        fake->reset_counts();
        const auto report =
            starbench::download_catalogue(folder, request, *fake, {}, waits.control());
        CHECK(fake->tile_requests() == 0);
        CHECK(report.spectra == with_spectrum.size());
    }
}

TEST_CASE("The plate solver and the colour calibration use a downloaded region offline",
          "[catalogue][download]") {
    Waits waits;
    const auto offline = [](const std::filesystem::path& folder, const char* cache) {
        // Online queries off: no transport.
        starbench::CatalogueSettings settings;
        settings.local_folder = folder;
        settings.cache_folder = starbench::test::fresh_directory(cache);
        return starbench::open_star_catalogue(settings);
    };
    const auto check_download_hint = [](const std::string& message) {
        CHECK_THAT(message, ContainsSubstring("online queries are off") &&
                                ContainsSubstring("Edit > Settings > Star Catalogue > Download"));
    };

    SECTION("the plate solver") {
        starbench::test::FieldSpec spec;
        spec.seed = 9;
        const starbench::test::SyntheticField field = starbench::test::make_field(spec);
        const auto folder = starbench::test::fresh_directory("download_solve");
        FakeArchive fake(field.sky);
        CatalogueDownloadRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 20.0;
        (void)starbench::download_catalogue(folder, request, fake, {}, waits.control());
        const auto catalogue = offline(folder, "download_solve_cache");
        starbench::PlateSolveHint hint;
        hint.centre = spec.centre;
        hint.pixel_scale = spec.scale;
        starbench::PlateSolveLimits limits;
        limits.search_radius = 0.5;
        const starbench::PlateSolveResult inside =
            starbench::solve_plate(field.image, hint, *catalogue, limits);
        INFO(inside.message);
        REQUIRE(inside.solved());
        CHECK(starbench::test::pixel_error(inside.solution->coordinates, field.truth, spec.width,
                                           spec.height) < 1.0);
        // Elsewhere the downloaded region has nothing, and the message says how to get it.
        hint.centre = SkyPosition{spec.centre.ra + 30.0, spec.centre.dec};
        const starbench::PlateSolveResult outside =
            starbench::solve_plate(field.image, hint, *catalogue, limits);
        CHECK_FALSE(outside.solved());
        check_download_hint(outside.message);
    }
    SECTION("the colour calibration") {
        const starbench::test::ColourFieldSpec spec;
        const starbench::test::ColourField field = starbench::test::make_colour_field(spec);
        const auto folder = starbench::test::fresh_directory("download_colour");
        FakeArchive fake(field.sky);
        fake.spectrum_of = [&](std::int64_t source_id) { return field.spectra.at(source_id); };
        CatalogueDownloadRequest request;
        request.centre = spec.centre;
        request.radius = 1.0;
        request.magnitude_limit = 16.0;
        request.spectra = true;
        (void)starbench::download_catalogue(folder, request, fake, {}, waits.control());
        const auto catalogue = offline(folder, "download_colour_cache");
        const starbench::Process& spcc =
            *starbench::find_process(starbench::colour_calibration_identifier);
        const starbench::CatalogueColourCalibration inside =
            starbench::fit_colour_to_catalogue(field.image, spcc.default_parameters(), *catalogue);
        INFO(inside.refusal.value_or(""));
        REQUIRE_FALSE(inside.refusal);
        CHECK(inside.spectrum_stars > 70);
        // A field elsewhere.
        starbench::test::ColourFieldSpec elsewhere_spec;
        elsewhere_spec.centre = {200.0, -20.0};
        const starbench::test::ColourField elsewhere =
            starbench::test::make_colour_field(elsewhere_spec);
        const starbench::CatalogueColourCalibration outside = starbench::fit_colour_to_catalogue(
            elsewhere.image, spcc.default_parameters(), *catalogue);
        REQUIRE(outside.refusal);
        check_download_hint(*outside.refusal);
    }
}

TEST_CASE("The downloaded catalogue is in the user's local data folder", "[catalogue][download]") {
    const std::filesystem::path folder = starbench::standard_local_catalogue_folder();
    REQUIRE_FALSE(folder.empty());
    CHECK(folder.filename() == "catalogue");
    CHECK(folder.parent_path().filename() == "Starbench");
    CHECK(folder.is_absolute());
}
