// SPDX-License-Identifier: GPL-3.0-or-later

// The plate solver (starbench/plate_solver.h) on synthetic fields (plate_test_support.h): images
// rendered from invented catalogue stars through a known solution, solved against a catalogue in
// memory, and the solution compared with the truth: every point of the image within a fraction
// of a pixel, the scale within 1e-4, rotation and parity. Then the hints that are wrong, the
// failures and what they say, cancellation, the time budget with a clock of the test's own,
// independence of the number of threads, and the writing of the solution. No test uses the
// network. Each field is small, so the solver tests together take seconds.

#include "astrometry/plate_fit.h"
#include "catalogue_test_support.h"
#include "plate_test_support.h"
#include "test_support.h"

#include <starbench/plate_solver.h>
#include <starbench/process.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ImageMetadata;
using starbench::PlateSolution;
using starbench::PlateSolveHint;
using starbench::PlateSolveLimits;
using starbench::PlateSolveOptions;
using starbench::PlateSolveResult;
using starbench::PlateSolveStatus;
using starbench::SkyPosition;
using starbench::WorldCoordinates;
using starbench::test::FieldSpec;
using starbench::test::make_field;
using starbench::test::MemoryCatalogue;
using starbench::test::pixel_error;

namespace {

PlateSolveHint exact_hint(const FieldSpec& spec) {
    PlateSolveHint hint;
    hint.centre = spec.centre;
    hint.pixel_scale = spec.scale;
    return hint;
}

/// The options that fit the field: the distortion of the order it has.
PlateSolveOptions options_for(const FieldSpec& spec) {
    PlateSolveOptions options;
    options.distortion_order = spec.distortion_order;
    return options;
}

/// Checks a solution against the truth of the field.
void check_solution(const PlateSolution& solution, const starbench::test::SyntheticField& field,
                    const FieldSpec& spec) {
    const WorldCoordinates& solved = solution.coordinates;
    CAPTURE(solution.matches.size(), solution.rms_pixels);
    // Every point of the image within a fraction of a pixel, the centre closer still.
    CHECK(pixel_error(solved, field.truth, spec.width, spec.height) < 0.25);
    const starbench::PixelPosition centre{static_cast<double>(spec.width) / 2.0,
                                          static_cast<double>(spec.height) / 2.0};
    const auto back = solved.sky_to_pixel(field.truth.pixel_to_sky(centre));
    REQUIRE(back);
    CHECK(std::hypot(back->x - centre.x, back->y - centre.y) < 0.1);
    CHECK(std::abs(solution.pixel_scale / field.truth.pixel_scale() - 1.0) < 1e-4);
    const double rotation = std::remainder(solution.rotation - field.truth.rotation(), 360.0);
    CHECK(std::abs(rotation) < 0.02);
    CHECK(solution.mirrored == spec.mirrored);
    CHECK(solution.distortion_order == spec.distortion_order);
    CHECK(solution.matches.size() >= 40);
    CHECK(solution.rms_pixels < 0.2);
    CHECK(solution.rms_arcsec == Catch::Approx(solution.rms_pixels * spec.scale).epsilon(0.01));
    CHECK(starbench::angular_distance(solution.centre,
                                      field.truth.field_centre(spec.width, spec.height)) *
              3600.0 <
          0.1 * spec.scale);
    CHECK(solution.field_width ==
          Catch::Approx(static_cast<double>(spec.width) * spec.scale / 3600.0).epsilon(1e-3));
    // The pairs: each catalogue star where its image star is.
    for (const starbench::PlateMatch& match : solution.matches) {
        const auto at = field.truth.sky_to_pixel(match.catalogue_star.position);
        REQUIRE(at);
        CHECK(std::hypot(at->x - match.image_star.x, at->y - match.image_star.y) < 1.0);
        CHECK(match.residual_pixels < 1.0);
    }
}

struct FieldCase {
    const char* name;
    FieldSpec spec;
};

std::vector<FieldCase> field_cases() {
    std::vector<FieldCase> cases;
    const auto add = [&](const char* name, double scale, std::size_t width, std::size_t height,
                         double rotation, bool mirrored, unsigned seed) {
        FieldSpec spec;
        spec.scale = scale;
        spec.width = width;
        spec.height = height;
        spec.rotation = rotation;
        spec.mirrored = mirrored;
        spec.seed = seed;
        cases.push_back({name, spec});
        return &cases.back().spec;
    };
    // Fields from about 10 arcminutes to several degrees, at every quarter of the circle and
    // mirrored or not.
    add("0.5 arcsec/pixel, 11 arcminutes", 0.5, 1280, 960, 12.0, false, 1);
    add("1 arcsec/pixel, mirrored", 1.0, 800, 600, 101.0, true, 2);
    add("2 arcsec/pixel", 2.0, 640, 480, 181.0, false, 3);
    add("4 arcsec/pixel, mirrored", 4.0, 640, 480, 277.0, true, 4);
    add("8 arcsec/pixel, 3.6 degrees", 8.0, 1600, 1200, 333.0, false, 5);
    // Near the poles and across RA 0.
    add("next to the north pole", 3.0, 640, 480, 45.0, false, 6)->centre = {10.0, 89.7};
    add("over the south pole", 3.0, 640, 480, 200.0, true, 7)->centre = {200.0, -89.95};
    add("across RA 0", 3.0, 640, 480, 90.0, false, 8)->centre = {0.08, 20.0};
    // SIP distortion of order 2 to 4, several pixels at the corners.
    for (int order = 2; order <= 4; ++order) {
        FieldSpec* spec = add("distortion", 2.5, 800, 600, 70.0 * order, order == 3,
                              static_cast<unsigned>(10 + order));
        spec->distortion_order = order;
        spec->distortion = 5.0;
    }
    // A colour image with noise, hot pixels, a gradient, stars the catalogue lacks and catalogue
    // stars the image lacks.
    FieldSpec* messy = add("noise, hot pixels, gradient, extra and missing stars", 1.5, 800, 600,
                           215.0, false, 21);
    messy->noise = 0.002;
    messy->hot_pixels = 300;
    messy->gradient = 0.05;
    messy->extra_stars = 0.25;
    messy->missing_stars = 0.25;
    messy->channels = 3;
    return cases;
}

} // namespace

TEST_CASE("Synthetic fields are solved to a fraction of a pixel", "[plate_solver]") {
    const auto cases = field_cases();
    const auto index = GENERATE_COPY(Catch::Generators::range(std::size_t{0}, cases.size()));
    const FieldCase& c = cases[index];
    CAPTURE(c.name, c.spec.scale, c.spec.rotation, c.spec.mirrored, c.spec.distortion_order);
    const auto field = make_field(c.spec);
    const MemoryCatalogue catalogue(field.sky);
    const PlateSolveResult result =
        starbench::solve_plate(field.image, exact_hint(c.spec), catalogue, {}, options_for(c.spec));
    INFO(result.message);
    REQUIRE(result.solved());
    CHECK(result.fields_tried == 1);
    check_solution(*result.solution, field, c.spec);
    CHECK(result.solution->hint_offset < 0.01);
}

TEST_CASE("The solver reports its stages with their figures", "[plate_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    using Stage = starbench::PlateSolveProgress::Stage;
    std::vector<starbench::PlateSolveProgress> seen;
    PlateSolveLimits limits;
    limits.figures = [&](const starbench::PlateSolveProgress& figures) { seen.push_back(figures); };
    const PlateSolveResult result =
        starbench::solve_plate(field.image, exact_hint(spec), catalogue, limits, options_for(spec));
    REQUIRE(result.solved());
    REQUIRE(seen.size() >= 4);
    CHECK(seen.front().stage == Stage::finding_stars);
    // The stages come in their order; a stage may come again for a further catalogue query.
    const auto first = [&](Stage stage) {
        return std::find_if(seen.begin(), seen.end(),
                            [&](const auto& figures) { return figures.stage == stage; });
    };
    REQUIRE(first(Stage::catalogue) != seen.end());
    REQUIRE(first(Stage::matching) != seen.end());
    REQUIRE(first(Stage::fitting) != seen.end());
    CHECK(first(Stage::catalogue) < first(Stage::fitting));
    CHECK(first(Stage::matching) < first(Stage::fitting));
    CHECK(first(Stage::catalogue)->catalogue.magnitude_limit > 0.0);
    CHECK(first(Stage::catalogue)->queries == 1);
    const auto& matching = *first(Stage::matching);
    CHECK(matching.image_stars > 20);
    CHECK(matching.fields_total >= 1);
    for (const auto& figures : seen) {
        if (figures.stage == Stage::matching && figures.field_scale > 0.0) {
            CHECK(figures.fields_tried < figures.fields_total);
            CHECK(figures.field_scale == Catch::Approx(spec.scale).epsilon(0.2));
        }
    }
    CHECK(first(Stage::fitting)->matched >= 6);
}

TEST_CASE("A stretched image is solved as well as a linear one", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 31;
    auto field = make_field(spec);
    for (float& sample : field.image.samples()) {
        sample = std::sqrt(std::max(sample, 0.0F));
    }
    const MemoryCatalogue catalogue(field.sky);
    const PlateSolveResult result =
        starbench::solve_plate(field.image, exact_hint(spec), catalogue, {}, options_for(spec));
    REQUIRE(result.solved());
    check_solution(*result.solution, field, spec);
}

TEST_CASE("An image without its brightest stars, with spots of a nebula, is solved",
          "[plate_solver]") {
    // A strongly stretched image of a wide field: its brightest stars are too large to be found
    // as stars, and knots of a nebula stand above the stars that are found. The brightest stars
    // of the image are then none of the brightest of the catalogue.
    FieldSpec spec;
    spec.width = 1200;
    spec.height = 900;
    spec.density = 2.0;
    spec.rotation = 107.0;
    spec.seed = 47;
    const auto field = make_field(spec);
    starbench::StarMeasurement stars = starbench::measure_stars(field.image);
    REQUIRE(stars.stars.size() > 400);
    const std::size_t lost = stars.stars.size() / 5;
    const double brightest = stars.stars.front().flux;
    stars.stars.erase(stars.stars.begin(), stars.stars.begin() + static_cast<std::ptrdiff_t>(lost));
    std::vector<starbench::MeasuredStar> spots;
    for (std::size_t i = 0; i < 60; ++i) {
        starbench::MeasuredStar spot;
        // Scattered over the image, the same for every run.
        spot.x = std::fmod(137.0 + 613.7 * static_cast<double>(i), 1200.0);
        spot.y = std::fmod(71.0 + 331.3 * static_cast<double>(i), 900.0);
        spot.flux = brightest * (2.0 - 0.01 * static_cast<double>(i));
        spot.amplitude = 0.5;
        spot.fwhm = 20.0;
        spot.elongation = i % 3 == 0 ? 1.2 : 2.4;
        spot.signal_to_noise = 30.0;
        spots.push_back(spot);
    }
    stars.stars.insert(stars.stars.begin(), spots.begin(), spots.end());
    const MemoryCatalogue catalogue(field.sky);
    const PlateSolveResult result =
        starbench::solve_plate(stars, exact_hint(spec), catalogue, {}, options_for(spec));
    CAPTURE(result.message);
    REQUIRE(result.solved());
    const WorldCoordinates& solved = result.solution->coordinates;
    CHECK(pixel_error(solved, field.truth, spec.width, spec.height) < 0.5);
    CHECK(result.solution->matches.size() >= 40);
    for (const starbench::PlateMatch& match : result.solution->matches) {
        const auto at = field.truth.sky_to_pixel(match.catalogue_star.position);
        REQUIRE(at);
        CHECK(std::hypot(at->x - match.image_star.x, at->y - match.image_star.y) < 1.0);
    }
}

TEST_CASE("Proper motions are applied at the epoch of the image", "[plate_solver]") {
    FieldSpec spec;
    spec.scale = 1.0;
    spec.width = 800;
    spec.height = 600;
    spec.epoch = 2030.0;
    spec.fast_share = 0.3;
    spec.proper_motion = 400.0;
    spec.seed = 32;
    auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    const auto fast_matches = [](const PlateSolution& solution) {
        std::size_t count = 0;
        for (const auto& match : solution.matches) {
            if (std::hypot(match.catalogue_star.source.pm_ra, match.catalogue_star.source.pm_dec) >
                100.0F) {
                ++count;
            }
        }
        return count;
    };

    // The epoch from DATE-OBS: the fast stars are where the catalogue puts them in 2030.
    field.image.metadata().keywords.push_back({"DATE-OBS", std::string("2030-01-01T00:00:00"), ""});
    const PlateSolveResult dated =
        starbench::solve_plate(field.image, exact_hint(spec), catalogue, {}, options_for(spec));
    REQUIRE(dated.solved());
    CHECK(dated.solution->epoch == Catch::Approx(2030.0).margin(0.01));
    check_solution(*dated.solution, field, spec);
    CHECK(fast_matches(*dated.solution) >= 10);

    // At the catalogue's epoch the fast stars lie several pixels off and are left out.
    PlateSolveOptions undated = options_for(spec);
    undated.epoch = starbench::gaia_dr3_epoch;
    const PlateSolveResult old =
        starbench::solve_plate(field.image, exact_hint(spec), catalogue, {}, undated);
    REQUIRE(old.solved());
    CHECK(fast_matches(*old.solution) == 0);
}

TEST_CASE("Wrong hints are corrected within the search", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 33;
    spec.sky_radius = 2.5;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);

    SECTION("the centre a degree off") {
        PlateSolveHint hint = exact_hint(spec);
        hint.centre = starbench::offset_position(spec.centre, 123.0, 1.0);
        PlateSolveLimits limits;
        limits.search_radius = 1.5;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits, options_for(spec));
        REQUIRE(result.solved());
        CHECK(result.fields_tried > 1);
        check_solution(*result.solution, field, spec);
        CHECK(result.solution->hint_offset == Catch::Approx(1.0).margin(0.01));
    }
    SECTION("the scale 10 % off") {
        PlateSolveHint hint = exact_hint(spec);
        hint.pixel_scale = spec.scale * 1.1;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, {}, options_for(spec));
        REQUIRE(result.solved());
        check_solution(*result.solution, field, spec);
        CHECK(result.solution->hint_scale_ratio == Catch::Approx(1.0 / 1.1).epsilon(1e-3));
    }
    SECTION("the pixel size before binning") {
        // XPIXSZ of the unbinned sensor with XBINNING 2: the header's scale is half the true.
        ImageMetadata metadata;
        metadata.keywords = {{"OBJCTRA", std::string("10 00 00"), ""},
                             {"OBJCTDEC", std::string("+30 00 00"), ""},
                             {"FOCALLEN", 1000.0, ""},
                             {"XPIXSZ", 1000.0 * spec.scale / 206.264806 / 2.0, ""},
                             {"XBINNING", std::int64_t{2}, ""}};
        const PlateSolveHint hint = starbench::hint_from_metadata(metadata);
        REQUIRE(hint.pixel_scale);
        CHECK(*hint.pixel_scale == Catch::Approx(spec.scale / 2.0));
        CHECK(hint.scale_factors == std::vector<double>{2.0});
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, {}, options_for(spec));
        REQUIRE(result.solved());
        check_solution(*result.solution, field, spec);
        CHECK(result.solution->hint_scale_ratio == Catch::Approx(2.0).epsilon(1e-3));
        // A scale the header gives as such holds the binning already: no factor to try.
        ImageMetadata scaled;
        scaled.keywords = {{"PIXSCALE", spec.scale, ""}, {"XBINNING", std::int64_t{2}, ""}};
        CHECK(starbench::hint_from_metadata(scaled).scale_factors.empty());
    }
    SECTION("no scale at all") {
        PlateSolveHint hint;
        hint.centre = spec.centre;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, {}, options_for(spec));
        REQUIRE(result.solved());
        check_solution(*result.solution, field, spec);
        CHECK(std::isnan(result.solution->hint_scale_ratio));
    }
}

TEST_CASE("Without a scale the search reaches the top of the range it names", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 35;
    spec.scale = 0.985 * starbench::unknown_scale_high;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    PlateSolveHint hint;
    hint.centre = spec.centre;
    PlateSolveLimits limits;
    limits.search_radius = 0.0;
    const PlateSolveResult result =
        starbench::solve_plate(field.image, hint, catalogue, limits, options_for(spec));
    INFO(result.message);
    REQUIRE(result.solved());
    check_solution(*result.solution, field, spec);
}

TEST_CASE("Failures say why", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 34;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);

    SECTION("no centre") {
        PlateSolveHint hint;
        hint.pixel_scale = 2.0;
        const PlateSolveResult result = starbench::solve_plate(field.image, hint, catalogue);
        CHECK(result.status == PlateSolveStatus::no_hint);
        CHECK_THAT(result.message, ContainsSubstring("right ascension and declination"));
    }
    SECTION("too few stars") {
        starbench::Image blank(200, 150, 1);
        for (float& sample : blank.samples()) {
            sample = 0.1F;
        }
        const PlateSolveResult result = starbench::solve_plate(blank, exact_hint(spec), catalogue);
        CHECK(result.status == PlateSolveStatus::too_few_stars);
        CHECK(result.detected_stars < starbench::least_plate_stars);
        CHECK_THAT(result.message, ContainsSubstring("the solver needs at least 9"));
    }
    SECTION("no catalogue coverage passes the catalogue's own words on") {
        MemoryCatalogue empty({});
        empty.before_query = [](const starbench::ConeQuery&) {
            throw starbench::CatalogueError("online queries are off. Build a local catalogue");
        };
        const PlateSolveResult result =
            starbench::solve_plate(field.image, exact_hint(spec), empty);
        CHECK(result.status == PlateSolveStatus::no_catalogue);
        CHECK_THAT(result.message, ContainsSubstring("online queries are off. Build a local"));
        // One question (and, the limit being automatic, one of the stored tiles alone), not one
        // per scale or ring.
        CHECK(empty.queries() == 2);
    }
    SECTION("no match within the radius") {
        PlateSolveHint hint = exact_hint(spec);
        hint.centre = SkyPosition{spec.centre.ra + 3.0, spec.centre.dec};
        PlateSolveLimits limits;
        limits.search_radius = 0.3;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::no_match);
        CHECK(result.fields_tried > 1);
        CHECK_THAT(result.message, ContainsSubstring("no match within 0.30 degrees"));
        CHECK_THAT(result.message, ContainsSubstring("2.000 arcsec/pixel"));
    }
    SECTION("options out of range") {
        PlateSolveOptions options;
        options.distortion_order = 6;
        CHECK_THROWS_AS(
            starbench::solve_plate(field.image, exact_hint(spec), catalogue, {}, options),
            starbench::ParameterError);
        PlateSolveLimits limits;
        limits.search_radius = 120.0;
        CHECK_THROWS_AS(starbench::solve_plate(field.image, exact_hint(spec), catalogue, limits),
                        starbench::ParameterError);
    }
}

TEST_CASE("A header with an impossible scale is solved as one without", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 36;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    ImageMetadata metadata;
    metadata.keywords = {{"RA", spec.centre.ra, ""},
                         {"DEC", spec.centre.dec, ""},
                         {"FOCALLEN", 0.0001, ""},
                         {"XPIXSZ", 5.0, ""},
                         {"XBINNING", std::int64_t{2}, ""}};
    PlateSolveHint hint = starbench::hint_from_metadata(metadata);
    CHECK_FALSE(hint.pixel_scale);
    CHECK(hint.scale_factors.empty());
    const PlateSolveResult result =
        starbench::solve_plate(field.image, hint, catalogue, {}, options_for(spec));
    REQUIRE(result.solved());
    check_solution(*result.solution, field, spec);
    // The scale of PIXSCALE holds the binning already.
    metadata.keywords.push_back({"PIXSCALE", spec.scale, ""});
    hint = starbench::hint_from_metadata(metadata);
    CHECK(hint.pixel_scale == spec.scale);
    CHECK(hint.scale_factors.empty());
}

TEST_CASE("Stars that are not the catalogue's are not solved", "[plate_solver]") {
    // 150 stars spread at random and as many catalogue stars per area: chance makes about one
    // pair. In these fields the best of the similarities tried makes nine or ten, more than six
    // standard deviations.
    for (const unsigned seed : {1754U, 2214U, 2574U, 2890U, 3614U, 5019U, 5084U, 5456U}) {
        CAPTURE(seed);
        std::mt19937 generator(seed);
        const auto random = [&] { return static_cast<double>(generator()) / 4294967296.0; };
        starbench::StarMeasurement stars;
        stars.width = 1000;
        stars.height = 800;
        stars.median_elongation = 1.0;
        for (int i = 0; i < 150; ++i) {
            starbench::MeasuredStar star;
            star.x = 1000.0 * random();
            star.y = 800.0 * random();
            star.elongation = 1.0;
            stars.stars.push_back(star);
        }
        std::vector<starbench::CatalogueSource> sky;
        for (int i = 0; i < 600; ++i) {
            starbench::CatalogueSource source;
            source.source_id = i + 1;
            const double ra = (random() - 0.5) * 0.9;
            const double dec = (random() - 0.5) * 0.9;
            source.position = {150.0 + ra / std::cos(30.0 * std::numbers::pi / 180.0), 30.0 + dec};
            source.g = 8.0F + 0.005F * static_cast<float>(i);
            sky.push_back(source);
        }
        const MemoryCatalogue catalogue(sky);
        PlateSolveHint hint;
        hint.centre = SkyPosition{150.0, 30.0};
        hint.pixel_scale = 2.0;
        PlateSolveLimits limits;
        limits.search_radius = 0.0;
        CHECK(starbench::solve_plate(stars, hint, catalogue, limits).status ==
              PlateSolveStatus::no_match);
    }
}

TEST_CASE("Nine stars are solved, eight are too few", "[plate_solver]") {
    const WorldCoordinates truth =
        WorldCoordinates::from_pointing({150.0, 30.0}, 640, 480, 2.0, 10.0, false);
    const std::vector<starbench::PixelPosition> places{
        {60.3, 50.1},   {580.7, 71.9},  {331.2, 232.4}, {92.8, 421.5}, {559.1, 398.2},
        {251.6, 119.3}, {423.9, 334.8}, {181.4, 297.6}, {484.5, 176.7}};
    std::vector<starbench::CatalogueSource> sky;
    starbench::StarMeasurement stars;
    stars.width = 640;
    stars.height = 480;
    stars.median_elongation = 1.0;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const SkyPosition at = truth.pixel_to_sky(places[i]);
        starbench::CatalogueSource source;
        source.source_id = static_cast<std::int64_t>(i) + 1;
        source.position = at;
        source.g = 8.0F + 0.2F * static_cast<float>(i);
        sky.push_back(source);
        starbench::MeasuredStar star;
        star.x = places[i].x;
        star.y = places[i].y;
        star.elongation = 1.0;
        stars.stars.push_back(star);
    }
    const MemoryCatalogue catalogue(sky);
    PlateSolveHint hint;
    hint.centre = SkyPosition{150.0, 30.0};
    hint.pixel_scale = 2.0;
    PlateSolveLimits limits;
    limits.search_radius = 0.1;
    PlateSolveResult result = starbench::solve_plate(stars, hint, catalogue, limits);
    REQUIRE(result.solved());
    CHECK(result.solution->matches.size() == 9);
    CHECK(pixel_error(result.solution->coordinates, truth, 640, 480) < 0.01);
    stars.stars.pop_back();
    result = starbench::solve_plate(stars, hint, catalogue, limits);
    CHECK(result.status == PlateSolveStatus::too_few_stars);
    CHECK_THAT(result.message, ContainsSubstring("8 stars were found") &&
                                   ContainsSubstring("the solver needs at least 9"));
}

TEST_CASE("Cancelling and the time budget end the search", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 35;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    // A hint far off, so that the search goes on ring after ring.
    PlateSolveHint hint = exact_hint(spec);
    hint.centre = SkyPosition{spec.centre.ra + 20.0, spec.centre.dec};
    PlateSolveLimits limits;
    limits.search_radius = 5.0;

    SECTION("cancelled while it searches") {
        std::atomic<bool> cancel{false};
        limits.cancel = &cancel;
        limits.progress = [&](std::string_view message) {
            if (message.starts_with("Trying") && message.find("from the hint") != message.npos) {
                cancel = true;
            }
        };
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::cancelled);
        CHECK_THAT(result.message, ContainsSubstring("cancelled"));
        CHECK(result.fields_tried == 1);
    }
    SECTION("cancelled while the catalogue is asked") {
        std::atomic<bool> cancel{false};
        limits.cancel = &cancel;
        MemoryCatalogue cancelling(field.sky);
        cancelling.before_query = [&](const starbench::ConeQuery&) { cancel = true; };
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, cancelling, limits);
        CHECK(result.status == PlateSolveStatus::cancelled);
    }
    SECTION("cancelled before the stars are found") {
        std::atomic<bool> cancel{true};
        limits.cancel = &cancel;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::cancelled);
    }
    SECTION("the budget is used up") {
        // The test's clock moves a second each time it is read.
        auto time = std::chrono::steady_clock::time_point{};
        limits.clock = [&] {
            time += std::chrono::seconds(1);
            return time;
        };
        limits.time_budget = std::chrono::seconds(30);
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::out_of_time);
        CHECK_THAT(result.message, ContainsSubstring("time budget of 30 seconds"));
        CHECK(result.fields_tried > 5);
        CHECK(result.fields_tried < 30);
    }
}

TEST_CASE("The solution does not depend on the number of threads", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 36;
    spec.distortion_order = 3;
    spec.distortion = 3.0;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    std::vector<PlateSolveResult> results;
    for (const unsigned threads : {1U, 3U, 0U}) {
        PlateSolveLimits limits;
        limits.thread_limit = threads;
        results.push_back(starbench::solve_plate(field.image, exact_hint(spec), catalogue, limits,
                                                 options_for(spec)));
        REQUIRE(results.back().solved());
    }
    for (const PlateSolveResult& result : results) {
        CHECK(result.solution->coordinates == results.front().solution->coordinates);
        REQUIRE(result.solution->matches.size() == results.front().solution->matches.size());
        for (std::size_t i = 0; i < result.solution->matches.size(); ++i) {
            CHECK(result.solution->matches[i].catalogue_star.source.source_id ==
                  results.front().solution->matches[i].catalogue_star.source.source_id);
        }
    }
}

TEST_CASE("A solution is written into the header keywords", "[plate_solver]") {
    FieldSpec spec;
    spec.seed = 37;
    spec.distortion_order = 2;
    spec.distortion = 3.0;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    const PlateSolveResult result =
        starbench::solve_plate(field.image, exact_hint(spec), catalogue, {}, options_for(spec));
    REQUIRE(result.solved());

    // An earlier solution is replaced; the other keywords stay.
    ImageMetadata metadata;
    metadata.keywords.push_back({"OBJECT", std::string("NGC 891"), ""});
    starbench::write_world_coordinates(
        metadata, WorldCoordinates::from_pointing({1.0, 2.0}, 640, 480, 9.0, 0.0, false));
    metadata.keywords.push_back({"PC1_1", 1.0, "left by another program"});
    starbench::apply_plate_solution(metadata, *result.solution);
    const auto reading = starbench::read_world_coordinates(metadata);
    REQUIRE(reading.solution);
    CHECK(*reading.solution == result.solution->coordinates);
    CHECK(metadata.keywords.front().name == "OBJECT");
    for (const auto& keyword : metadata.keywords) {
        CHECK(keyword.name != "PC1_1");
    }
    // AP and BP invert A and B over the image to a small fraction of a pixel.
    const auto& distortion = reading.solution->distortion;
    REQUIRE_FALSE(distortion.ap.empty());
    for (const double u : {-320.0, 0.0, 300.0}) {
        for (const double v : {-240.0, 10.0, 239.0}) {
            const double du = distortion.a(u, v);
            const double dv = distortion.b(u, v);
            CHECK(std::abs(u + du + distortion.ap(u + du, v + dv) - u) < 0.01);
            CHECK(std::abs(v + dv + distortion.bp(u + du, v + dv) - v) < 0.01);
        }
    }
}

namespace {

/// A wide field with thousands of faint stars and a distortion of order 4 that moves the corners
/// by 12 pixels; its stars lie 0.3 pixels off at random, as seeing moves them, so that a fit to
/// a few hundred pairs leaves the corners loose.
FieldSpec deep_field_spec(unsigned seed) {
    FieldSpec spec;
    spec.width = 1600;
    spec.height = 1200;
    spec.scale = 4.0;
    spec.rotation = 20.0;
    spec.image_stars = 6000;
    spec.noise = 0.002;
    spec.jitter = 0.3;
    spec.distortion_order = 4;
    spec.distortion = 12.0;
    spec.seed = seed;
    return spec;
}

/// Hands the queries to another catalogue and keeps, for each, whether it asked for the stored
/// tiles alone and how many requests its answer took.
class CountingCatalogue : public starbench::StarCatalogue {
  public:
    explicit CountingCatalogue(const starbench::StarCatalogue& inner) : inner_(inner) {}

    [[nodiscard]] starbench::ConeResult
    query(const starbench::ConeQuery& query,
          const starbench::QueryControl& control = {}) const override {
        starbench::ConeResult result = inner_.query(query, control);
        asked.emplace_back(query.stored_only, result.requests);
        return result;
    }

    mutable std::vector<std::pair<bool, std::size_t>> asked;

  private:
    const starbench::StarCatalogue& inner_;
};

} // namespace

TEST_CASE("The last fit takes deeper stars where the catalogue has them stored", "[plate_solver]") {
    const FieldSpec spec = deep_field_spec(62);
    const auto field = make_field(spec);
    const starbench::StarMeasurement stars = starbench::measure_stars(field.image);

    // Nothing stored: the last fit takes the search's stars.
    MemoryCatalogue shallow_catalogue(field.sky);
    shallow_catalogue.stored_through = -std::numeric_limits<double>::infinity();
    const PlateSolveResult shallow =
        starbench::solve_plate(stars, exact_hint(spec), shallow_catalogue, {}, options_for(spec));
    REQUIRE(shallow.solved());
    const starbench::PlateFitStars& searched = shallow.solution->fit_stars;
    CHECK_FALSE(searched.deepened);
    CHECK(searched.depth == searched.search_depth);
    CHECK(searched.local_tiles + searched.cached_tiles + searched.fetched_tiles == 0);
    CHECK(starbench::plate_fit_source_text(searched) == "the catalogue");
    CHECK(shallow_catalogue.stored_queries() == 1);
    // The search's query is the only one that would go to the archive.
    CHECK(shallow_catalogue.archive_queries() == shallow.catalogue_queries - 1);

    // Stored deep: about as many catalogue stars as the image has, without the archive.
    MemoryCatalogue deep_catalogue(field.sky);
    deep_catalogue.stored_through = 18.0;
    std::vector<std::string> messages;
    PlateSolveLimits limits;
    limits.progress = [&](std::string_view message) { messages.emplace_back(message); };
    const PlateSolveResult deep =
        starbench::solve_plate(stars, exact_hint(spec), deep_catalogue, limits, options_for(spec));
    REQUIRE(deep.solved());
    const PlateSolution& solution = *deep.solution;
    const starbench::PlateFitStars& fitted = solution.fit_stars;
    CAPTURE(fitted.depth, fitted.search_depth, solution.matches.size(),
            shallow.solution->matches.size());
    CHECK(fitted.deepened);
    CHECK(fitted.search_depth == searched.search_depth);
    CHECK(fitted.depth > fitted.search_depth + 1.5);
    CHECK(fitted.depth < 18.0);
    CHECK(deep_catalogue.stored_queries() == 1);
    CHECK(deep_catalogue.archive_queries() == 0);
    CHECK(solution.matches.size() > 4 * shallow.solution->matches.size());
    CHECK(std::any_of(solution.matches.begin(), solution.matches.end(), [&](const auto& match) {
        return match.catalogue_star.source.g > fitted.search_depth + 1.0;
    }));
    for (const starbench::PlateMatch& match : solution.matches) {
        const auto at = field.truth.sky_to_pixel(match.catalogue_star.position);
        REQUIRE(at);
        CHECK(std::hypot(at->x - match.image_star.x, at->y - match.image_star.y) < 2.0);
    }
    // Out to the corners the largest error of the deep fit is less than half that of the shallow
    // one, and less than 0.2 pixels. That is what is checked. When it was measured, it was 0.12
    // against 0.54 pixels on this field, and over eight such fields 0.2 to 0.6 times as large: the
    // half holds for this field and not for every one.
    const double shallow_error =
        pixel_error(shallow.solution->coordinates, field.truth, spec.width, spec.height);
    const double deep_error =
        pixel_error(solution.coordinates, field.truth, spec.width, spec.height);
    CAPTURE(shallow_error, deep_error);
    CHECK(deep_error < 0.5 * shallow_error);
    CHECK(deep_error < 0.2);
    CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
        return message.starts_with("Asking the stored catalogue, without the network");
    }));
    CHECK_THAT(messages.back(),
               ContainsSubstring("The solution is fitted to " +
                                 std::to_string(solution.matches.size()) + " stars down to G "));

    // Stored part of the way: as deep as it is stored.
    MemoryCatalogue partial_catalogue(field.sky);
    partial_catalogue.stored_through = searched.search_depth + 1.0;
    const PlateSolveResult partial =
        starbench::solve_plate(stars, exact_hint(spec), partial_catalogue, {}, options_for(spec));
    REQUIRE(partial.solved());
    CHECK(partial.solution->fit_stars.deepened);
    CHECK(partial.solution->fit_stars.depth == Catch::Approx(searched.search_depth + 1.0));
    CHECK(partial.solution->matches.size() > shallow.solution->matches.size());
    CHECK(partial.solution->matches.size() < solution.matches.size());
}

TEST_CASE("The pixel RMS counts only pairs that project back into pixels", "[plate_solver]") {
    // Stars in a narrow strip. Near the turn of the quadratic distortion, a small error
    // puts some catalogue positions beyond the range of the fitted polynomial.
    starbench::StarMeasurement stars;
    stars.width = stars.height = 1000;
    const auto truth = WorldCoordinates::from_pointing({10.0, 10.0}, 1000, 1000, 2.0, 0.0, false);
    std::vector<starbench::CatalogueSource> sky;
    for (int i = 1; i <= 68; ++i) {
        starbench::MeasuredStar star;
        const double x = 6.0 * std::cos(5.4 * i);
        star.x = 500.0 + x;
        star.y = 500.0 + 280.0 * std::sin(3.2 * i);
        star.flux = 100.0 - i;
        star.elongation = 1.0;
        stars.stars.push_back(star);
        const auto position =
            truth.pixel_to_sky({star.x - 0.8 / 15.0 * x * x + 0.9 * std::sin(0.7 * i),
                                star.y + 0.3 * std::cos(0.8 * i)});
        sky.push_back(
            starbench::test::make_source(position, static_cast<float>(10.0 + 0.01 * i), i));
    }
    PlateSolveHint hint;
    hint.centre = truth.reference;
    hint.pixel_scale = 2.0;
    PlateSolveLimits limits;
    limits.search_radius = 0.0;
    PlateSolveOptions options;
    options.distortion_order = 2;
    const auto result = starbench::solve_plate(stars, hint, MemoryCatalogue(sky), limits, options);
    REQUIRE(result.solved());
    CHECK(std::isfinite(result.solution->rms_pixels));
    double sum = 0.0;
    double sum_arcsec = 0.0;
    for (const auto& match : result.solution->matches) {
        const auto pixel = result.solution->coordinates.sky_to_pixel(match.catalogue_star.position);
        REQUIRE(pixel);
        CHECK(match.residual_pixels == Catch::Approx(std::hypot(pixel->x - match.image_star.x,
                                                                pixel->y - match.image_star.y)));
        sum += match.residual_pixels * match.residual_pixels;
        sum_arcsec += match.residual_arcsec * match.residual_arcsec;
    }
    const auto count = static_cast<double>(result.solution->matches.size());
    CHECK(result.solution->rms_pixels == Catch::Approx(std::sqrt(sum / count)));
    CHECK(result.solution->rms_arcsec == Catch::Approx(std::sqrt(sum_arcsec / count)));
}

TEST_CASE("A failed deepening at the catalogue limit keeps the previous depth for the rings",
          "[plate_solver]") {
    FieldSpec spec;
    spec.scale = 1.77;
    const auto field = make_field(spec);
    MemoryCatalogue empty({});
    std::vector<double> limits;
    empty.before_query = [&](const starbench::ConeQuery& query) {
        if (!query.stored_only) {
            limits.push_back(query.magnitude_limit);
        }
        if (query.magnitude_limit == 20.0) {
            throw starbench::CatalogueError("no deeper stars");
        }
    };
    PlateSolveLimits search;
    search.search_radius = 0.18;
    (void)starbench::solve_plate(field.image, exact_hint(spec), empty, search);
    REQUIRE(limits.size() == 3);
    REQUIRE(limits[0] > 18.5);
    REQUIRE(limits[1] == 20.0);
    CHECK(limits[2] == limits[0]);
}

TEST_CASE("The plate solver's automatic limit takes the stars of a catalogue that ends sooner",
          "[plate_solver]") {
    const FieldSpec spec = deep_field_spec(62);
    const auto field = make_field(spec);
    const starbench::StarMeasurement stars = starbench::measure_stars(field.image);
    MemoryCatalogue everything(field.sky);
    const PlateSolveResult reference =
        starbench::solve_plate(stars, exact_hint(spec), everything, {}, options_for(spec));
    REQUIRE(reference.solved());
    const double searched = reference.solution->fit_stars.search_depth;

    // Offline, with the stars stored a magnitude less deep than the search asks for: a query
    // beyond them fails as an offline catalogue's does, and the stored stars answer instead.
    MemoryCatalogue offline(field.sky);
    offline.stored_through = searched - 1.0;
    offline.before_query = [&offline](const starbench::ConeQuery& query) {
        if (!query.stored_only && query.magnitude_limit > offline.stored_through) {
            throw starbench::CatalogueError("online queries are off");
        }
    };
    std::vector<std::string> messages;
    PlateSolveLimits limits;
    limits.progress = [&](std::string_view message) { messages.emplace_back(message); };
    const PlateSolveResult result =
        starbench::solve_plate(stars, exact_hint(spec), offline, limits, options_for(spec));
    INFO(result.message);
    REQUIRE(result.solved());
    // Fewer and brighter stars fit the corners less closely (as the search's own stars do in the
    // test above).
    CHECK(pixel_error(result.solution->coordinates, field.truth, spec.width, spec.height) < 1.0);
    CHECK(result.solution->fit_stars.search_depth == Catch::Approx(searched - 1.0));
    CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
        return message.starts_with("The catalogue holds these stars only down to G");
    }));

    // A limit the user gives is kept: the query fails.
    PlateSolveOptions given = options_for(spec);
    given.magnitude_limit = searched;
    const PlateSolveResult refused =
        starbench::solve_plate(stars, exact_hint(spec), offline, {}, given);
    CHECK(refused.status == PlateSolveStatus::no_catalogue);
}

TEST_CASE("The last fit asks the local catalogue and the cache, never the archive",
          "[plate_solver]") {
    FieldSpec spec = deep_field_spec(64);
    spec.width = 1000;
    spec.height = 750;
    spec.image_stars = 3000;
    const auto field = make_field(spec);
    const starbench::StarMeasurement stars = starbench::measure_stars(field.image);
    const auto archive = std::make_shared<starbench::test::FakeArchive>(field.sky);
    starbench::CatalogueSettings settings;
    settings.transport = archive;

    SECTION("deeper stars from the local catalogue") {
        const auto local = starbench::test::fresh_directory("plate_deep_local");
        starbench::CatalogueBuildRequest request;
        request.centre = spec.centre;
        request.radius = 1.5;
        request.magnitude_limit = 16.0;
        (void)starbench::build_local_catalogue(local, request, *archive);
        archive->reset_counts();
        settings.local_folder = local;
        settings.cache_folder = starbench::test::fresh_directory("plate_deep_local_cache");
        const auto catalogue = starbench::open_star_catalogue(settings);
        const PlateSolveResult result =
            starbench::solve_plate(stars, exact_hint(spec), *catalogue, {}, options_for(spec));
        REQUIRE(result.solved());
        const starbench::PlateFitStars& fitted = result.solution->fit_stars;
        CHECK(archive->requests() == 0);
        // The search needs stars down to about G 15; the last fit wants more than are stored.
        CHECK(fitted.deepened);
        CHECK(fitted.search_depth < 15.5);
        CHECK(fitted.depth == 16.0);
        CHECK(fitted.local_tiles > 0);
        CHECK(fitted.cached_tiles + fitted.fetched_tiles == 0);
        CHECK(starbench::plate_fit_source_text(fitted) == "the local catalogue");
    }
    SECTION("nothing deeper stored: the search's stars, and no further request") {
        settings.cache_folder = starbench::test::fresh_directory("plate_deep_cache");
        const auto layered = starbench::open_star_catalogue(settings);
        const CountingCatalogue catalogue(*layered);
        const PlateSolveResult result =
            starbench::solve_plate(stars, exact_hint(spec), catalogue, {}, options_for(spec));
        REQUIRE(result.solved());
        const starbench::PlateFitStars& fitted = result.solution->fit_stars;
        CHECK_FALSE(fitted.deepened);
        CHECK(fitted.depth == fitted.search_depth);
        CHECK(fitted.fetched_tiles > 0);
        CHECK(starbench::plate_fit_source_text(fitted) == "the online services");
        REQUIRE(catalogue.asked.size() == 2);
        CHECK_FALSE(catalogue.asked.front().first);
        CHECK(catalogue.asked.front().second == archive->requests());
        CHECK(catalogue.asked.back().first);
        CHECK(catalogue.asked.back().second == 0);
    }
}

TEST_CASE("Cancelling and the time budget end the last fit", "[plate_solver]") {
    FieldSpec spec = deep_field_spec(63);
    spec.width = 1000;
    spec.height = 750;
    spec.image_stars = 3000;
    const auto field = make_field(spec);
    const starbench::StarMeasurement stars = starbench::measure_stars(field.image);
    MemoryCatalogue catalogue(field.sky);
    bool stored_asked = false;
    catalogue.before_query = [&](const starbench::ConeQuery& query) {
        stored_asked = stored_asked || query.stored_only;
    };
    std::atomic<bool> cancel{false};
    PlateSolveLimits limits;
    limits.cancel = &cancel;

    SECTION("cancelled while the stored catalogue is asked") {
        catalogue.before_query = [&](const starbench::ConeQuery& query) {
            if (query.stored_only) {
                cancel = true;
            }
        };
        const PlateSolveResult result =
            starbench::solve_plate(stars, exact_hint(spec), catalogue, limits, options_for(spec));
        CHECK(result.status == PlateSolveStatus::cancelled);
        CHECK_FALSE(result.solution);
    }
    SECTION("cancelled while the last fit runs") {
        limits.figures = [&](const starbench::PlateSolveProgress& figures) {
            if (stored_asked && figures.stage == starbench::PlateSolveProgress::Stage::fitting) {
                cancel = true;
            }
        };
        const PlateSolveResult result =
            starbench::solve_plate(stars, exact_hint(spec), catalogue, limits, options_for(spec));
        CHECK(stored_asked);
        CHECK(result.status == PlateSolveStatus::cancelled);
        CHECK_FALSE(result.solution);
    }
    SECTION("the budget is used up during the last fit") {
        // The test's clock moves a second each time it is read, and an hour once the stored
        // catalogue has been asked: the search found its solution in time.
        auto time = std::chrono::steady_clock::time_point{};
        limits.clock = [&] {
            time += stored_asked ? std::chrono::hours(1) : std::chrono::hours(0);
            time += std::chrono::seconds(1);
            return time;
        };
        limits.time_budget = std::chrono::seconds(60);
        std::vector<std::string> messages;
        limits.progress = [&](std::string_view message) { messages.emplace_back(message); };
        const PlateSolveResult result =
            starbench::solve_plate(stars, exact_hint(spec), catalogue, limits, options_for(spec));
        CHECK(stored_asked);
        REQUIRE(result.solved());
        // The solution of the search stands, fitted to its own stars.
        CHECK_FALSE(result.solution->fit_stars.deepened);
        CHECK(result.solution->matches.size() <= 2 * PlateSolveOptions{}.reference_stars);
        CHECK(pixel_error(result.solution->coordinates, field.truth, spec.width, spec.height) <
              1.0);
        CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
            return message.starts_with("The time budget is used up; the last fit ends");
        }));
    }
}

TEST_CASE("A round of the last fit that fails leaves the fit of the round before",
          "[plate_solver]") {
    // Every star that the catalogue has lies on one of two upright lines: that determines a plane
    // without distortion, but not the second order, which 18 pairs would carry.
    const WorldCoordinates truth =
        WorldCoordinates::from_pointing({150.0, 30.0}, 640, 480, 2.0, 10.0, false);
    std::vector<starbench::CatalogueSource> sky;
    starbench::StarMeasurement stars;
    stars.width = 640;
    stars.height = 480;
    stars.median_elongation = 1.0;
    const auto add_star = [&](double x, double y) {
        starbench::MeasuredStar star;
        star.x = x;
        star.y = y;
        star.elongation = 1.0;
        stars.stars.push_back(star);
    };
    // A star of the image whose catalogue star lies further from the middle by some pixels.
    const auto add_pair = [&](double x, double from_middle, double further) {
        add_star(x, 240.0 + from_middle);
        starbench::CatalogueSource source;
        source.source_id = static_cast<std::int64_t>(sky.size()) + 1;
        source.position =
            truth.pixel_to_sky({x, 240.0 + from_middle + std::copysign(further, from_middle)});
        source.g = 8.0F + 0.1F * static_cast<float>(sky.size());
        sky.push_back(source);
    };
    // The search finds its solution with the twelve near the middle.
    const std::vector<double> inner{-118.0, -97.0, -61.0, -33.0, 12.0,  45.0,
                                    70.0,   88.0,  109.0, -80.0, -15.0, 121.0};
    for (std::size_t i = 0; i < inner.size(); ++i) {
        add_pair(i % 2 == 0 ? 130.0 : 470.0, inner[i], 0.0);
    }
    // Spots that the catalogue lacks fill the 40 stars the search takes from the image.
    for (int i = 0; i < 28; ++i) {
        add_star(200.0 + 7.0 * i, 30.0 + std::fmod(157.0 * i, 420.0));
    }
    // The first round of the last fit adds five further out. Its solution brings the outermost
    // star within reach, and the second round fails with 18 pairs.
    add_pair(130.0, -170.0, 1.6);
    add_pair(470.0, -185.0, 1.6);
    add_pair(130.0, 165.0, 1.6);
    add_pair(470.0, 180.0, 1.6);
    add_pair(130.0, 190.0, 1.6);
    add_pair(470.0, 225.0, 2.4);

    PlateSolveHint hint;
    hint.centre = SkyPosition{150.0, 30.0};
    hint.pixel_scale = 2.0;
    PlateSolveOptions options;
    options.reference_stars = 20;
    std::size_t most_paired = 0;
    PlateSolveLimits limits;
    limits.search_radius = 0.1;
    limits.figures = [&](const starbench::PlateSolveProgress& figures) {
        most_paired = std::max(most_paired, figures.matched);
    };
    const PlateSolveResult result =
        starbench::solve_plate(stars, hint, MemoryCatalogue(sky), limits, options);
    INFO(result.message);
    REQUIRE(result.solved());
    CHECK(most_paired == 18);
    CHECK(result.solution->matches.size() == 17);
    CHECK(result.solution->distortion_order == 0);
}

TEST_CASE("The pixel scale of optics and the status identifiers", "[plate_solver]") {
    CHECK(starbench::pixel_scale_of(1016.0, 3.76) == Catch::Approx(0.76334).epsilon(1e-4));
    CHECK(starbench::plate_solve_status_identifier(PlateSolveStatus::out_of_time) == "out_of_time");
    CHECK(starbench::plate_solve_status_identifier(PlateSolveStatus::no_catalogue) ==
          "no_catalogue");
}

TEST_CASE("A wide plate must converge before its constant terms are dropped", "[plate_solver]") {
    for (double scale : {30.0, 120.0, 600.0, 650.0}) {
        CAPTURE(scale);
        std::vector<starbench::detail::FitPair> pairs;
        for (int y = -4; y <= 4; ++y) {
            for (int x = -5; x <= 5; ++x) {
                pairs.push_back(
                    {{500.0 + 100 * x, 400.0 + 100 * y},
                     starbench::detail::from_tangent_coordinates(
                         {30.0, 15.0}, x * 100.0 * scale / 3600.0, y * 100.0 * scale / 3600.0)});
            }
        }
        std::string problem;
        const auto fit =
            starbench::detail::fit_plate(pairs, {500, 400}, {31, 16}, 0, 1000, 800, &problem);
        if (scale == 650.0) {
            CHECK_FALSE(fit);
            CHECK_THAT(problem, ContainsSubstring("did not converge"));
        } else {
            REQUIRE(fit);
            // On this symmetric grid the linear fit's constant is the mean projected
            // position. Check the reference at the first qualifying round (6, 7 or 115).
            const int rounds = scale == 30.0 ? 6 : scale == 120.0 ? 7 : 115;
            starbench::SkyPosition expected{31, 16};
            for (int round = 1; round < rounds; ++round) {
                double xi = 0.0;
                double eta = 0.0;
                for (const auto& pair : pairs) {
                    const auto plane = starbench::detail::tangent_coordinates(expected, pair.sky);
                    REQUIRE(plane);
                    xi += (*plane)[0];
                    eta += (*plane)[1];
                }
                const double count = static_cast<double>(pairs.size());
                expected =
                    starbench::detail::from_tangent_coordinates(expected, xi / count, eta / count);
            }
            CHECK(std::abs(fit->coordinates.reference.ra - expected.ra) < 1e-12);
            CHECK(std::abs(fit->coordinates.reference.dec - expected.dec) < 1e-12);
        }
    }
}

TEST_CASE("A failed recentring is reported if later fields give no match", "[plate_solver]") {
    const bool later_match = GENERATE(false, true);
    starbench::StarMeasurement stars;
    stars.width = stars.height = 1000;
    PlateSolveHint hint;
    hint.centre = SkyPosition{30.0, 15.0};
    hint.pixel_scale = 500.0;
    hint.scale_factors = {0.1};
    std::vector<starbench::CatalogueSource> sky;
    // Two strips far from the centre of a wide field, with a small pointing error.
    for (int i = 1; i <= 20; ++i) {
        const double x = (i % 2 ? 414.0 : -414.0) + 4.0 * std::sin(3.2 * i);
        const double y = 300.0 * std::cos(5.4 * i);
        starbench::MeasuredStar star;
        star.x = 500.0 + x;
        star.y = 500.0 + y;
        stars.stars.push_back(star);
        const auto position = starbench::detail::from_tangent_coordinates(
            {30.02, 15.0}, x * 500.0 / 3600.0, y * 500.0 / 3600.0);
        sky.push_back(starbench::test::make_source(position, 4.0F, i));
        if (later_match) {
            const auto inner = starbench::detail::from_tangent_coordinates(
                *hint.centre, x * 50.0 / 3600.0, y * 50.0 / 3600.0);
            sky.push_back(starbench::test::make_source(inner, 5.0F, 20 + i));
        }
    }
    const auto result = starbench::solve_plate(stars, hint, MemoryCatalogue(sky));
    CHECK(result.fields_tried == 2);
    if (later_match) {
        CHECK(result.solved());
        CHECK_THAT(result.message, !ContainsSubstring("did not converge"));
    } else {
        CHECK(result.status == PlateSolveStatus::no_match);
        CHECK_THAT(result.message, ContainsSubstring("did not converge"));
    }
}

TEST_CASE("Rounding in a high-order fit need not prevent recentring", "[plate_solver]") {
    // All the stars lie to one side of the reference. The constant is an extrapolation.
    for (double scale : {30.0, 120.0, 450.0, 600.0}) {
        CAPTURE(scale);
        const int density = scale < 450.0 ? 1 : 4;
        std::vector<starbench::detail::FitPair> pairs;
        for (int y = -4 * density; y <= 4 * density; ++y) {
            for (int x = density; x <= 8 * density; ++x) {
                const double u = x * 60.0 / density;
                const double v = y * 100.0 / density;
                pairs.push_back({{500.0 + u, 400.0 + v},
                                 starbench::detail::from_tangent_coordinates(
                                     {30.0, 15.0}, u * scale / 3600.0, v * scale / 3600.0)});
            }
        }
        std::string problem;
        const auto fit =
            starbench::detail::fit_plate(pairs, {500, 400}, {31, 16}, 5, 1000, 800, &problem);
        INFO(problem);
        REQUIRE(fit);
        CHECK(fit->order == 5);
        // The extrapolated reference is within a millionth of a pixel of the truth.
        const double pixel = scale / 3600.0;
        CHECK(std::abs(fit->coordinates.reference.ra - 30.0) / pixel < 1e-6);
        CHECK(std::abs(fit->coordinates.reference.dec - 15.0) / pixel < 1e-6);
    }
}
