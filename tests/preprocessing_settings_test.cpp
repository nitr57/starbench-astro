// SPDX-License-Identifier: GPL-3.0-or-later

// The settings of preprocessing (preprocessing_settings.h): own settings of a scope over the
// settings of all, the presets; the arrangement as a file (preprocessing_arrangement.h): a round
// trip and the refusal of the format the earlier Preprocessing window wrote; and the measures and
// rules of Frame Review in the engine (frame_review_rules.h).

#include "test_support.h"

#include <starbench/frame_review_rules.h>
#include <starbench/image.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_settings.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::preprocessing::Arrangement;
using starbench::preprocessing::ArrangementError;
using starbench::preprocessing::Preset;
using starbench::preprocessing::ProcessId;
using starbench::preprocessing::ProcessSettings;
using starbench::preprocessing::Scope;
using starbench::preprocessing::ScopeKind;

TEST_CASE("Own settings of a scope hold over the settings of all",
          "[preprocessing][preprocessing_settings]") {
    ProcessSettings settings(ProcessId::integration);
    settings.all.set_from_text("sigma_low", "3");
    settings.own_settings(Scope{ScopeKind::target, "m31"}).values["sigma_low"] = "3.5";
    settings.own_settings(Scope{ScopeKind::stack, "m31|L|60"}).values["sigma_low"] = "5";
    settings.own_settings(Scope{ScopeKind::stack, "m31|R|60"}).on = false;
    const std::vector<Scope> l{{ScopeKind::target, "m31"}, {ScopeKind::stack, "m31|L|60"}};
    const std::vector<Scope> r{{ScopeKind::target, "m31"}, {ScopeKind::stack, "m31|R|60"}};
    const std::vector<Scope> other{{ScopeKind::target, "m42"}, {ScopeKind::stack, "m42|L|60"}};
    CHECK(effective(settings, l).to_text("sigma_low") == "5");
    CHECK(effective(settings, r).to_text("sigma_low") == "3.5");
    CHECK(effective(settings, other).to_text("sigma_low") == "3");
    CHECK(effective_on(settings, l));
    CHECK_FALSE(effective_on(settings, r));
    // The scopes a process takes own settings for.
    CHECK(starbench::preprocessing::scope_kinds_of(ProcessId::masters) ==
          std::vector<ScopeKind>{ScopeKind::kind, ScopeKind::group});
    CHECK(starbench::preprocessing::scope_kinds_of(ProcessId::integration) ==
          std::vector<ScopeKind>{ScopeKind::stack});
    CHECK(starbench::preprocessing::scope_kinds_of(ProcessId::star_alignment) ==
          std::vector<ScopeKind>{ScopeKind::target});
    // A value that does not fit.
    settings.own_settings(Scope{ScopeKind::stack, "m31|L|60"}).values["sigma_low"] = "many";
    CHECK_THROWS_AS(effective(settings, l), starbench::ParameterError);
    // Every process has an identifier and a declaration.
    for (const ProcessId process : starbench::preprocessing::all_process_ids()) {
        const auto identifier = starbench::preprocessing::process_identifier(process);
        CHECK(starbench::preprocessing::process_from_identifier(identifier) == process);
        CHECK_NOTHROW(starbench::preprocessing::process_declaration(process));
    }
}

TEST_CASE("The presets of preprocessing differ where they say",
          "[preprocessing][preprocessing_settings]") {
    using starbench::preprocessing::preset_settings;
    const auto quick = preset_settings(Preset::quick);
    const auto balanced = preset_settings(Preset::balanced);
    const auto thorough = preset_settings(Preset::thorough);
    CHECK(starbench::preprocessing::Settings{} == balanced);
    const auto text = [](const starbench::preprocessing::Settings& settings, ProcessId process,
                         const char* name) { return settings.of(process).all.to_text(name); };
    CHECK(text(quick, ProcessId::debayer, "method") == "bilinear");
    CHECK(text(balanced, ProcessId::debayer, "method") == "rcd");
    CHECK(text(quick, ProcessId::star_alignment, "model") == "affine");
    CHECK(text(thorough, ProcessId::star_alignment, "distortion") == "true");
    CHECK(text(balanced, ProcessId::star_alignment, "distortion") == "false");
    CHECK(text(balanced, ProcessId::calibration, "dark_optimisation") == "automatic");
    CHECK(text(balanced, ProcessId::integration, "weights") == "psf_signal");
    CHECK_FALSE(quick.of(ProcessId::local_normalisation).on);
    CHECK(balanced.of(ProcessId::local_normalisation).on);
    CHECK_FALSE(thorough.of(ProcessId::drizzle_integration).on);
    for (const Preset preset : {Preset::quick, Preset::balanced, Preset::thorough}) {
        CHECK(
            starbench::preprocessing::preset_differences(preset_settings(preset), preset).empty());
        const auto name = starbench::preprocessing::preset_identifier(preset);
        CHECK(starbench::preprocessing::preset_from_identifier(name) == preset);
    }
    // Applying a preset over own settings keeps them.
    auto settings = balanced;
    settings.of(ProcessId::integration).own_settings(Scope{ScopeKind::stack, "s"}).values["x"] =
        "1";
    apply_preset(settings, Preset::quick);
    CHECK(settings.preset == Preset::quick);
    CHECK(settings.of(ProcessId::integration).find_own(Scope{ScopeKind::stack, "s"}) != nullptr);
    CHECK(starbench::preprocessing::preset_differences(settings, Preset::quick).empty());
    CHECK(starbench::preprocessing::preset_differences(settings, Preset::balanced).size() > 3);
}

TEST_CASE("An arrangement of preprocessing reads back as it was written",
          "[preprocessing][preprocessing_arrangement]") {
    Arrangement arrangement;
    arrangement.output_folder = "/data/out";
    arrangement.frames.push_back({"/data/lights/L_1.fits", std::nullopt, std::nullopt});
    arrangement.frames.push_back(
        {"/data/darks/master.xisf", starbench::preprocessing::FrameKind::dark, true});
    arrangement.frames.push_back(
        {"/data/flats/f\"1\".fits", starbench::preprocessing::FrameKind::flat, false});
    arrangement.recognition.path_before_header = true;
    arrangement.recognition.keywords = {"FOCUSPOS"};
    arrangement.grouping.keep_apart.push_back(
        {"ROTATOR", starbench::preprocessing::KeepApartScope::stacks});
    arrangement.grouping.group_exposure = {starbench::preprocessing::Tolerance::Kind::seconds, 2.0};
    arrangement.grouping.stack_exposure = {starbench::preprocessing::Tolerance::Kind::any, 0.0};
    arrangement.choices[{"group-l", starbench::preprocessing::Role::dark}] = "file:/data/dark.xisf";
    arrangement.choices[{"group-l", starbench::preprocessing::Role::bias}] = "";
    arrangement.targets["group-l"] = "Andromeda";
    arrangement.references["m31"] = "/data/lights/L_1.fits";
    arrangement.left_out = {"/data/lights/L_1.fits", "/data/lights/L_\"2\".fits"};
    arrangement.settings = starbench::preprocessing::preset_settings(Preset::thorough);
    arrangement.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    arrangement.settings.of(ProcessId::integration).all.set_from_text("sigma_low", "3.25");
    arrangement.settings.of(ProcessId::plate_solve).on = true;
    auto& own = arrangement.settings.of(ProcessId::calibration)
                    .own_settings(Scope{ScopeKind::group, "group-l"});
    own.on = true;
    own.values["output_pedestal"] = "50";
    arrangement.settings.of(ProcessId::frame_review)
        .own_settings(Scope{ScopeKind::stack, "m31|L|60"})
        .on = false;
    arrangement.run.existing = starbench::ExistingResults::replace;
    arrangement.run.intermediates = starbench::preprocessing::Intermediates::keep_all;
    arrangement.run.memory_budget = std::size_t{3072} << 20U;
    arrangement.run.format = starbench::FileFormat::xisf;

    const std::string json = starbench::preprocessing::arrangement_json(arrangement);
    CHECK_THAT(json, ContainsSubstring("\"version\": 2"));
    // Values of the preset are not written, those that differ are.
    CHECK_THAT(json, ContainsSubstring("\"sigma_low\": \"3.25\""));
    CHECK_THAT(json, ContainsSubstring("\"left_out\": ["));
    CHECK_THAT(json, ContainsSubstring("\"review\": \"true\""));
    // Nothing left out by hand writes no list.
    Arrangement none = arrangement;
    none.left_out.clear();
    CHECK(starbench::preprocessing::arrangement_json(none).find("left_out") == std::string::npos);
    CHECK_FALSE(json.find("\"method\": \"rcd\"") != std::string::npos);
    std::vector<std::string> remarks;
    const Arrangement back = starbench::preprocessing::parse_arrangement(json, &remarks);
    CHECK(remarks.empty());
    CHECK(back == arrangement);
    CHECK(back.settings.of(ProcessId::integration).all.to_text("sigma_low") == "3.25");
    // As a file.
    const auto folder = starbench::test::fresh_directory("preprocessing_arrangement");
    starbench::preprocessing::write_arrangement(arrangement, folder / "arrangement.json");
    CHECK(starbench::preprocessing::read_arrangement(folder / "arrangement.json") == arrangement);
    CHECK(starbench::test::directory_entries(folder) ==
          std::vector<std::string>{"arrangement.json"});

    // Values that do not fit are reported and left at what the preset gives.
    std::string changed = json;
    const auto at = changed.find("\"3.25\"");
    REQUIRE(at != std::string::npos);
    changed.replace(at, 6, "\"lots\"");
    remarks.clear();
    const Arrangement read = starbench::preprocessing::parse_arrangement(changed, &remarks);
    CHECK(remarks.size() == 1);
    CHECK(read.settings.of(ProcessId::integration).all.to_text("sigma_low") ==
          starbench::preprocessing::preset_settings(Preset::thorough)
              .of(ProcessId::integration)
              .all.to_text("sigma_low"));
    // A light left out by hand that names no path is left out of the list, with a remark.
    remarks.clear();
    const Arrangement odd = starbench::preprocessing::parse_arrangement(
        R"({"format": "starbench-preprocessing", "version": 2, "left_out": [3, "/a.fits"]})",
        &remarks);
    CHECK(remarks.size() == 1);
    CHECK(odd.left_out == starbench::preprocessing::LeftOut{"/a.fits"});
}

TEST_CASE("The memory budget of an arrangement of preprocessing keeps one range and reads back as "
          "it was written",
          "[preprocessing][preprocessing_arrangement]") {
    using starbench::preprocessing::largest_memory_mib;
    using starbench::preprocessing::smallest_memory_mib;
    constexpr std::size_t mebibyte = std::size_t{1} << 20U;
    Arrangement arrangement;
    // Whole MiB at both ends, and a budget that is no whole number of MiB.
    for (const std::size_t bytes : {smallest_memory_mib * mebibyte, largest_memory_mib * mebibyte,
                                    std::size_t{3072} * mebibyte + 12345}) {
        CAPTURE(bytes);
        arrangement.run.memory_budget = bytes;
        std::vector<std::string> remarks;
        const Arrangement back = starbench::preprocessing::parse_arrangement(
            starbench::preprocessing::arrangement_json(arrangement), &remarks);
        CHECK(remarks.empty());
        CHECK(back.run.memory_budget == arrangement.run.memory_budget);
    }
    // Outside the range: the reader keeps the default with a remark, the plan gives a problem.
    for (const char* mib : {"63", "1048577", "0.5"}) {
        CAPTURE(mib);
        std::vector<std::string> remarks;
        const Arrangement read = starbench::preprocessing::parse_arrangement(
            std::string(
                R"({"format": "starbench-preprocessing", "version": 2, "run": {"memory": )") +
                mib + "}}",
            &remarks);
        CHECK_FALSE(read.run.memory_budget);
        REQUIRE(remarks.size() == 1);
        CHECK_THAT(remarks.front(), ContainsSubstring("64 to 1048576 MiB"));
    }
    arrangement.run.memory_budget = std::size_t{32} * mebibyte;
    const auto plan = starbench::preprocessing::make_plan(arrangement, {});
    CHECK(std::count_if(plan.findings.begin(), plan.findings.end(), [](const auto& finding) {
              return finding.severity == starbench::preprocessing::Severity::problem &&
                     finding.form == "The memory budget of {1} lies outside what a run takes ({2} "
                                     "to {3} MiB).";
          }) == 1);
}

TEST_CASE("An arrangement of the earlier Preprocessing window is refused with a clear message",
          "[preprocessing][preprocessing_arrangement]") {
    const std::string version_one = R"({
  "format": "starbench-preprocessing",
  "version": 1,
  "output_folder": "/data/out",
  "frames": [{"path": "/data/lights/L_1.fits", "kind": "light"}],
  "options": {"rejection": "automatic"}
})";
    try {
        (void)starbench::preprocessing::parse_arrangement(version_one);
        FAIL("an arrangement of version 1 was read");
    } catch (const ArrangementError& error) {
        CHECK_THAT(error.what(), ContainsSubstring("version 1"));
        CHECK_THAT(error.what(), ContainsSubstring("are not read"));
    }
    CHECK_THROWS_AS(starbench::preprocessing::parse_arrangement("[1, 2]"), ArrangementError);
    CHECK_THROWS_AS(starbench::preprocessing::parse_arrangement(R"({"format": "other"})"),
                    ArrangementError);
    CHECK_THROWS_AS(starbench::preprocessing::parse_arrangement(
                        R"({"format": "starbench-preprocessing", "version": 3})"),
                    ArrangementError);
    // The tolerances as text.
    using starbench::preprocessing::Tolerance;
    for (const char* text : {"1%", "2s", "any", "0", "0.5%"}) {
        const auto tolerance = starbench::preprocessing::tolerance_from_text(text);
        REQUIRE(tolerance);
        CHECK(starbench::preprocessing::tolerance_text(*tolerance) == text);
    }
    CHECK_FALSE(starbench::preprocessing::tolerance_from_text("-1%"));
    CHECK_FALSE(starbench::preprocessing::tolerance_from_text("x"));
}

TEST_CASE("The rules of Frame Review in the engine read, write and apply as before",
          "[preprocessing][frame_review_rules]") {
    namespace review = starbench::review;
    const std::string text =
        "fwhm above factor 1.5 on; stars below value 10 on; airmass above sigmas 2 off";
    const auto rules = review::rules_of_text(text + "; nonsense");
    REQUIRE(rules.size() == 3);
    CHECK(review::rules_text(rules) == text);
    CHECK(review::measure_from_identifier("fwhm") == review::Measure::fwhm);
    CHECK(review::measure_identifier(review::Measure::stars) == "stars");
    CHECK_FALSE(review::rule_from_identifier("nonsense"));
    // Five lights, one of much wider stars.
    review::MeasureTable table;
    for (auto& values : table) {
        values.assign(5, std::nan(""));
    }
    for (std::size_t i = 0; i < 5; ++i) {
        table[static_cast<std::size_t>(review::Measure::fwhm)][i] =
            i == 3 ? 6.0 : 2.0 + 0.01 * static_cast<double>(i);
        table[static_cast<std::size_t>(review::Measure::stars)][i] = 100.0;
    }
    const review::Grouping grouping = review::group_frames({"L", "L", "L", "L", "L"}, true);
    const auto outcome = review::apply_rules(rules, table, grouping);
    REQUIRE(outcome.rejecting.size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        INFO(i);
        CHECK((outcome.rejecting[i] != 0) == (i == 3));
    }
    // The airmass from the altitude: 1 at the zenith, more than 5 near the horizon.
    starbench::ImageMetadata zenith;
    zenith.keywords.push_back({"CENTALT", 90.0, ""});
    CHECK(std::abs(review::airmass_of(zenith) - 1.0) < 1e-3);
    starbench::ImageMetadata low;
    low.keywords.push_back({"CENTALT", 10.0, ""});
    CHECK(review::airmass_of(low) > 5.0);
}
