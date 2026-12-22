// SPDX-License-Identifier: GPL-3.0-or-later

// Blind solving (starbench/blind_solver.h) and the plate solver's use of it
// (PlateSolveLimits::blind): first with blind solvers of the tests, which put a synthetic field
// (plate_test_support.h) where its truth is, somewhere else or nowhere, so that the modes, the
// solution around the blind solver's position, the narrowing of its fields, the time it gets,
// cancellation and the messages are checked without a program; then Skyshot itself, played by
// the fake tool (fake_external_tool.cpp): when it is unavailable, the command line and the stars
// it is given, and how its answers are read. No test uses the network or a real Skyshot.

#include "catalogue_test_support.h"
#include "external_test_support.h"
#include "plate_test_support.h"
#include "test_support.h"

#include "external/json.h"

#include <starbench/blind_solver.h>
#include <starbench/external_tools.h>
#include <starbench/plate_solver.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::BlindPosition;
using starbench::BlindSolveMode;
using starbench::BlindSolveRequest;
using starbench::BlindSolveResult;
using starbench::BlindSolveStatus;
using starbench::PlateSolveHint;
using starbench::PlateSolveLimits;
using starbench::PlateSolveResult;
using starbench::PlateSolveStatus;
using starbench::SkyPosition;
using starbench::StarMeasurement;
using starbench::test::FakeTool;
using starbench::test::FieldSpec;
using starbench::test::make_field;
using starbench::test::MemoryCatalogue;
using starbench::test::pixel_error;

namespace {

/// A blind solver of the test: gives the position it was made with (or nothing), and keeps what
/// it was asked.
struct StandIn {
    std::optional<BlindPosition> position;
    BlindSolveStatus status = BlindSolveStatus::not_found;
    std::string message = "the stand-in found nothing";
    int calls = 0;
    std::optional<BlindSolveRequest> request;
    std::size_t stars = 0;

    starbench::BlindSolver solver() {
        return [this](const StarMeasurement& measured, const BlindSolveRequest& asked) {
            ++calls;
            request = asked;
            stars = measured.stars.size();
            BlindSolveResult result;
            if (position) {
                result.status = BlindSolveStatus::found;
                result.position = position;
                result.message = "found";
            } else {
                result.status = status;
                result.message = message;
            }
            return result;
        };
    }
};

/// The position of a field as a blind solver would give it: its centre moved by offset degrees
/// to the north and its scale times factor.
BlindPosition position_of(const FieldSpec& spec, double offset = 0.01, double factor = 1.01) {
    BlindPosition position;
    position.centre = {spec.centre.ra, spec.centre.dec + offset};
    position.pixel_scale = spec.scale * factor;
    position.field_width = static_cast<double>(spec.width) * spec.scale / 3600.0;
    position.matched = 50;
    position.solver = "Stand-in 1.0";
    return position;
}

PlateSolveLimits limits_with(StandIn& stand_in, BlindSolveMode mode) {
    PlateSolveLimits limits;
    limits.blind = mode;
    limits.blind_solver = stand_in.solver();
    return limits;
}

std::string text_of_file(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

/// While it exists: the folder of Skyshot's index is the given one, its environment variable
/// unset; both restored at the end.
class IndexOfTest {
  public:
    explicit IndexOfTest(const std::filesystem::path& folder)
        : setting_(starbench::skyshot_index_setting()),
          environment_(starbench::test::environment("STARBENCH_SKYSHOT_INDEX")) {
        starbench::test::unset_environment("STARBENCH_SKYSHOT_INDEX");
        starbench::set_skyshot_index(folder);
    }
    IndexOfTest(const IndexOfTest&) = delete;
    IndexOfTest& operator=(const IndexOfTest&) = delete;
    IndexOfTest(IndexOfTest&&) = delete;
    IndexOfTest& operator=(IndexOfTest&&) = delete;
    ~IndexOfTest() {
        starbench::set_skyshot_index(setting_);
        if (!environment_.empty()) {
            starbench::test::set_environment("STARBENCH_SKYSHOT_INDEX", environment_);
        }
    }

  private:
    std::filesystem::path setting_;
    std::string environment_;
};

/// Stars of a small field, for Skyshot.
StarMeasurement some_stars() {
    FieldSpec spec;
    spec.image_stars = 300;
    const auto field = make_field(spec);
    return starbench::measure_stars(field.image);
}

} // namespace

// --- The modes ---------------------------------------------------------------------------------

TEST_CASE("blind solving: without a centre, the field at the blind solver's position is solved",
          "[blind_solver]") {
    FieldSpec spec;
    spec.rotation = 33.0;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    stand_in.position = position_of(spec, 0.02, 1.03);
    const PlateSolveResult result =
        starbench::solve_plate(field.image, PlateSolveHint{}, catalogue,
                               limits_with(stand_in, BlindSolveMode::when_needed));
    INFO(result.message);
    REQUIRE(result.solved());
    CHECK(stand_in.calls == 1);
    CHECK(stand_in.stars == result.detected_stars);
    // Without a scale in the hint, the fields the blind solver considers are not narrowed.
    REQUIRE(stand_in.request);
    CHECK_FALSE(stand_in.request->least_field);
    CHECK_FALSE(stand_in.request->most_field);
    CHECK(stand_in.request->deadline <= PlateSolveLimits{}.blind_deadline);
    CHECK(stand_in.request->deadline > std::chrono::milliseconds::zero());
    // The solution is the plate solver's own, as with a good hint.
    const starbench::PlateSolution& solution = *result.solution;
    CHECK(pixel_error(solution.coordinates, field.truth, spec.width, spec.height) < 0.25);
    CHECK(std::abs(solution.pixel_scale / spec.scale - 1.0) < 1e-4);
    CHECK(solution.matches.size() >= 40);
    // No centre was given, so there is no offset from it; nor a scale.
    CHECK(std::isnan(solution.hint_offset));
    CHECK(std::isnan(solution.hint_scale_ratio));
    REQUIRE(result.blind);
    CHECK(result.blind->solver == "Stand-in 1.0");
    CHECK(result.blind_problem.empty());
    CHECK(result.fields_tried == 1);
    CHECK_THAT(result.message, ContainsSubstring("around the position that Stand-in 1.0 found"));
}

TEST_CASE("blind solving: when needed, a centre too far off is replaced by the blind solver's",
          "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    stand_in.position = position_of(spec);
    PlateSolveHint hint;
    hint.centre = SkyPosition{spec.centre.ra, spec.centre.dec - 3.0};
    hint.pixel_scale = spec.scale;
    PlateSolveLimits limits = limits_with(stand_in, BlindSolveMode::when_needed);
    limits.search_radius = 0.3;
    const PlateSolveResult result = starbench::solve_plate(field.image, hint, catalogue, limits);
    INFO(result.message);
    REQUIRE(result.solved());
    CHECK(stand_in.calls == 1);
    REQUIRE(result.blind);
    // The search around the hint counts with the field at the blind solver's position.
    CHECK(result.fields_tried > 1);
    CHECK(result.solution->hint_offset == Catch::Approx(3.0).margin(0.01));
    CHECK(result.solution->hint_scale_ratio == Catch::Approx(1.0).margin(1e-3));
    // The hint's scale narrows the fields the blind solver considers, 1.5 times either way.
    REQUIRE(stand_in.request);
    const double width = static_cast<double>(spec.width) * spec.scale / 3600.0;
    REQUIRE(stand_in.request->least_field);
    REQUIRE(stand_in.request->most_field);
    CHECK(*stand_in.request->least_field == Catch::Approx(width / 1.5));
    CHECK(*stand_in.request->most_field == Catch::Approx(width * 1.5));
}

TEST_CASE("blind solving: a hint outside the local catalogue still allows a blind solve",
          "[blind_solver]") {
    const FieldSpec spec;
    const auto field = make_field(spec);
    MemoryCatalogue catalogue(field.sky);
    catalogue.before_query = [&](const starbench::ConeQuery& query) {
        if (query.centre.dec < spec.centre.dec - 1.0) {
            throw starbench::CatalogueError("Outside local coverage");
        }
    };
    PlateSolveHint hint;
    hint.centre = SkyPosition{spec.centre.ra, spec.centre.dec - 3.0};
    hint.pixel_scale = spec.scale;
    StandIn stand_in;
    PlateSolveLimits limits = limits_with(stand_in, BlindSolveMode::when_needed);
    limits.search_radius = 0.3;
    SECTION("the true field is covered") {
        stand_in.position = position_of(spec);
        const auto result = starbench::solve_plate(field.image, hint, catalogue, limits);
        INFO(result.message);
        REQUIRE(result.solved());
        CHECK(result.blind);
        CHECK(result.catalogue_queries > 1);
    }
    SECTION("without a blind position keep the catalogue error") {
        const auto result = starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::no_catalogue);
        CHECK_THAT(result.message, ContainsSubstring("Outside local coverage"));
        CHECK(result.blind_problem == stand_in.message);
    }
    CHECK(stand_in.calls == 1);
}

TEST_CASE("blind solving: when needed, a good centre does not ask the blind solver",
          "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    stand_in.position = position_of(spec);
    PlateSolveHint hint;
    hint.centre = spec.centre;
    hint.pixel_scale = spec.scale;
    const PlateSolveResult result = starbench::solve_plate(
        field.image, hint, catalogue, limits_with(stand_in, BlindSolveMode::when_needed));
    REQUIRE(result.solved());
    CHECK(stand_in.calls == 0);
    CHECK_FALSE(result.blind);
    CHECK(result.solution->hint_offset < 0.01);
}

TEST_CASE("blind solving: always asks the blind solver first, and searches the hint after it "
          "found nothing",
          "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    PlateSolveHint hint;
    hint.centre = SkyPosition{spec.centre.ra, spec.centre.dec + 0.2};
    hint.pixel_scale = spec.scale;
    SECTION("found") {
        StandIn stand_in;
        stand_in.position = position_of(spec);
        const PlateSolveResult result = starbench::solve_plate(
            field.image, hint, catalogue, limits_with(stand_in, BlindSolveMode::always));
        REQUIRE(result.solved());
        CHECK(stand_in.calls == 1);
        REQUIRE(result.blind);
        CHECK(result.fields_tried == 1);
        CHECK(result.solution->hint_offset == Catch::Approx(0.2).margin(0.01));
    }
    SECTION("nothing found") {
        StandIn stand_in;
        const PlateSolveResult result = starbench::solve_plate(
            field.image, hint, catalogue, limits_with(stand_in, BlindSolveMode::always));
        INFO(result.message);
        REQUIRE(result.solved());
        CHECK(stand_in.calls == 1);
        CHECK_FALSE(result.blind);
        CHECK(result.blind_problem == "the stand-in found nothing");
    }
}

TEST_CASE("blind solving: off never asks the blind solver", "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    stand_in.position = position_of(spec);
    const PlateSolveResult result = starbench::solve_plate(
        field.image, PlateSolveHint{}, catalogue, limits_with(stand_in, BlindSolveMode::off));
    CHECK(result.status == PlateSolveStatus::no_hint);
    CHECK(stand_in.calls == 0);
    CHECK_FALSE(result.blind);
    CHECK(result.blind_problem.empty());
    CHECK_THAT(result.message, ContainsSubstring("no centre to search around was given"));
}

// --- Failures ----------------------------------------------------------------------------------

TEST_CASE("blind solving: what a run says when the blind solver gives nothing", "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    stand_in.status = BlindSolveStatus::unavailable;
    stand_in.message = "Skyshot was not found";
    SECTION("without a centre") {
        const PlateSolveResult result =
            starbench::solve_plate(field.image, PlateSolveHint{}, catalogue,
                                   limits_with(stand_in, BlindSolveMode::when_needed));
        CHECK(result.status == PlateSolveStatus::no_hint);
        CHECK(result.blind_problem == "Skyshot was not found");
        CHECK_THAT(result.message, ContainsSubstring("no centre to search around was given"));
        CHECK_THAT(result.message,
                   ContainsSubstring("the blind solver gave none: Skyshot was not found"));
    }
    SECTION("after a search around a centre that found nothing") {
        PlateSolveHint hint;
        hint.centre = SkyPosition{spec.centre.ra + 20.0, spec.centre.dec};
        hint.pixel_scale = spec.scale;
        PlateSolveLimits limits = limits_with(stand_in, BlindSolveMode::when_needed);
        limits.search_radius = 0.0;
        const PlateSolveResult result =
            starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::no_match);
        CHECK(stand_in.calls == 1);
        CHECK_THAT(result.message, ContainsSubstring("no match within"));
        CHECK_THAT(result.message,
                   ContainsSubstring("the blind solver found no position either: Skyshot was "
                                     "not found"));
    }
}

TEST_CASE("blind solving: a position the catalogue does not confirm is no solution",
          "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    // Half a degree off: within the catalogue's sky, but another field than the image's.
    stand_in.position = position_of(spec, 0.5, 1.0);
    const PlateSolveResult result =
        starbench::solve_plate(field.image, PlateSolveHint{}, catalogue,
                               limits_with(stand_in, BlindSolveMode::when_needed));
    CHECK(result.status == PlateSolveStatus::no_match);
    REQUIRE(result.blind);
    CHECK_THAT(result.message, ContainsSubstring("Stand-in 1.0 placed the image at RA 150.0000, "
                                                 "Dec 30.5000 degrees"));
    CHECK_THAT(result.message, ContainsSubstring("did not match"));
}

TEST_CASE("blind solving: cancelled while the blind solver runs", "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    std::atomic<bool> cancel{false};
    PlateSolveLimits limits;
    limits.blind = BlindSolveMode::when_needed;
    limits.cancel = &cancel;
    limits.blind_solver = [&cancel](const StarMeasurement&, const BlindSolveRequest& request) {
        CHECK(request.cancel == &cancel);
        cancel = true;
        return BlindSolveResult{BlindSolveStatus::cancelled, "cancelled", std::nullopt};
    };
    const PlateSolveResult result =
        starbench::solve_plate(field.image, PlateSolveHint{}, catalogue, limits);
    CHECK(result.status == PlateSolveStatus::cancelled);
    CHECK_FALSE(result.blind);
}

TEST_CASE("blind solving: the blind solver gets what is left of the time budget",
          "[blind_solver]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    StandIn stand_in;
    PlateSolveLimits limits = limits_with(stand_in, BlindSolveMode::when_needed);
    limits.time_budget = std::chrono::seconds(5);
    limits.blind_deadline = std::chrono::seconds(30);
    static_cast<void>(starbench::solve_plate(field.image, PlateSolveHint{}, catalogue, limits));
    REQUIRE(stand_in.request);
    CHECK(stand_in.request->deadline <= std::chrono::seconds(5));
    CHECK(stand_in.request->deadline > std::chrono::seconds(4));
    limits.blind_deadline = std::chrono::milliseconds(-1);
    CHECK_THROWS_AS(starbench::solve_plate(field.image, PlateSolveHint{}, catalogue, limits),
                    starbench::ParameterError);
}

TEST_CASE("blind solving: an exhausted budget never starts another search", "[blind_solver]") {
    const FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    PlateSolveHint hint;
    hint.centre = spec.centre;
    hint.pixel_scale = spec.scale;
    auto now = std::chrono::steady_clock::time_point{};
    PlateSolveLimits limits;
    limits.clock = [&] { return now; };
    limits.time_budget = std::chrono::seconds(1);
    limits.blind = BlindSolveMode::always;
    BlindSolveResult answer{BlindSolveStatus::not_found, "timeout", std::nullopt};
    int calls = 0;
    limits.blind_solver = [&](const StarMeasurement&, const BlindSolveRequest& request) {
        ++calls;
        now += request.deadline;
        return answer;
    };
    SECTION("no fallback to a good hint") {}
    SECTION("no refinement of a blind position") {
        answer = {BlindSolveStatus::found, "found", position_of(spec)};
    }
    SECTION("no hint either") { hint.centre.reset(); }
    SECTION("the budget runs out before the blind solver starts") {
        limits.progress = [&](std::string_view) { now += limits.time_budget; };
        const auto result = starbench::solve_plate(field.image, hint, catalogue, limits);
        CHECK(result.status == PlateSolveStatus::out_of_time);
        CHECK(calls == 0);
        CHECK(catalogue.queries() == 0);
        return;
    }
    SECTION("a zero budget still means unlimited") {
        limits.time_budget = std::chrono::seconds::zero();
        CHECK(starbench::solve_plate(field.image, hint, catalogue, limits).solved());
        CHECK(calls == 1);
        return;
    }
    const auto result = starbench::solve_plate(field.image, hint, catalogue, limits);
    CHECK(result.status == PlateSolveStatus::out_of_time);
    CHECK(calls == 1);
    CHECK(catalogue.queries() == 0);
    CHECK(result.blind.has_value() == answer.position.has_value());
    if (!answer.position) {
        CHECK(result.blind_problem == answer.message);
    }
}

TEST_CASE("blind solving: the identifiers of the modes", "[blind_solver]") {
    for (const BlindSolveMode mode :
         {BlindSolveMode::off, BlindSolveMode::when_needed, BlindSolveMode::always}) {
        CHECK(starbench::blind_solve_mode_from(starbench::blind_solve_mode_identifier(mode)) ==
              mode);
    }
    CHECK_FALSE(starbench::blind_solve_mode_from("sometimes"));
    CHECK(starbench::blind_solve_status_identifier(BlindSolveStatus::not_found) == "not_found");
}

// --- Skyshot -----------------------------------------------------------------------------------

TEST_CASE("Skyshot: unavailable without its program or its index", "[blind_solver][external]") {
    const StarMeasurement stars = some_stars();
    starbench::test::unset_environment("STARBENCH_SKYSHOT");
    starbench::set_external_tool_path("skyshot", {});
    {
        const IndexOfTest index(starbench::test::fresh_directory("skyshot-index"));
        const auto reason = starbench::skyshot_unavailable_reason();
        REQUIRE(reason);
        CHECK_THAT(*reason, ContainsSubstring("Skyshot was not found"));
        const BlindSolveResult result = starbench::skyshot_blind_solve(stars, {});
        CHECK(result.status == BlindSolveStatus::unavailable);
        CHECK(result.message == *reason);
    }
    const FakeTool tool("skyshot", "skyshot-no-index");
    {
        const IndexOfTest index({});
        const auto reason = starbench::skyshot_unavailable_reason();
        REQUIRE(reason);
        CHECK_THAT(*reason, ContainsSubstring("No folder of Skyshot's index is set"));
        CHECK_THAT(*reason, ContainsSubstring("STARBENCH_SKYSHOT_INDEX"));
        CHECK_THAT(*reason, ContainsSubstring("--skyshot-index"));
    }
    {
        const IndexOfTest index(tool.notes_directory() / "nothing here");
        const auto reason = starbench::skyshot_unavailable_reason();
        REQUIRE(reason);
        CHECK_THAT(*reason, ContainsSubstring("does not exist or is not a folder"));
    }
    {
        const IndexOfTest index({});
        starbench::test::set_environment("STARBENCH_SKYSHOT_INDEX",
                                         tool.notes_directory().string());
        CHECK(starbench::skyshot_index() == tool.notes_directory());
        CHECK_FALSE(starbench::skyshot_unavailable_reason());
        starbench::test::unset_environment("STARBENCH_SKYSHOT_INDEX");
    }
}

TEST_CASE("Skyshot: a relative index is resolved before changing directories",
          "[blind_solver][external]") {
    FakeTool tool("skyshot", "skyshot-relative-index");
    const IndexOfTest index(".");
    const auto args = tool.notes_directory() / "args";
    tool.set_options("args=" + args.string() + ",position=150.25:-30.5:2.125");
    const auto result = starbench::skyshot_blind_solve(some_stars(), {});
    INFO(result.message);
    REQUIRE(result.status == BlindSolveStatus::found);
    const auto arguments = starbench::test::file_lines(args);
    REQUIRE(arguments.size() >= 4);
    REQUIRE(arguments[2] == "--index");
    const std::filesystem::path passed(arguments[3]);
    REQUIRE(passed.is_absolute());
    CHECK(std::filesystem::equivalent(passed, std::filesystem::current_path()));
}

TEST_CASE("Skyshot: its command line, the stars it is given and its position",
          "[blind_solver][external]") {
    const StarMeasurement stars = some_stars();
    REQUIRE(stars.stars.size() > 20);
    FakeTool tool("skyshot", "skyshot-found");
    const std::filesystem::path index = tool.notes_directory() / "index";
    std::filesystem::create_directories(index);
    const IndexOfTest of_test(index);
    const std::filesystem::path given = tool.notes_directory() / "stars.json";
    tool.set_options("args=" + (tool.notes_directory() / "args").string() +
                     ",stars=" + given.string() + ",position=150.25:-30.5:2.125");
    BlindSolveRequest request;
    request.deadline = std::chrono::milliseconds(2500);
    request.least_field = 0.25;
    request.most_field = 0.5;
    std::vector<std::string> said;
    request.progress = [&said](std::string_view line) { said.emplace_back(line); };
    const BlindSolveResult result = starbench::skyshot_blind_solve(stars, request);
    INFO(result.message);
    REQUIRE(result.status == BlindSolveStatus::found);
    REQUIRE(result.position);
    CHECK(result.position->centre.ra == 150.25);
    CHECK(result.position->centre.dec == -30.5);
    CHECK(result.position->pixel_scale == 2.125);
    CHECK(result.position->field_width == 0.4);
    CHECK(result.position->matched == 77);
    // The fake tool's version command says 9.9.9.
    CHECK(result.position->solver == "Skyshot 9.9.9");
    CHECK_FALSE(said.empty());
    // The command line.
    const std::vector<std::string> arguments =
        starbench::test::file_lines(tool.notes_directory() / "args");
    REQUIRE(arguments.size() == 10);
    CHECK(arguments[0] == "solve");
    CHECK(arguments[1].ends_with("stars.json"));
    CHECK(arguments[2] == "--index");
    CHECK(std::filesystem::path(arguments[3]) == index);
    CHECK(arguments[4] == "--deadline-ms");
    CHECK(arguments[5] == "2500");
    CHECK(arguments[6] == "--min-fov");
    CHECK(arguments[7] == "0.25");
    CHECK(arguments[8] == "--max-fov");
    CHECK(arguments[9] == "0.5");
    // The stars: a StarField document with the measured stars, brightest first.
    const auto document = starbench::detail::parse_json(text_of_file(given));
    REQUIRE(document);
    CHECK(document->member("width")->number() == static_cast<double>(stars.width));
    CHECK(document->member("height")->number() == static_cast<double>(stars.height));
    const auto* list = document->member("stars")->array();
    REQUIRE(list != nullptr);
    CHECK(list->size() == std::min(stars.stars.size(), starbench::most_blind_stars));
    const auto& first = list->front();
    CHECK(first.member("x")->number() == stars.stars.front().x);
    CHECK(first.member("y")->number() == stars.stars.front().y);
    CHECK(first.member("flux")->number() == stars.stars.front().flux);
    for (const auto& star : *list) {
        const auto sigma = star.member("sigma")->number();
        REQUIRE(sigma);
        CHECK(*sigma >= 0.05);
        CHECK(*sigma <= 2.0);
    }
    // The exchange folder is gone.
    CHECK(std::filesystem::is_empty(tool.exchange_directory()));
}

TEST_CASE("Skyshot: how its failures are read", "[blind_solver][external]") {
    const StarMeasurement stars = some_stars();
    FakeTool tool("skyshot", "skyshot-failures");
    const IndexOfTest index(tool.notes_directory());
    const auto with = [&](const std::string& options) {
        tool.set_options(options);
        return starbench::skyshot_blind_solve(stars, {});
    };
    SECTION("nothing found") {
        const BlindSolveResult result = with("");
        CHECK(result.status == BlindSolveStatus::not_found);
        CHECK_THAT(result.message, ContainsSubstring("it found no position for the stars"));
    }
    SECTION("two positions") {
        const BlindSolveResult result = with("status=ambiguous,position=1:2:3");
        CHECK(result.status == BlindSolveStatus::not_found);
        CHECK_THAT(result.message, ContainsSubstring("two positions"));
    }
    SECTION("its index cannot be opened") {
        const BlindSolveResult result = with("fail=2");
        CHECK(result.status == BlindSolveStatus::failed);
        CHECK_THAT(result.message, ContainsSubstring("exit code 2"));
        CHECK_THAT(result.message, ContainsSubstring("the index could not be opened"));
    }
    SECTION("an answer that is no JSON") {
        const BlindSolveResult result = with("garbage");
        CHECK(result.status == BlindSolveStatus::failed);
        CHECK_THAT(result.message, ContainsSubstring("schema_version 1"));
    }
    SECTION("a position without a valid declination") {
        const BlindSolveResult result = with("position=10:95:2");
        CHECK(result.status == BlindSolveStatus::failed);
        CHECK_THAT(result.message, ContainsSubstring("without a valid centre and scale"));
    }
    SECTION("cancelled") {
        std::atomic<bool> cancel{true};
        tool.set_options("sleep=10000,position=1:2:3");
        BlindSolveRequest request;
        request.cancel = &cancel;
        const BlindSolveResult result = starbench::skyshot_blind_solve(stars, request);
        CHECK(result.status == BlindSolveStatus::cancelled);
    }
    CHECK(std::filesystem::is_empty(tool.exchange_directory()));
}

TEST_CASE("Skyshot: a plate solve without a centre, from end to end", "[blind_solver][external]") {
    FieldSpec spec;
    const auto field = make_field(spec);
    const MemoryCatalogue catalogue(field.sky);
    FakeTool tool("skyshot", "skyshot-solve");
    const IndexOfTest index(tool.notes_directory());
    std::ostringstream position;
    position.imbue(std::locale::classic());
    position.precision(17);
    position << "position=" << spec.centre.ra << ':' << spec.centre.dec + 0.01 << ':'
             << spec.scale * 1.02;
    tool.set_options(position.str());
    PlateSolveLimits limits;
    limits.blind = BlindSolveMode::when_needed;
    const PlateSolveResult result =
        starbench::solve_plate(field.image, PlateSolveHint{}, catalogue, limits);
    INFO(result.message);
    REQUIRE(result.solved());
    REQUIRE(result.blind);
    CHECK(result.blind->solver.starts_with("Skyshot"));
    CHECK(pixel_error(result.solution->coordinates, field.truth, spec.width, spec.height) < 0.25);
}
