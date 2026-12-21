// SPDX-License-Identifier: GPL-3.0-or-later

// The journal of preprocessing (preprocessing_journal.h) on small synthetic nights
// (preprocessing_test_frames.h): a run cancelled in each kind of step and run again gives the
// bits of a run that was not interrupted; a changed setting of each process, and a changed, added
// or removed frame, makes again exactly the steps that depend on it; a journal of another version
// or one that cannot be read is not trusted; and the calibration of a group that looks for the
// defects that recur is made again whole when some of its lights are missing.

#include "frames/calibration_hook.h"
#include "io/file_time_text.h"
#include "io/format.h"
#include "plate_test_support.h"
#include "preprocessing/preprocessing_journal_detail.h"
#include "preprocessing/preprocessing_json.h"
#include "preprocessing_test_frames.h"
#include "preprocessing_test_sky.h"
#include "test_support.h"

#include <starbench/defects.h>
#include <starbench/frame_weight.h>
#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/registration_record.h>
#include <starbench/version.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::preprocessing::ArrangedFrame;
using starbench::preprocessing::Arrangement;
using starbench::preprocessing::detail::json_string;
using starbench::preprocessing::Finding;
using starbench::preprocessing::Intermediates;
using starbench::preprocessing::JournalTrust;
using starbench::preprocessing::Plan;
using starbench::preprocessing::ProcessId;
using starbench::preprocessing::RunReport;
using starbench::preprocessing::Step;
using starbench::preprocessing::StepKind;
using starbench::preprocessing::StepState;
using starbench::test::SyntheticNights;

namespace {

namespace fs = std::filesystem;

std::string text_of(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

/// Every FITS file below the folder, sorted, as frames of an arrangement into output.
Arrangement arrangement_of(const fs::path& frames, const fs::path& output) {
    std::vector<std::string> paths;
    for (const auto& entry : fs::recursive_directory_iterator(frames)) {
        if (entry.is_regular_file() && entry.path().extension() == ".fits") {
            paths.push_back(text_of(entry.path()));
        }
    }
    std::sort(paths.begin(), paths.end());
    Arrangement arrangement;
    arrangement.output_folder = text_of(output);
    arrangement.run.existing = starbench::ExistingResults::skip;
    for (const std::string& path : paths) {
        arrangement.frames.push_back(ArrangedFrame{path, std::nullopt, std::nullopt});
    }
    return arrangement;
}

Plan plan_of(const Arrangement& arrangement) {
    return starbench::preprocessing::make_plan(arrangement,
                                               starbench::preprocessing::read_frames(arrangement));
}

/// The files below a folder but its logs, relative and sorted.
std::vector<std::string> results_below(const fs::path& folder) {
    std::vector<std::string> files;
    if (!fs::exists(folder)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file()) {
            const std::u8string relative = fs::relative(entry.path(), folder).generic_u8string();
            std::string file(relative.begin(), relative.end());
            // The logs, and the temporary files a run stopped by a crash left in its own folder.
            if (file.rfind("logs/", 0) != 0 &&
                file.find(".starbench-temporary-") == std::string::npos) {
                files.push_back(std::move(file));
            }
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::size_t count_form(const std::vector<Finding>& findings, std::string_view form) {
    return static_cast<std::size_t>(
        std::count_if(findings.begin(), findings.end(),
                      [&](const Finding& finding) { return finding.form == form; }));
}

/// The stars of nights_field where the lights of nights with pointing show them.
std::vector<starbench::CatalogueSource> nights_sources() {
    const starbench::WorldCoordinates truth = starbench::WorldCoordinates::from_pointing(
        {starbench::test::nights_pointing[0], starbench::test::nights_pointing[1]},
        starbench::test::nights_width, starbench::test::nights_height,
        starbench::test::nights_scale, 0.0, false);
    std::vector<starbench::CatalogueSource> sky;
    std::int64_t id = 1;
    for (const starbench::test::SyntheticStar& star : starbench::test::nights_field()) {
        starbench::CatalogueSource source;
        source.source_id = id++;
        source.position = truth.pixel_to_sky({star.x, star.y});
        source.g = static_cast<float>(14.0 - 2.5 * std::log10(star.flux));
        sky.push_back(source);
    }
    return sky;
}

/// A catalogue of them.
const starbench::test::MemoryCatalogue& nights_catalogue() {
    static const starbench::test::MemoryCatalogue catalogue(nights_sources());
    return catalogue;
}

/// A catalogue of the same stars that says the identity given.
std::unique_ptr<starbench::test::MemoryCatalogue> nights_catalogue_named(const std::string& name) {
    auto catalogue = std::make_unique<starbench::test::MemoryCatalogue>(nights_sources());
    catalogue->identity_text = name;
    return catalogue;
}

RunReport run(const Plan& plan, const starbench::ExecutionContext& context = {},
              starbench::preprocessing::RunObserver* observer = nullptr,
              const starbench::StarCatalogue* catalogue = nullptr) {
    INFO(starbench::preprocessing::findings_text(plan.findings));
    REQUIRE(plan.runnable());
    return starbench::preprocessing::run_plan(
        plan, context, observer, catalogue != nullptr ? catalogue : &nights_catalogue());
}

/// What a test throws to stop a run as a crash would: nothing of the run catches it.
struct Crash {};

/// Stops the runs at a point of the first step of a kind (the count-th time it passes there,
/// from 1) while it lives.
class CrashAt {
  public:
    CrashAt(const Plan& plan, StepKind kind, starbench::preprocessing::detail::RunPoint point,
            int count = 1) {
        starbench::preprocessing::detail::run_seam =
            [&plan, kind, point, count, passed = 0, step = std::optional<std::size_t>()](
                starbench::preprocessing::detail::RunPoint at, std::size_t index) mutable {
                if (plan.steps[index].kind != kind || (step && *step != index)) {
                    return;
                }
                step = index;
                if (at == point && ++passed == count) {
                    throw Crash{};
                }
            };
    }
    CrashAt(const CrashAt&) = delete;
    CrashAt& operator=(const CrashAt&) = delete;
    ~CrashAt() { starbench::preprocessing::detail::run_seam = nullptr; }
};

/// Runs the plan until the crash; false where it ran to its end.
bool run_to_crash(const Plan& plan) {
    try {
        static_cast<void>(
            starbench::preprocessing::run_plan(plan, {}, nullptr, &nights_catalogue()));
    } catch (const Crash&) {
        return true;
    }
    return false;
}

std::string point_name(starbench::preprocessing::detail::RunPoint point) {
    using starbench::preprocessing::detail::RunPoint;
    switch (point) {
    case RunPoint::cleared:
        return "cleared";
    case RunPoint::started:
        return "started";
    case RunPoint::published:
        return "published";
    case RunPoint::ended:
        return "ended";
    case RunPoint::recorded:
        break;
    }
    return "recorded";
}

/// The problems of the checks of the plan.
std::vector<Finding> problems_of(const Plan& plan) {
    std::vector<Finding> problems;
    for (const Finding& finding : starbench::preprocessing::system_findings(plan)) {
        if (finding.severity == starbench::preprocessing::Severity::problem) {
            problems.push_back(finding);
        }
    }
    return problems;
}

void require_done(const Plan& plan, const RunReport& report) {
    REQUIRE(report.steps.size() == plan.steps.size());
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        INFO(plan.steps[i].title << ": " << report.steps[i].summary << " "
                                 << report.steps[i].reason);
        CHECK(report.steps[i].state == StepState::done);
    }
}

/// Every process the run has after the integration, with the line pattern.
void switch_new_processes(Arrangement& arrangement) {
    for (const ProcessId process : {ProcessId::local_normalisation, ProcessId::drizzle_integration,
                                    ProcessId::combine_channels, ProcessId::plate_solve}) {
        arrangement.settings.of(process).on = true;
    }
    arrangement.settings.of(ProcessId::cosmetic_correction)
        .all.set_from_text("line_pattern", "true");
}

SyntheticNights small_nights(std::vector<std::string> filters, unsigned lights) {
    SyntheticNights nights;
    nights.nights = 1;
    nights.filters = std::move(filters);
    nights.lights = lights;
    nights.odd_lights = false;
    return nights;
}

/// Compare paths after decoding JSON escapes, leaving unrelated raw paths untouched.
std::string result_bytes(const fs::path& folder, const std::string& file) {
    if (!file.ends_with(".json")) {
        // A FITS file says when it was saved, which two runs do at different times.
        return starbench::test::without_written_date(starbench::test::read_file(folder / file));
    }
    auto record = starbench::read_registration_record(folder / file);
    const auto normalise = [&](fs::path& path) {
        const auto relative = path.lexically_relative(folder);
        if (!relative.empty() && *relative.begin() != "..") {
            path = relative;
        }
    };
    normalise(record.reference);
    for (auto& frame : record.frames) {
        // A failed registration also names its input in the diagnostic.
        const auto input = text_of(frame.input);
        normalise(frame.input);
        if (!input.empty() && frame.error.starts_with(input + ":")) {
            frame.error.replace(0, input.size(), text_of(frame.input));
        }
        normalise(frame.output);
    }
    return starbench::registration_record_text(record);
}

/// The same results in both folders, byte for byte (the logs aside; the paths of a registration
/// record each in its folder; the time of the save in a FITS file).
void same_results(const fs::path& expected, const fs::path& got) {
    const std::vector<std::string> files = results_below(expected);
    CHECK(results_below(got) == files);
    for (const std::string& file : files) {
        INFO(file);
        if (!fs::exists(got / file)) {
            continue;
        }
        CHECK(result_bytes(expected, file) == result_bytes(got, file));
    }
}

/// The indices of the steps made in the run, not taken from an earlier one.
std::set<std::size_t> made_steps(const RunReport& report) {
    std::set<std::size_t> made;
    for (std::size_t i = 0; i < report.steps.size(); ++i) {
        if (report.steps[i].earlier.empty()) {
            made.insert(i);
        }
    }
    return made;
}

/// The steps and every step that needs one of them, directly or through others.
std::set<std::size_t> with_dependants(const Plan& plan, std::set<std::size_t> steps) {
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        for (const std::size_t need : plan.steps[i].needs) {
            if (steps.count(need) > 0) {
                steps.insert(i);
            }
        }
    }
    return steps;
}

/// The titles of the steps, for the messages of failed checks.
std::string titles(const Plan& plan, const std::set<std::size_t>& steps) {
    std::string text;
    for (const std::size_t step : steps) {
        text += plan.steps[step].title + "; ";
    }
    return text;
}

/// The problem of the checks, and the refusal of a run, under Skip where the output folder holds
/// results that no trusted record knows.
constexpr std::string_view refusal_form =
    "The output folder holds {1} result(s) of the plan, such as {2}, but no trusted record of the "
    "run that made them: Skip takes results only through that record. Choose Replace for "
    "existing results to make them again, or another output folder.";

/// Under Skip the run is refused and leaves the output folder as it is; under Replace it makes
/// every step again.
void refused_then_replaced(Arrangement arrangement) {
    arrangement.run.existing = starbench::ExistingResults::skip;
    const Plan plan = plan_of(arrangement);
    const std::vector<std::string> before = results_below(plan.output_folder);
    CHECK(count_form(problems_of(plan), refusal_form) == 1);
    CHECK_THROWS_WITH(starbench::preprocessing::run_plan(plan),
                      ContainsSubstring("Choose Replace for existing results"));
    CHECK(results_below(plan.output_folder) == before);
    arrangement.run.existing = starbench::ExistingResults::replace;
    const Plan replacing = plan_of(arrangement);
    const RunReport report = run(replacing);
    require_done(replacing, report);
    CHECK(made_steps(report).size() == replacing.steps.size());
}

/// Cancels the run at the first progress of the first step of a kind.
class Canceller : public starbench::preprocessing::RunObserver {
  public:
    Canceller(const Plan& plan, StepKind kind, std::atomic<bool>& cancel)
        : plan_(plan), kind_(kind), cancel_(cancel) {}

    void progress(std::size_t step, double /*fraction*/) override {
        if (plan_.steps[step].kind == kind_) {
            cancel_.store(true);
        }
    }

  private:
    const Plan& plan_;
    StepKind kind_;
    std::atomic<bool>& cancel_;
};

/// Cancels the run in the first step of each kind and runs it again: the results are those of
/// the whole run.
void cancel_and_resume(const fs::path& folder, const Arrangement& base,
                       std::initializer_list<StepKind> kinds) {
    const fs::path whole = folder / "whole";
    Arrangement arrangement = base;
    arrangement.output_folder = text_of(whole);
    const Plan whole_plan = plan_of(arrangement);
    require_done(whole_plan, run(whole_plan));
    for (const StepKind kind : kinds) {
        const std::string name(starbench::preprocessing::step_kind_identifier(kind));
        INFO(name);
        const fs::path out = folder / ("out_" + name);
        arrangement.output_folder = text_of(out);
        const Plan plan = plan_of(arrangement);
        REQUIRE(std::any_of(plan.steps.begin(), plan.steps.end(),
                            [&](const Step& step) { return step.kind == kind; }));
        std::atomic<bool> cancel{false};
        Canceller canceller(plan, kind, cancel);
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        const RunReport cancelled = run(plan, context, &canceller);
        CHECK(cancelled.cancelled);
        // The run that goes on: the steps done are taken, the others made.
        const RunReport resumed = run(plan);
        require_done(plan, resumed);
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title);
            if (cancelled.steps[i].state == StepState::cancelled) {
                CHECK(resumed.steps[i].earlier.empty());
            }
            if (plan.steps[i].kind == StepKind::master &&
                cancelled.steps[i].state == StepState::done) {
                CHECK_FALSE(resumed.steps[i].earlier.empty());
            }
        }
        same_results(whole, out);
        // Once more: everything is taken.
        const RunReport again = run(plan);
        require_done(plan, again);
        CHECK(made_steps(again).empty());
        same_results(whole, out);
    }
}

} // namespace

TEST_CASE("A run of preprocessing cancelled in each kind of step and run again gives the results "
          "of a whole run",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_resume");
    SyntheticNights nights = small_nights({"R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    switch_new_processes(arrangement);
    cancel_and_resume(folder, arrangement,
                      {StepKind::master, StepKind::calibration, StepKind::line_pattern,
                       StepKind::reference, StepKind::registration, StepKind::measures,
                       StepKind::local_normalisation, StepKind::integration, StepKind::drizzle,
                       StepKind::colour, StepKind::plate_solve});
}

TEST_CASE("A colour camera's run of preprocessing cancelled in its debayering and run again gives "
          "the results of a whole run",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_debayer");
    SyntheticNights nights = small_nights({""}, 3);
    nights.bayer = "RGGB";
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    const Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    cancel_and_resume(folder, arrangement, {StepKind::debayer});
}

TEST_CASE("A changed setting of preprocessing makes again exactly the steps that depend on it",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_settings");
    SyntheticNights nights = small_nights({"R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    switch_new_processes(arrangement);
    // Every file stays, so that only the settings decide what is made.
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first = plan_of(arrangement);
    require_done(first, run(first));
    {
        const RunReport again = run(first);
        require_done(first, again);
        CHECK(made_steps(again).empty());
    }
    // One change after the other, each run onto the results of the one before.
    struct Change {
        ProcessId process;
        const char* parameter;
        const char* value;
    };
    for (const Change& change :
         {Change{ProcessId::masters, "sigma_high", "3.75"},
          Change{ProcessId::calibration, "dark_optimisation_threshold", "3.25"},
          Change{ProcessId::cosmetic_correction, "line_protection", "2.5"},
          Change{ProcessId::star_alignment, "maximum_elongation", "3.5"},
          Change{ProcessId::frame_review, "least_lights", "20"},
          Change{ProcessId::local_normalisation, "hot_pixel_radius", "1"},
          Change{ProcessId::integration, "sigma_high", "3.25"},
          Change{ProcessId::drizzle_integration, "drop_shrink", "0.7"},
          Change{ProcessId::combine_channels, "lightness", "false"},
          Change{ProcessId::plate_solve, "search_radius", "7.5"}}) {
        const std::string name(starbench::preprocessing::process_identifier(change.process));
        INFO(name << "." << change.parameter << " = " << change.value);
        arrangement.settings.of(change.process).all.set_from_text(change.parameter, change.value);
        const Plan plan = plan_of(arrangement);
        REQUIRE(plan.steps.size() == first.steps.size());
        // The steps of the process, with Cosmetic Correction's inside the calibration and the
        // detection of stars of Star Alignment in Frame Review's measures.
        std::set<std::size_t> changed;
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            const Step& step = plan.steps[i];
            if (step.process == change.process ||
                (change.process == ProcessId::cosmetic_correction &&
                 step.kind == StepKind::calibration) ||
                (change.process == ProcessId::star_alignment && step.kind == StepKind::measures)) {
                changed.insert(i);
            }
        }
        // A plate solving made again solves its result as the step before made it.
        if (change.process == ProcessId::plate_solve) {
            for (const std::size_t solving : std::set<std::size_t>(changed)) {
                for (std::size_t i = 0; i < plan.steps.size(); ++i) {
                    const auto& outputs = plan.steps[i].outputs;
                    if (plan.steps[i].kind != StepKind::plate_solve &&
                        std::find(outputs.begin(), outputs.end(), plan.steps[solving].output) !=
                            outputs.end()) {
                        changed.insert(i);
                    }
                }
            }
        }
        REQUIRE_FALSE(changed.empty());
        const std::set<std::size_t> expected = with_dependants(plan, changed);
        const RunReport report = run(plan);
        require_done(plan, report);
        const std::set<std::size_t> made = made_steps(report);
        INFO("expected: " << titles(plan, expected));
        INFO("made: " << titles(plan, made));
        CHECK(made == expected);
    }
}

TEST_CASE("A changed, added or removed frame makes again exactly the steps that depend on it",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_frames");
    SyntheticNights nights = small_nights({"R", "G"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    // A light of R kept aside, to be added.
    SyntheticNights more = small_nights({"R"}, 4);
    more.pointing = true;
    starbench::test::write_synthetic_nights(folder / "more", more);
    fs::path added;
    for (const auto& entry : fs::recursive_directory_iterator(folder / "more")) {
        if (entry.is_regular_file() &&
            text_of(entry.path().filename()).find("_R_0_3") != std::string::npos) {
            added = entry.path();
        }
    }
    REQUIRE_FALSE(added.empty());
    Arrangement base = arrangement_of(folder / "frames", folder / "out");
    switch_new_processes(base);
    base.run.intermediates = Intermediates::keep_all;
    const Plan first = plan_of(base);
    require_done(first, run(first));
    // The steps that depend on the lights of R: its calibration and what comes after it.
    const auto lights_of_r = [](const Plan& plan) {
        std::set<std::size_t> steps;
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            if (plan.steps[i].kind == StepKind::calibration &&
                plan.steps[i].title.find("R · 60 s") != std::string::npos) {
                steps.insert(i);
            }
        }
        REQUIRE(steps.size() == 1);
        return with_dependants(plan, steps);
    };
    std::string light;
    for (const ArrangedFrame& frame : base.frames) {
        if (frame.path.find("_R_0_1") != std::string::npos) {
            light = frame.path;
        }
    }
    REQUIRE_FALSE(light.empty());

    SECTION("a changed light") {
        // Another light of its own: other noise, the same size; its time of change later.
        const auto time = fs::last_write_time(light);
        starbench::test::write_file(light, starbench::test::read_file(added));
        fs::last_write_time(light, time + std::chrono::seconds(10));
        const Plan plan = plan_of(base);
        const RunReport report = run(plan);
        require_done(plan, report);
        const std::set<std::size_t> expected = lights_of_r(plan);
        INFO("expected: " << titles(plan, expected));
        INFO("made: " << titles(plan, made_steps(report)));
        CHECK(made_steps(report) == expected);
        // The same as a run of the changed frames from the start.
        Arrangement fresh = base;
        fresh.output_folder = text_of(folder / "fresh");
        const Plan fresh_plan = plan_of(fresh);
        require_done(fresh_plan, run(fresh_plan));
        same_results(folder / "fresh", folder / "out");
    }
    SECTION("an added light") {
        Arrangement arrangement = base;
        arrangement.frames.push_back(ArrangedFrame{text_of(added), std::nullopt, std::nullopt});
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        const std::set<std::size_t> expected = lights_of_r(plan);
        INFO("expected: " << titles(plan, expected));
        INFO("made: " << titles(plan, made_steps(report)));
        CHECK(made_steps(report) == expected);
    }
    SECTION("a removed light") {
        Arrangement arrangement = base;
        arrangement.frames.erase(
            std::find_if(arrangement.frames.begin(), arrangement.frames.end(),
                         [&](const ArrangedFrame& frame) { return frame.path == light; }));
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        const std::set<std::size_t> expected = lights_of_r(plan);
        INFO("expected: " << titles(plan, expected));
        INFO("made: " << titles(plan, made_steps(report)));
        CHECK(made_steps(report) == expected);
    }
}

TEST_CASE("A journal of preprocessing of another version or one that cannot be read is not "
          "trusted",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_trust");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path out = folder / "out";
    const Arrangement arrangement = arrangement_of(folder / "frames", out);
    const Plan plan = plan_of(arrangement);
    require_done(plan, run(plan));
    const fs::path journal = starbench::preprocessing::journal_path(out);
    REQUIRE(starbench::preprocessing::read_journal(out).trust == JournalTrust::trusted);
    const std::string written = starbench::test::read_file(journal);
    const auto replaced = [&](std::string_view what, std::string_view with) {
        std::string text = written;
        const std::size_t at = text.find(what);
        REQUIRE(at != std::string::npos);
        text.replace(at, what.size(), with);
        return text;
    };
    const std::string program =
        "\"program_version\": \"" + std::string(starbench::version()) + "\"";
    for (const auto& [text, trust] :
         {std::pair{replaced(program, "\"program_version\": \"0.0.1\""),
                    JournalTrust::other_version},
          std::pair{replaced("\"version\": " +
                                 std::to_string(starbench::preprocessing::journal_version) + ",",
                             "\"version\": 1,"),
                    JournalTrust::other_version},
          std::pair{written.substr(0, written.size() / 2), JournalTrust::damaged},
          std::pair{replaced("\"digest\": \"", "\"digest\": 7, \"x\": \""),
                    JournalTrust::damaged}}) {
        INFO(starbench::preprocessing::journal_trust_identifier(trust));
        starbench::test::write_file(journal, text);
        const auto reading = starbench::preprocessing::read_journal(out);
        CHECK(reading.trust == trust);
        CHECK_FALSE(reading.reason.empty());
        // The reason is a form of its own with its values, for a translation.
        const auto forms = starbench::preprocessing::journal_reason_forms();
        CHECK(std::find(forms.begin(), forms.end(), reading.reason_form) != forms.end());
        CHECK(starbench::preprocessing::message_text(reading.reason_form, reading.reason_values) ==
              reading.reason);
        const auto system = starbench::preprocessing::system_findings(plan);
        CHECK(count_form(system, "The record of the earlier run in {1} is not trusted, as {2}: "
                                 "no result is taken from it.") == 1);
        // Nothing is taken from it: Skip is refused, as the results are there, and Replace makes
        // everything again.
        refused_then_replaced(plan.arrangement);
        // The journal written anew is trusted.
        CHECK(starbench::preprocessing::read_journal(out).trust == JournalTrust::trusted);
    }
}

TEST_CASE("The defects that recur are found from all the lights of a group, also when some of "
          "its calibrated lights are missing",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_series");
    const unsigned count = static_cast<unsigned>(starbench::fewest_series_frames);
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, count));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.run.intermediates = Intermediates::keep_calibrated;
    arrangement.settings.of(ProcessId::cosmetic_correction).all.set_from_text("series", "true");
    const Plan plan = plan_of(arrangement);
    const Step& calibration =
        *std::find_if(plan.steps.begin(), plan.steps.end(),
                      [](const Step& s) { return s.kind == StepKind::calibration; });
    REQUIRE(calibration.inputs.size() == count);
    REQUIRE(calibration.calibration.cosmetic_correction.has_value());
    REQUIRE(calibration.calibration.cosmetic_correction->series);
    const std::size_t index = static_cast<std::size_t>(&calibration - plan.steps.data());
    const RunReport first = run(plan);
    require_done(plan, first);
    CHECK_THAT(first.steps[index].summary, ContainsSubstring("Defects that recur"));
    std::vector<std::pair<fs::path, std::string>> calibrated;
    for (const fs::path& output : calibration.outputs) {
        calibrated.emplace_back(
            output, starbench::test::without_written_date(starbench::test::read_file(output)));
    }
    fs::remove(calibration.outputs[1]);
    const RunReport again = run(plan);
    require_done(plan, again);
    const auto& made = again.steps[index];
    // All lights calibrated again, none taken, the series of all of them.
    CHECK(made.earlier.empty());
    CHECK(made.taken.empty());
    CHECK(made.frames_done == count);
    CHECK_THAT(made.summary, ContainsSubstring("Calibrated " + std::to_string(count) + " of " +
                                               std::to_string(count)));
    CHECK_THAT(made.summary, ContainsSubstring("Defects that recur"));
    // The same files but for the time of the save.
    for (const auto& [file, bytes] : calibrated) {
        INFO(text_of(file));
        CHECK(starbench::test::without_written_date(starbench::test::read_file(file)) == bytes);
    }
}

TEST_CASE("A run of preprocessing stopped at any point of a step's writing resumes with the "
          "results of a whole run and refuses none of its own files",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_crash");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    // With rejection maps, so that a stack has more than one file.
    arrangement.settings.of(ProcessId::integration).all.set_from_text("rejection_maps", "true");
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    for (const StepKind kind :
         {StepKind::master, StepKind::calibration, StepKind::reference, StepKind::registration,
          StepKind::measures, StepKind::integration}) {
        for (const RunPoint point :
             {RunPoint::cleared, RunPoint::started, RunPoint::published, RunPoint::ended}) {
            const bool writes = kind != StepKind::reference && kind != StepKind::measures;
            if (point == RunPoint::published && !writes) {
                continue;
            }
            const std::string name =
                std::string(starbench::preprocessing::step_kind_identifier(kind)) + "_" +
                point_name(point);
            INFO(name);
            const fs::path out = folder / ("out_" + name);
            arrangement.output_folder = text_of(out);
            const Plan plan = plan_of(arrangement);
            {
                // A stack stops after its first file, the image, before its rejection maps.
                const CrashAt crash(plan, kind, point);
                REQUIRE(run_to_crash(plan));
            }
            // Nothing holds the folder, and nothing of the run is unknown to its record.
            CHECK_FALSE(starbench::preprocessing::output_folder_in_use(out));
            for (const Finding& problem : problems_of(plan)) {
                FAIL_CHECK(problem.text());
            }
            const RunReport resumed = run(plan);
            require_done(plan, resumed);
            same_results(folder / "whole", out);
        }
    }
}

TEST_CASE("A run of preprocessing stopped as a file of a process after the integration is complete "
          "resumes with "
          "the results of a whole run",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_crash_new");
    SyntheticNights nights = small_nights({"R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    switch_new_processes(arrangement);
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    for (const StepKind kind : {StepKind::line_pattern, StepKind::local_normalisation,
                                StepKind::drizzle, StepKind::colour, StepKind::plate_solve}) {
        // A plate solving, which writes the stack of another step again, at every point of its
        // writing as well.
        const std::vector<RunPoint> points =
            kind == StepKind::plate_solve
                ? std::vector<RunPoint>{RunPoint::started, RunPoint::published, RunPoint::recorded}
                : std::vector<RunPoint>{RunPoint::published};
        for (const RunPoint point : points) {
            const std::string name =
                std::string(starbench::preprocessing::step_kind_identifier(kind)) + "_" +
                point_name(point);
            INFO(name);
            const fs::path out = folder / ("out_" + name);
            arrangement.output_folder = text_of(out);
            const Plan plan = plan_of(arrangement);
            {
                const CrashAt crash(plan, kind, point);
                REQUIRE(run_to_crash(plan));
            }
            for (const Finding& problem : problems_of(plan)) {
                FAIL_CHECK(problem.text());
            }
            const RunReport resumed = run(plan);
            require_done(plan, resumed);
            if (kind == StepKind::plate_solve) {
                // The solving stopped is made again, or taken where its end was recorded: either
                // way it says it solved, as in a whole run.
                for (std::size_t i = 0; i < plan.steps.size(); ++i) {
                    if (plan.steps[i].kind == StepKind::plate_solve) {
                        INFO(plan.steps[i].title);
                        CHECK_THAT(resumed.steps[i].summary, ContainsSubstring("Solved "));
                    }
                }
            }
            same_results(folder / "whole", out);
        }
    }
}

TEST_CASE("A run of preprocessing stopped as it makes a step again under new settings takes "
          "nothing of the earlier settings",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_crash_digest");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.run.intermediates = Intermediates::keep_calibrated;
    // The calibration with other settings, from the start: what the resumed runs must give.
    Arrangement changed = arrangement;
    // An output pedestal of its own: the calibrated lights differ in their values.
    changed.settings.of(ProcessId::calibration)
        .all.set_from_text("output_pedestal_mode", "literal");
    changed.settings.of(ProcessId::calibration).all.set_from_text("output_pedestal", "250");
    changed.output_folder = text_of(folder / "fresh");
    {
        const Plan fresh = plan_of(changed);
        require_done(fresh, run(fresh));
    }
    // Under Skip the run removes the lights of the earlier settings first; under Replace it
    // writes over them, and a resumption (Skip, as the window and resume give it) must not take
    // them as made under the new settings. The run stops at the points of the step, or inside
    // the batch of its lights, one of them written under the new settings and the others not
    // (under Replace: those of the earlier settings).
    for (const starbench::ExistingResults existing :
         {starbench::ExistingResults::skip, starbench::ExistingResults::replace}) {
        const std::string mode = existing == starbench::ExistingResults::skip ? "skip" : "replace";
        for (const std::optional<RunPoint> point :
             {std::optional<RunPoint>(RunPoint::cleared),
              std::optional<RunPoint>(RunPoint::started),
              std::optional<RunPoint>(RunPoint::published), std::optional<RunPoint>()}) {
            const std::string where = point ? point_name(*point) : std::string("inside");
            INFO(mode << " " << where);
            const fs::path out = folder / ("out_" + mode + "_" + where);
            arrangement.output_folder = text_of(out);
            changed.output_folder = text_of(out);
            changed.run.existing = existing;
            const Plan first = plan_of(arrangement);
            require_done(first, run(first));
            const Step& calibration =
                *std::find_if(first.steps.begin(), first.steps.end(),
                              [](const Step& s) { return s.kind == StepKind::calibration; });
            REQUIRE(calibration.outputs.size() == 3);
            std::vector<std::string> earlier;
            for (const fs::path& output : calibration.outputs) {
                earlier.push_back(starbench::test::read_file(output));
            }
            const Plan stopping = plan_of(changed);
            if (point) {
                const CrashAt crash(stopping, StepKind::calibration, *point);
                REQUIRE(run_to_crash(stopping));
            } else {
                // One light at a time: the second stops before its file is written.
                int written = 0;
                starbench::detail::set_calibration_result_hook([&](const fs::path& /*result*/) {
                    if (++written == 2) {
                        throw Crash{};
                    }
                });
                struct WithoutHook {
                    ~WithoutHook() { starbench::detail::set_calibration_result_hook({}); }
                } without;
                starbench::ExecutionContext context;
                context.thread_limit = 1;
                bool crashed = false;
                try {
                    static_cast<void>(starbench::preprocessing::run_plan(stopping, context, nullptr,
                                                                         &nights_catalogue()));
                } catch (const Crash&) {
                    crashed = true;
                }
                REQUIRE(crashed);
                // A light of the new settings, and the others as they were.
                std::size_t kept = 0;
                std::size_t there = 0;
                for (std::size_t k = 0; k < calibration.outputs.size(); ++k) {
                    if (fs::exists(calibration.outputs[k])) {
                        ++there;
                        kept += starbench::test::read_file(calibration.outputs[k]) == earlier[k]
                                    ? 1U
                                    : 0U;
                    }
                }
                CHECK(there == (existing == starbench::ExistingResults::skip ? 1U : 3U));
                CHECK(kept == (existing == starbench::ExistingResults::skip ? 0U : 2U));
            }
            changed.run.existing = starbench::ExistingResults::skip;
            const Plan plan = plan_of(changed);
            for (const Finding& problem : problems_of(plan)) {
                FAIL_CHECK(problem.text());
            }
            // The lights of the earlier settings are not taken: every light is that of the new
            // settings, as a run from the start makes it.
            const RunReport resumed = run(plan);
            require_done(plan, resumed);
            same_results(folder / "fresh", out);
        }
    }
}

TEST_CASE("One run of preprocessing at a time writes into an output folder",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_lock");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path out = folder / "out";
    const Plan plan = plan_of(arrangement_of(folder / "frames", out));
    const std::string form = "Another run of preprocessing writes into {1}: wait until it has "
                             "ended, or choose another output folder.";
    CHECK_FALSE(starbench::preprocessing::output_folder_in_use(out));
    CHECK(count_form(starbench::preprocessing::system_findings(plan), form) == 0);
    {
        // While a run holds it: the check has a problem, and a second run is refused.
        starbench::preprocessing::detail::FolderLock lock;
        REQUIRE(lock.take(out));
        CHECK(starbench::preprocessing::output_folder_in_use(out));
        const auto findings = starbench::preprocessing::system_findings(plan);
        CHECK(count_form(findings, form) == 1);
        const auto message =
            starbench::preprocessing::message_text(form, {text_of(plan.output_folder)});
        CHECK_THROWS_WITH(starbench::preprocessing::run_plan(plan), message);
        CHECK_FALSE(fs::exists(starbench::preprocessing::journal_path(out)));
    }
    // From before the record is read until the end: a run that starts while one runs is refused,
    // also in the same program.
    bool refused = false;
    bool held = false;
    starbench::preprocessing::detail::run_seam = [&](RunPoint point, std::size_t step) {
        if (point == RunPoint::started && step == 0) {
            held = starbench::preprocessing::output_folder_in_use(out);
            try {
                static_cast<void>(starbench::preprocessing::run_plan(plan));
            } catch (const starbench::ProcessError& error) {
                refused = std::string(error.what()).find("Another run") == 0;
            }
        }
    };
    const RunReport report = run(plan);
    starbench::preprocessing::detail::run_seam = nullptr;
    require_done(plan, report);
    CHECK(held);
    CHECK(refused);
    // Freed at the end, and by a run that stopped as a crash would.
    CHECK_FALSE(starbench::preprocessing::output_folder_in_use(out));
    Arrangement replacing = plan.arrangement;
    replacing.run.existing = starbench::ExistingResults::replace;
    const Plan again = plan_of(replacing);
    {
        const CrashAt crash(again, StepKind::calibration, RunPoint::started);
        REQUIRE(run_to_crash(again));
    }
    CHECK_FALSE(starbench::preprocessing::output_folder_in_use(out));
    require_done(plan, run(plan));
}

TEST_CASE("A frame of preprocessing is known by its path, size and time, or by its content",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_content");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    starbench::test::write_synthetic_nights(folder / "more", small_nights({"L"}, 4));
    fs::path other;
    for (const auto& entry : fs::recursive_directory_iterator(folder / "more")) {
        if (entry.is_regular_file() &&
            text_of(entry.path().filename()).find("_L_0_3") != std::string::npos) {
            other = entry.path();
        }
    }
    REQUIRE_FALSE(other.empty());
    for (const bool content : {false, true}) {
        INFO((content ? "by content" : "by path, size and time"));
        const fs::path out = folder / (content ? "out_content" : "out");
        Arrangement arrangement = arrangement_of(folder / "frames", out);
        arrangement.run.intermediates = Intermediates::keep_all;
        arrangement.run.compare_content = content;
        // Kept in the arrangement.
        CHECK(starbench::preprocessing::parse_arrangement(
                  starbench::preprocessing::arrangement_json(arrangement))
                  .run.compare_content == content);
        const Plan first = plan_of(arrangement);
        require_done(first, run(first));
        // The note says by what the frames are known.
        const std::string note =
            content ? "{1} of {2} steps are taken from an earlier run: their settings are "
                      "unchanged, and their frames by their content."
                    : "{1} of {2} steps are taken from an earlier run: their settings are "
                      "unchanged, and their frames by path, size and time of change.";
        CHECK(count_form(starbench::preprocessing::system_findings(first), note) == 1);
        // A light replaced by another of the same size, its time of change kept.
        std::string light;
        for (const ArrangedFrame& frame : arrangement.frames) {
            if (frame.path.find("_L_0_1") != std::string::npos) {
                light = frame.path;
            }
        }
        REQUIRE_FALSE(light.empty());
        const std::string bytes = starbench::test::read_file(other);
        REQUIRE(bytes.size() == fs::file_size(light));
        const auto time = fs::last_write_time(light);
        const std::string before = starbench::test::read_file(light);
        starbench::test::write_file(light, bytes);
        fs::last_write_time(light, time);
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        if (content) {
            // The lights' calibration and all after it are made again.
            for (std::size_t i = 0; i < plan.steps.size(); ++i) {
                INFO(plan.steps[i].title);
                CHECK(report.steps[i].earlier.empty() == (plan.steps[i].kind != StepKind::master));
            }
            Arrangement fresh = arrangement;
            fresh.output_folder = text_of(folder / "fresh");
            const Plan fresh_plan = plan_of(fresh);
            require_done(fresh_plan, run(fresh_plan));
            same_results(folder / "fresh", out);
        } else {
            // The limit the documentation names: the replaced light is not seen.
            CHECK(made_steps(report).empty());
        }
        starbench::test::write_file(light, before);
        fs::last_write_time(light, time);
    }
}

TEST_CASE("A record of preprocessing whose finished steps lack what their kind needs is not "
          "trusted",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_lacks");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path out = folder / "out";
    const Arrangement arrangement = arrangement_of(folder / "frames", out);
    const Plan plan = plan_of(arrangement);
    require_done(plan, run(plan));
    const fs::path journal = starbench::preprocessing::journal_path(out);
    const std::string written = starbench::test::read_file(journal);
    // The entry of a step by its kind, as a part of the text, from its key to its end.
    const auto entry_of = [&](std::string_view kind) {
        const std::size_t key = written.find("\"key\": \"" + std::string(kind) + "|");
        REQUIRE(key != std::string::npos);
        const std::size_t start = written.rfind('{', key);
        const std::size_t end = written.find("\n    }", key);
        REQUIRE(end != std::string::npos);
        return std::pair{start, end};
    };
    // The member of the entry under another name, which the record does not read.
    const auto without = [&](std::string_view kind, std::string_view member) {
        const auto [start, end] = entry_of(kind);
        std::string entry = written.substr(start, end - start);
        const std::string name = "\"" + std::string(member) + "\": ";
        const std::size_t at = entry.find(name);
        REQUIRE(at != std::string::npos);
        entry.replace(at, name.size(), "\"" + std::string(member) + "_gone\": ");
        return written.substr(0, start) + entry + written.substr(end);
    };
    const auto with_record = [&](std::string_view record) {
        const auto [start, end] = entry_of("registration");
        std::string entry = written.substr(start, end - start);
        const std::size_t at = entry.find("\"record\": \"");
        REQUIRE(at != std::string::npos);
        const std::size_t close = entry.find("\",\n", at);
        entry.replace(at, close + 1 - at, "\"record\": \"" + std::string(record) + "\"");
        return written.substr(0, start) + entry + written.substr(end);
    };
    struct Damage {
        std::string text;
        std::string form;
    };
    for (const Damage& damage :
         {Damage{without("integration", "outputs"), "the finished step {1} lacks its files"},
          Damage{without("integration", "integrated"),
                 "the finished step {1} lacks the lights it integrated"},
          Damage{without("measures", "kept"), "the finished step {1} lacks the lights it kept"},
          Damage{without("reference", "reference"), "the finished step {1} lacks its reference"},
          Damage{with_record("{\\\"frames\\\": 7}"),
                 "the finished step {1} lacks its registration record, or it cannot be read"},
          Damage{without("master", "outputs"), "the finished step {1} lacks its files"}}) {
        INFO(damage.form);
        starbench::test::write_file(journal, damage.text);
        const auto reading = starbench::preprocessing::read_journal(out);
        CHECK(reading.trust == JournalTrust::damaged);
        CHECK(reading.reason_form == damage.form);
        const auto forms = starbench::preprocessing::journal_reason_forms();
        CHECK(std::find(forms.begin(), forms.end(), reading.reason_form) != forms.end());
        // Nothing is taken from it: Skip is refused, and Replace makes everything again.
        refused_then_replaced(arrangement);
        CHECK(starbench::preprocessing::read_journal(out).trust == JournalTrust::trusted);
    }
}

TEST_CASE("The record of preprocessing names its latest run, its state and its arrangement from "
          "its start",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::JournalRunState;
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_latest");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.run.existing = starbench::ExistingResults::fail;
    const Plan plan = plan_of(arrangement);
    // Stopped in its first step: the record says it runs, with the arrangement that started it,
    // which a resumption takes although the run wrote no logs.
    {
        const CrashAt crash(plan, StepKind::master, RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    CHECK_FALSE(fs::exists(out / "logs" / "arrangement.json"));
    const auto stopped = starbench::preprocessing::read_journal(out);
    REQUIRE(stopped.run.has_value());
    CHECK(stopped.run->state == JournalRunState::running);
    CHECK(stopped.run->identity.size() == 16);
    CHECK_FALSE(stopped.run->started.empty());
    CHECK(stopped.run->ended.empty());
    Arrangement resumed = starbench::preprocessing::resumed_arrangement(out);
    CHECK(resumed.frames == arrangement.frames);
    CHECK(resumed.run.existing == starbench::ExistingResults::skip);
    CHECK(resumed.output_folder ==
          starbench::preprocessing::output_folder_text(arrangement.output_folder));
    // Done: another identity, done.
    const Plan going_on = plan_of(resumed);
    require_done(going_on, run(going_on));
    const auto done = starbench::preprocessing::read_journal(out);
    REQUIRE(done.run.has_value());
    CHECK(done.run->state == JournalRunState::done);
    CHECK(done.run->identity != stopped.run->identity);
    CHECK_FALSE(done.run->ended.empty());
    // Cancelled: the record and report.json say so.
    {
        std::atomic<bool> cancel{true};
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        Arrangement replacing = arrangement;
        replacing.run.existing = starbench::ExistingResults::replace;
        const Plan again = plan_of(replacing);
        CHECK(run(again, context).cancelled);
        CHECK(starbench::preprocessing::read_journal(out).run->state == JournalRunState::cancelled);
        CHECK_THAT(starbench::test::read_file(out / "logs" / "report.json"),
                   ContainsSubstring("\"cancelled\": true"));
        CHECK(starbench::preprocessing::parse_arrangement(
                  starbench::preprocessing::read_journal(out).run->arrangement)
                  .run.existing == starbench::ExistingResults::replace);
    }
    // A folder without a record or logs holds no run.
    CHECK_THROWS_WITH(starbench::preprocessing::resumed_arrangement(folder / "frames"),
                      ContainsSubstring("holds no record or arrangement of a run"));
}

TEST_CASE("A relative output folder of preprocessing is made absolute, and steps taken and made "
          "meet",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_relative");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path working = fs::current_path();
    struct Back {
        fs::path to;
        ~Back() { fs::current_path(to); }
    } back{working};
    fs::current_path(folder);
    Arrangement arrangement = arrangement_of(folder / "frames", "out");
    arrangement.output_folder = "out/";
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first = plan_of(arrangement);
    CHECK(first.output_folder == folder / "out");
    const auto expected = (folder / "out").generic_u8string();
    CHECK(starbench::preprocessing::output_folder_text("out/") ==
          std::string(expected.begin(), expected.end()));
    require_done(first, run(first));
    // Star Alignment changed: its steps are made of the calibrated lights taken.
    arrangement.settings.of(ProcessId::star_alignment)
        .all.set_from_text("maximum_elongation", "3.5");
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        INFO(plan.steps[i].title << ": " << report.steps[i].reason);
        const StepKind kind = plan.steps[i].kind;
        CHECK(report.steps[i].earlier.empty() ==
              (kind != StepKind::master && kind != StepKind::calibration));
    }
}

TEST_CASE("A plate solving of preprocessing is made again when the star catalogue changes",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_catalogue");
    SyntheticNights nights = small_nights({"L"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::plate_solve).on = true;
    // With the lights kept, so that a stack made again is made of them.
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan plan = plan_of(arrangement);
    const auto first = nights_catalogue_named("first");
    const auto second = nights_catalogue_named("second");
    require_done(plan, run(plan, {}, nullptr, first.get()));
    // The same catalogue: everything taken, also as the check without the catalogue sees it.
    CHECK(made_steps(run(plan, {}, nullptr, first.get())).empty());
    CHECK(starbench::preprocessing::plan_reuse(plan).taken() == plan.steps.size());
    // Another: the plate solving, and the stack it solved, are made again.
    const RunReport report = run(plan, {}, nullptr, second.get());
    require_done(plan, report);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        INFO(plan.steps[i].title);
        const StepKind kind = plan.steps[i].kind;
        CHECK(report.steps[i].earlier.empty() ==
              (kind == StepKind::plate_solve || kind == StepKind::integration));
    }
    // The record knows the catalogue it solved against.
    const auto reading = starbench::preprocessing::read_journal(folder / "out");
    bool named = false;
    for (const auto& [key, step] : reading.journal.steps) {
        named = named || (key.rfind("plate_solve|", 0) == 0 && step.catalogue == "second");
    }
    CHECK(named);
}

TEST_CASE("The identity of a local star catalogue changes with its files",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_local");
    starbench::test::build_nights_catalogue(folder / "catalogue");
    const std::string identity = starbench::open_local_catalogue(folder / "catalogue")->identity();
    CHECK_THAT(identity, ContainsSubstring("Gaia DR3, local "));
    CHECK(starbench::open_local_catalogue(folder / "catalogue")->identity() == identity);
    // A tile written again.
    fs::path tile;
    for (const auto& entry : fs::recursive_directory_iterator(folder / "catalogue")) {
        if (entry.is_regular_file()) {
            tile = entry.path();
        }
    }
    REQUIRE_FALSE(tile.empty());
    fs::last_write_time(tile, fs::last_write_time(tile) + std::chrono::seconds(5));
    CHECK(starbench::open_local_catalogue(folder / "catalogue")->identity() != identity);
}

TEST_CASE("A step that reads what a stopped run made again is made again after any number of "
          "stops",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_generations");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    const fs::path out = folder / "out";
    arrangement.output_folder = text_of(out);
    const Plan plan = plan_of(arrangement);
    const auto index_of = [&](StepKind kind) {
        return static_cast<std::size_t>(
            std::find_if(plan.steps.begin(), plan.steps.end(),
                         [&](const Step& step) { return step.kind == kind; }) -
            plan.steps.begin());
    };
    const std::size_t registration = index_of(StepKind::registration);
    const std::size_t integration = index_of(StepKind::integration);
    REQUIRE(plan.steps[registration].outputs.size() == 3);
    // The registration of one light fails as its file cannot be written: the stack takes two.
    const fs::path blocked = plan.steps[registration].outputs[0];
    fs::create_directories(blocked / "in_the_way");
    {
        const RunReport report = run(plan);
        REQUIRE(report.steps[registration].state == StepState::done_with_failures);
        REQUIRE(report.steps[integration].frames_done == 2);
    }
    // The cause gone, and another registered light removed: the registration is made again, and
    // the run stops as the next step begins, its record saying the registration is done.
    fs::remove_all(blocked);
    fs::remove(plan.steps[registration].outputs[1]);
    {
        const CrashAt crash(plan, StepKind::measures, RunPoint::cleared);
        REQUIRE(run_to_crash(plan));
    }
    // The run goes on and stops again as the integration begins, Frame Review made.
    {
        const CrashAt crash(plan, StepKind::integration, RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    // Frame Review and the integration read what the registration made again: they are made
    // again, and the stack takes all three lights, as a whole run does.
    const RunReport resumed = run(plan);
    require_done(plan, resumed);
    CHECK(resumed.steps[integration].earlier.empty());
    CHECK(resumed.steps[integration].frames_done == 3);
    same_results(folder / "whole", out);
}

TEST_CASE("A record of preprocessing that lists a file its plan does not make is not trusted, and "
          "the file stays",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_foreign");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path precious = folder / "precious.txt";
    const std::string form = "it lists {1} among the files of a step, which the plan does not "
                             "make in the output folder";
    struct Case {
        std::string name;
        /// The file listed: outside the output folder, or in it.
        bool outside;
        /// The step's settings changed after the stop: its entry is of another digest.
        bool changed;
    };
    for (const Case& each : {Case{"outside", true, false}, Case{"inside", false, false},
                             Case{"outside_changed", true, true}}) {
        INFO(each.name);
        const fs::path out = folder / ("out_" + each.name);
        Arrangement arrangement = arrangement_of(folder / "frames", out);
        Plan plan = plan_of(arrangement);
        {
            const CrashAt crash(plan, StepKind::calibration, RunPoint::started);
            REQUIRE(run_to_crash(plan));
        }
        const fs::path file = each.outside ? precious : out / "notes.txt";
        starbench::test::write_file(file, "mine");
        const fs::path journal = starbench::preprocessing::journal_path(out);
        std::string text = starbench::test::read_file(journal);
        const std::size_t at = text.find("\"writing\": [");
        REQUIRE(at != std::string::npos);
        text.insert(at + std::string("\"writing\": [").size(),
                    json_string(each.outside ? text_of(file) : "notes.txt") + ", ");
        starbench::test::write_file(journal, text);
        if (each.changed) {
            arrangement.settings.of(ProcessId::calibration)
                .all.set_from_text("output_pedestal", "250");
            plan = plan_of(arrangement);
        }
        const auto reuse = starbench::preprocessing::plan_reuse(plan);
        CHECK(reuse.trust == JournalTrust::damaged);
        CHECK(reuse.reason_form == form);
        const auto forms = starbench::preprocessing::journal_reason_forms();
        CHECK(std::find(forms.begin(), forms.end(), form) != forms.end());
        refused_then_replaced(arrangement);
        CHECK(starbench::test::read_file(file) == "mine");
    }
    // A step of another digest may list a file in the output folder that the plan does not
    // make, a file of an earlier plan: the record stays trusted, and the file is not removed.
    const fs::path out = folder / "out_inside_changed";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    {
        const Plan plan = plan_of(arrangement);
        const CrashAt crash(plan, StepKind::calibration, RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    starbench::test::write_file(out / "notes.txt", "mine");
    const fs::path journal = starbench::preprocessing::journal_path(out);
    std::string text = starbench::test::read_file(journal);
    const std::size_t at = text.find("\"writing\": [");
    REQUIRE(at != std::string::npos);
    text.insert(at + std::string("\"writing\": [").size(), "\"notes.txt\", ");
    starbench::test::write_file(journal, text);
    arrangement.settings.of(ProcessId::calibration).all.set_from_text("output_pedestal", "250");
    const Plan plan = plan_of(arrangement);
    CHECK(starbench::preprocessing::plan_reuse(plan).trust == JournalTrust::trusted);
    require_done(plan, run(plan));
    CHECK(starbench::test::read_file(out / "notes.txt") == "mine");
}

TEST_CASE("A run of preprocessing that did not go on from a trusted record and stops decides on "
          "resuming as it decided at its start, after any number of stops",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_start");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    arrangement.settings.of(ProcessId::integration).all.set_from_text("rejection_maps", "true");
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    struct Case {
        std::string name;
        /// Replace over the results of an earlier run, with its record or without it; or Skip
        /// into a folder without results, with no record or a damaged one.
        enum class Start { replace, replace_none, skip_none, skip_damaged } start;
        /// The steps the runs stop in, one after the other.
        std::vector<StepKind> stops;
    };
    using Start = Case::Start;
    for (const Case& each :
         {Case{"replace_master", Start::replace, {StepKind::master}},
          Case{"replace_twice", Start::replace, {StepKind::calibration, StepKind::integration}},
          Case{"replace_none_master", Start::replace_none, {StepKind::master}},
          Case{"replace_none_twice",
               Start::replace_none,
               {StepKind::calibration, StepKind::integration}},
          Case{"skip_none_twice", Start::skip_none, {StepKind::master, StepKind::registration}},
          Case{"skip_damaged_twice",
               Start::skip_damaged,
               {StepKind::calibration, StepKind::integration}}}) {
        INFO(each.name);
        const fs::path out = folder / ("out_" + each.name);
        arrangement.output_folder = text_of(out);
        arrangement.run.existing = starbench::ExistingResults::skip;
        const Plan earlier = plan_of(arrangement);
        require_done(earlier, run(earlier));
        const fs::path journal = starbench::preprocessing::journal_path(out);
        if (each.start == Start::replace || each.start == Start::replace_none) {
            // The earlier results are of the same digests, but each master holds other values
            // under its size and time: a step taken of them would show in every result.
            for (const Step& step : earlier.steps) {
                if (step.kind != StepKind::master) {
                    continue;
                }
                const auto time = fs::last_write_time(step.output);
                std::string bytes = starbench::test::read_file(step.output);
                bytes[bytes.size() - 1] = static_cast<char>(bytes[bytes.size() - 1] ^ 0x55);
                starbench::test::write_file(step.output, bytes);
                fs::last_write_time(step.output, time);
            }
            if (each.start == Start::replace_none) {
                fs::remove(journal);
            }
            arrangement.run.existing = starbench::ExistingResults::replace;
        } else {
            // No results: Skip makes every step.
            fs::remove_all(out);
            if (each.start == Start::skip_damaged) {
                fs::create_directories(journal.parent_path());
                starbench::test::write_file(journal, "{ damaged");
            }
        }
        for (const StepKind stop : each.stops) {
            INFO(starbench::preprocessing::step_kind_identifier(stop));
            const Plan plan = plan_of(arrangement);
            {
                const CrashAt crash(plan, stop, RunPoint::started);
                REQUIRE(run_to_crash(plan));
            }
            // Resumed as Skip, as the window and the command line resume a run.
            arrangement.run.existing = starbench::ExistingResults::skip;
            for (const Finding& problem : problems_of(plan_of(arrangement))) {
                FAIL_CHECK(problem.text());
            }
        }
        const Plan plan = plan_of(arrangement);
        const RunReport resumed = run(plan);
        require_done(plan, resumed);
        // Every step of the stop and after it is made in the run that goes on.
        const auto first_stop = static_cast<std::size_t>(
            std::find_if(plan.steps.begin(), plan.steps.end(),
                         [&](const Step& step) { return step.kind == each.stops.back(); }) -
            plan.steps.begin());
        for (std::size_t i = first_stop; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title);
            CHECK(resumed.steps[i].earlier.empty());
        }
        // Nothing of the earlier run is taken: the results, and only they, are those of a whole
        // run.
        same_results(folder / "whole", out);
    }
}

TEST_CASE("The registration record of a target is written again where a registration before it "
          "was made again, also after a stop between them",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_coupled");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"R", "G", "B"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    const fs::path out = folder / "out";
    arrangement.output_folder = text_of(out);
    const Plan plan = plan_of(arrangement);
    std::vector<std::size_t> registrations;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        if (plan.steps[i].kind == StepKind::registration) {
            registrations.push_back(i);
        }
    }
    REQUIRE(registrations.size() == 3);
    const std::size_t first = registrations.front();
    const std::size_t last = registrations.back();
    REQUIRE(plan.steps[first].record.empty());
    REQUIRE_FALSE(plan.steps[last].record.empty());
    // The registration of a light of the first group fails as its file cannot be written: the
    // target's record lacks it.
    const fs::path blocked = plan.steps[first].outputs[0];
    fs::create_directories(blocked / "in_the_way");
    REQUIRE(run(plan).steps[first].state == StepState::done_with_failures);
    // The cause gone, and another light of the group removed: its registration is made again,
    // and the run stops as soon as the record says it is done.
    fs::remove_all(blocked);
    fs::remove(plan.steps[first].outputs[1]);
    {
        const CrashAt crash(plan, StepKind::registration, RunPoint::recorded);
        REQUIRE(run_to_crash(plan));
    }
    // The registration that writes the target's record read the first: it is made again, and
    // the record holds every light, as that of a whole run.
    const RunReport resumed = run(plan);
    require_done(plan, resumed);
    CHECK(resumed.steps[last].earlier.empty());
    same_results(folder / "whole", out);
}

TEST_CASE("A file that a stopped run of preprocessing wrote stays its own when the plan changes, "
          "and is made again",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_owned");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    arrangement.run.intermediates = Intermediates::keep_calibrated;
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    for (const bool format : {true, false}) {
        if (format && !starbench::format_available(starbench::FileFormat::xisf)) {
            continue;
        }
        INFO((format ? "another format" : "a light left out"));
        const fs::path out = folder / (format ? "out_format" : "out_light");
        arrangement.output_folder = text_of(out);
        {
            // The calibrated lights are written; the record says the calibration runs.
            const Plan plan = plan_of(arrangement);
            const CrashAt crash(plan, StepKind::calibration, RunPoint::published);
            REQUIRE(run_to_crash(plan));
        }
        // Another plan, whose calibration makes other files, starts and stops.
        Arrangement changed = arrangement;
        if (format) {
            changed.run.format = starbench::FileFormat::xisf;
        } else {
            const auto light = std::find_if(
                changed.frames.begin(), changed.frames.end(), [](const ArrangedFrame& frame) {
                    return frame.path.find("M31_L_0_2") != std::string::npos;
                });
            REQUIRE(light != changed.frames.end());
            changed.frames.erase(light);
        }
        {
            const Plan plan = plan_of(changed);
            const CrashAt crash(plan, StepKind::calibration, RunPoint::started);
            REQUIRE(run_to_crash(plan));
        }
        // The first plan again: the lights it wrote are the run's own, and are made again.
        const Plan plan = plan_of(arrangement);
        for (const Finding& problem : problems_of(plan)) {
            FAIL_CHECK(problem.text());
        }
        require_done(plan, run(plan));
        // The masters the other format made are files of an earlier plan: they stay.
        std::vector<fs::path> other;
        for (const auto& entry : fs::recursive_directory_iterator(out)) {
            if (entry.path().extension() == ".xisf") {
                other.push_back(entry.path());
            }
        }
        CHECK(other.empty() == !format);
        for (const fs::path& file : other) {
            CHECK_THAT(text_of(file.filename()), ContainsSubstring("aster"));
            fs::remove(file);
        }
        same_results(folder / "whole", out);
    }
}

TEST_CASE("A step of preprocessing whose record cannot be written before it writes writes nothing "
          "and fails",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_unwritable");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "whole");
    const Plan whole = plan_of(arrangement);
    require_done(whole, run(whole));
    const fs::path out = folder / "out";
    arrangement.output_folder = text_of(out);
    const Plan plan = plan_of(arrangement);
    const std::size_t calibration = static_cast<std::size_t>(
        std::find_if(plan.steps.begin(), plan.steps.end(),
                     [](const Step& step) { return step.kind == StepKind::calibration; }) -
        plan.steps.begin());
    // As the calibration's files in its way are removed, the record can no longer be written.
    const auto snapshot = starbench::preprocessing::journal_path(out);
    starbench::preprocessing::detail::run_seam = [&](RunPoint point, std::size_t step) {
        if (point == RunPoint::cleared && step == calibration) {
            fs::rename(snapshot, folder / "saved.json");
            fs::create_directory(snapshot);
        }
    };
    const RunReport report = run(plan);
    starbench::preprocessing::detail::run_seam = nullptr;
    CHECK(report.steps[calibration].state == StepState::failed);
    CHECK_THAT(report.steps[calibration].reason,
               ContainsSubstring("The record of the run cannot be written"));
    for (const fs::path& output : plan.steps[calibration].outputs) {
        CHECK_FALSE(fs::exists(output));
    }
    for (std::size_t i = calibration + 1; i < plan.steps.size(); ++i) {
        CHECK(report.steps[i].state != StepState::done);
    }
    // Written again, the record lets the run go on to the results of a whole run.
    fs::remove(snapshot);
    fs::rename(folder / "saved.json", snapshot);
    require_done(plan, run(plan));
    same_results(folder / "whole", out);
}

TEST_CASE("Each list of a record of preprocessing holds files its plan makes, each under the step "
          "that makes it, or files of an earlier plan in the output folder",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_journal_lists");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    const fs::path precious = folder / "precious.txt";
    starbench::test::write_file(precious, "mine");
    const std::string form = "it lists {1} among the files of a step, which the plan does not "
                             "make in the output folder";
    struct Case {
        std::string name;
        bool trusted;
    };
    for (const Case& each : {Case{"outputs", false}, Case{"files", false}, Case{"found", false},
                             Case{"files_earlier", true}, Case{"files_outside", false}}) {
        INFO(each.name);
        const fs::path out = folder / ("out_" + each.name);
        const Arrangement arrangement = arrangement_of(folder / "frames", out);
        const Plan plan = plan_of(arrangement);
        require_done(plan, run(plan));
        starbench::test::write_file(out / "notes.txt", "mine");
        const auto digests = starbench::preprocessing::step_digests(plan);
        const auto calibration =
            std::find_if(plan.steps.begin(), plan.steps.end(),
                         [](const Step& step) { return step.kind == StepKind::calibration; });
        const auto& digest = digests[static_cast<std::size_t>(calibration - plan.steps.begin())];
        // A file of the record, under the calibration's key and its present digest or another.
        const auto file_entry = [&](const std::string& path, const std::string& step_digest) {
            return "{\"path\": " + json_string(path) +
                   ", \"size\": 4, \"time\": \"1\", \"step\": \"" +
                   digest.key + "\", \"digest\": \"" + step_digest + "\", \"generation\": \"" +
                   (each.name == "found" ? "" : "0123456789abcdef") + "\"}";
        };
        const fs::path journal = starbench::preprocessing::journal_path(out);
        std::string text = starbench::test::read_file(journal);
        const auto insert_after = [&](std::string_view part, const std::string& what) {
            const std::size_t at = text.find(part);
            REQUIRE(at != std::string::npos);
            text.insert(at + part.size(), what);
        };
        if (each.name == "outputs") {
            // The first entry, the calibration's, of the present digest.
            insert_after("\"outputs\": [", "\"notes.txt\", ");
        } else if (each.name == "files") {
            insert_after("\"files\": [", file_entry("notes.txt", digest.digest) + ", ");
        } else if (each.name == "found") {
            const std::size_t at = text.find("\"files\": [");
            REQUIRE(at != std::string::npos);
            text.insert(at, "\"found\": {\"replaced\": [" + file_entry("notes.txt", digest.digest) +
                                "]}, ");
        } else if (each.name == "files_earlier") {
            insert_after("\"files\": [", file_entry("notes.txt", std::string(64, 'a')) + ", ");
        } else {
            insert_after("\"files\": [",
                         file_entry(text_of(precious), std::string(64, 'a')) + ", ");
        }
        starbench::test::write_file(journal, text);
        const auto reuse = starbench::preprocessing::plan_reuse(plan);
        if (each.trusted) {
            CHECK(reuse.trust == JournalTrust::trusted);
            const RunReport report = run(plan);
            require_done(plan, report);
            CHECK(made_steps(report).empty());
        } else {
            CHECK(reuse.trust == JournalTrust::damaged);
            CHECK(reuse.reason_form == form);
            refused_then_replaced(arrangement);
        }
        CHECK(starbench::test::read_file(out / "notes.txt") == "mine");
        CHECK(starbench::test::read_file(precious) == "mine");
    }
}

namespace {

/// The notes of a plan where the review before integrating is on, and where lights are left out
/// by hand.
constexpr std::string_view review_form =
    "Review before integrating is on for {1} stack(s): the run of the Preprocessing window stops "
    "for their review before local normalisation and integration; the command line, Python and "
    "assistants do not stop and integrate the lights the rules keep.";
constexpr std::string_view by_hand_form = "{1}: {2} light(s) are left out by hand at its review.";
constexpr std::string_view by_hand_unused_form =
    "{1} light(s) left out by hand are in no stack of the plan, such as {2}; they change "
    "nothing.";

/// Writes a light of the nights of twice the sky's background, which a rule on the background
/// leaves out; its path.
fs::path write_bright_light(const fs::path& frames) {
    starbench::test::SyntheticFrame bright;
    bright.width = starbench::test::nights_width;
    bright.height = starbench::test::nights_height;
    bright.filter = "L";
    bright.object = "M 31";
    bright.local_time = "2026-11-13T22:00:00";
    bright.seed = 400;
    bright.stars = &starbench::test::nights_field();
    bright.sky = 0.1;
    bright.shift_x = 1.5;
    bright.hot_pixels = starbench::test::nights_hot_pixels();
    const fs::path path = frames / "lights" / "M31_L_bright.fits";
    starbench::test::write_synthetic_frame(path, bright);
    return path;
}

/// Runs the plan as the Preprocessing window does: it stops for the review before integrating.
RunReport run_stopping(const Plan& plan, const starbench::ExecutionContext& context = {}) {
    INFO(starbench::preprocessing::findings_text(plan.findings));
    REQUIRE(plan.runnable());
    return starbench::preprocessing::run_plan(plan, context, nullptr, &nights_catalogue(),
                                              starbench::preprocessing::RunStop::for_review);
}

/// The indices of the steps of the kinds.
std::set<std::size_t> steps_of(const Plan& plan, std::initializer_list<StepKind> kinds) {
    std::set<std::size_t> steps;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        if (std::find(kinds.begin(), kinds.end(), plan.steps[i].kind) != kinds.end()) {
            steps.insert(i);
        }
    }
    return steps;
}

/// The key of the stack of the measures step of the plan (one stack).
std::string stack_key(const Plan& plan) {
    for (const Step& step : plan.steps) {
        if (step.kind == StepKind::measures) {
            return step.scope.key;
        }
    }
    return {};
}

/// The step of a kind, first of the plan.
std::size_t step_index(const Plan& plan, StepKind kind) {
    const std::set<std::size_t> steps = steps_of(plan, {kind});
    REQUIRE_FALSE(steps.empty());
    return *steps.begin();
}

/// A run stopped for the review: the steps after the measures of the stack wait, the others are
/// done, nothing of the stack is written, and the record and the logs say so.
void require_waiting(const Plan& plan, const RunReport& report) {
    using starbench::preprocessing::JournalRunState;
    const std::set<std::size_t> after =
        steps_of(plan, {StepKind::local_normalisation, StepKind::integration, StepKind::drizzle});
    REQUIRE(report.steps.size() == plan.steps.size());
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        INFO(plan.steps[i].title << ": " << report.steps[i].summary << " "
                                 << report.steps[i].reason);
        CHECK(report.steps[i].state == (after.count(i) > 0 ? StepState::waiting : StepState::done));
    }
    CHECK_FALSE(report.cancelled);
    CHECK(report.waiting == std::vector<std::string>{stack_key(plan)});
    CHECK(report.seconds > 0.0);
    const auto reading = starbench::preprocessing::read_journal(plan.output_folder);
    REQUIRE(reading.run.has_value());
    CHECK(reading.run->state == JournalRunState::waiting);
    CHECK(reading.run->waiting == report.waiting);
    CHECK(reading.run->stops_for_review);
    CHECK(reading.run->seconds > 0.0);
    CHECK_THAT(starbench::test::read_file(plan.output_folder / "logs" / "report.txt"),
               ContainsSubstring("Waiting for the review of 1 stack(s): "));
    CHECK_THAT(starbench::test::read_file(plan.output_folder / "logs" / "report.json"),
               ContainsSubstring("\"waiting\": ["));
}

} // namespace

TEST_CASE("A run of preprocessing that stops for the review before integrating waits, and goes "
          "on with the bits of a run whose rule leaves out the lights left out by hand",
          "[preprocessing][preprocessing_journal]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_review_stop");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    const fs::path bright = write_bright_light(folder / "frames");
    // The run to compare with: the rule leaves the bright light out.
    Arrangement ruled = arrangement_of(folder / "frames", folder / "ruled");
    ruled.settings.of(ProcessId::frame_review)
        .all.set_from_text("rules", "background above factor 1.5 on");
    const Plan ruled_plan = plan_of(ruled);
    const RunReport ruled_report = run(ruled_plan);
    require_done(ruled_plan, ruled_report);
    CHECK(ruled_report.steps[step_index(ruled_plan, StepKind::integration)].frames_done == 4);

    // Reviewed: the rule keeps every light, the review is on.
    Arrangement reviewed = arrangement_of(folder / "frames", folder / "reviewed");
    auto& review = reviewed.settings.of(ProcessId::frame_review).all;
    review.set_from_text("rules", "background above factor 100 on");
    review.set_from_text("review", "true");
    const Plan first = plan_of(reviewed);
    CHECK(count_form(first.findings, review_form) == 1);
    CHECK(first.steps[step_index(first, StepKind::measures)].review);
    // The command line and the others do not stop: the plan alone does not.
    const RunReport stopped = run_stopping(first);
    require_waiting(first, stopped);
    CHECK_FALSE(fs::exists(first.output_folder / "stacks"));

    // The bright light left out by hand: what was made before the stop is taken, local
    // normalisation and integration are made without the light.
    reviewed.left_out = {text_of(bright)};
    const Plan continued = plan_of(reviewed);
    CHECK(count_form(continued.findings, by_hand_form) == 1);
    const RunReport going_on = run(continued);
    require_done(continued, going_on);
    const std::set<std::size_t> after =
        steps_of(continued, {StepKind::local_normalisation, StepKind::integration});
    CHECK(made_steps(going_on) == after);
    const std::size_t integration = step_index(continued, StepKind::integration);
    CHECK(going_on.steps[integration].frames_done == 4);
    bool said = false;
    for (const std::string& detail : going_on.steps[integration].details) {
        said = said || (detail.starts_with("M31_L_bright") &&
                        detail.ends_with(": left out by hand at the review"));
    }
    CHECK(said);
    CHECK(going_on.seconds > 0.0);
    CHECK(going_on.waiting.empty());
    CHECK(starbench::preprocessing::read_journal(continued.output_folder).run->state ==
          starbench::preprocessing::JournalRunState::done);
    CHECK_THAT(starbench::test::read_file(continued.output_folder / "logs" / "report.txt"),
               ContainsSubstring("(the steps taken from earlier runs not counted)"));
    // The same stack, bit for bit but for the time of the save, as the run whose rule left the
    // light out.
    const fs::path stack = fs::path("stacks") / "M_31_L.fits";
    REQUIRE(fs::exists(folder / "ruled" / stack));
    CHECK(starbench::test::without_written_date(
              starbench::test::read_file(folder / "ruled" / stack)) ==
          starbench::test::without_written_date(
              starbench::test::read_file(folder / "reviewed" / stack)));

    // A run that stops again finds nothing to wait for: everything is taken.
    const RunReport again = run_stopping(continued);
    require_done(continued, again);
    CHECK(made_steps(again).empty());
    CHECK(again.waiting.empty());

    // The light taken back: the hand choices are in the digests of the steps after the review,
    // which are made again with every light; the light alone is no stack's.
    reviewed.left_out.clear();
    const Plan taken_back = plan_of(reviewed);
    CHECK(count_form(taken_back.findings, by_hand_form) == 0);
    const RunReport all = run_stopping(taken_back);
    // The steps after the review are to be made: the run waits for the review again.
    require_waiting(taken_back, all);
    const RunReport integrated = run(taken_back);
    require_done(taken_back, integrated);
    CHECK(made_steps(integrated) == after);
    CHECK(integrated.steps[integration].frames_done == 5);
    reviewed.left_out = {text_of(folder / "frames" / "none.fits")};
    CHECK(count_form(plan_of(reviewed).findings, by_hand_unused_form) == 1);
}

TEST_CASE("A run of preprocessing that waits for the review goes on as its record decides after "
          "a change of frames or settings, a cancel or a crash",
          "[preprocessing][preprocessing_journal]") {
    using starbench::preprocessing::JournalRunState;
    using starbench::preprocessing::detail::RunPoint;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_review_change");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    const Plan plan = plan_of(arrangement);
    require_waiting(plan, run_stopping(plan));

    SECTION("A changed rule: the measures are made again, the registrations taken") {
        arrangement.settings.of(ProcessId::frame_review)
            .all.set_from_text("rules", "background above factor 50 on");
        const Plan changed = plan_of(arrangement);
        const RunReport report = run(changed);
        require_done(changed, report);
        const std::set<std::size_t> made = made_steps(report);
        INFO(titles(changed, made));
        CHECK(made == steps_of(changed, {StepKind::measures, StepKind::local_normalisation,
                                         StepKind::integration}));
    }
    SECTION("A light removed: the stack is integrated without it") {
        std::erase_if(arrangement.frames, [](const ArrangedFrame& frame) {
            return frame.path.find("lights") != std::string::npos &&
                   frame.path.ends_with("_3.fits");
        });
        const Plan changed = plan_of(arrangement);
        const RunReport report = run(changed);
        require_done(changed, report);
        CHECK(report.steps[step_index(changed, StepKind::integration)].frames_done == 3);
        for (const std::size_t master : steps_of(changed, {StepKind::master})) {
            CHECK(made_steps(report).count(master) == 0);
        }
    }
    SECTION("The review option off: the run goes on as well, nothing before is made again") {
        arrangement.settings.of(ProcessId::frame_review).all.set_from_text("review", "false");
        const Plan changed = plan_of(arrangement);
        CHECK(count_form(changed.findings, review_form) == 0);
        const RunReport report = run_stopping(changed);
        require_done(changed, report);
        CHECK(made_steps(report) ==
              steps_of(changed, {StepKind::local_normalisation, StepKind::integration}));
    }
    SECTION("Cancelled while it would stop: cancelled, not waiting") {
        arrangement.run.existing = starbench::ExistingResults::replace;
        const Plan again = plan_of(arrangement);
        std::atomic<bool> cancel{true};
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        const RunReport report = run_stopping(again, context);
        CHECK(report.cancelled);
        CHECK(report.waiting.empty());
        for (const auto& step : report.steps) {
            CHECK(step.state != StepState::waiting);
        }
        CHECK(starbench::preprocessing::read_journal(out).run->state == JournalRunState::cancelled);
    }
    SECTION("A crash as it goes on: resumed, the results of a whole run") {
        // The record read anew, as by another process: the run waits, and nothing holds the
        // folder.
        CHECK(starbench::preprocessing::read_journal(out).run->state == JournalRunState::waiting);
        {
            const CrashAt crash(plan, StepKind::integration, RunPoint::started);
            REQUIRE(run_to_crash(plan));
        }
        const auto crashed = starbench::preprocessing::read_journal(out);
        REQUIRE(crashed.run.has_value());
        CHECK(crashed.run->state == JournalRunState::running);
        CHECK_FALSE(crashed.run->stops_for_review);
        const Plan resumed = plan_of(starbench::preprocessing::resumed_arrangement(out));
        require_done(resumed, run(resumed));
        // A whole run without the review, into another folder.
        Arrangement whole = arrangement_of(folder / "frames", folder / "whole");
        const Plan whole_plan = plan_of(whole);
        require_done(whole_plan, run(whole_plan));
        same_results(folder / "whole", out);
    }
}

namespace {
Arrangement lights_only(const fs::path& folder, const fs::path& output) {
    auto a = arrangement_of(folder, output);
    a.run.intermediates = Intermediates::keep_all;
    for (auto process : {ProcessId::calibration, ProcessId::cosmetic_correction}) {
        a.settings.of(process).on = false;
    }
    return a;
}

void make_lights(const fs::path& folder, double gain, double exposure, bool bayer,
                 unsigned count = 3) {
    fs::create_directories(folder);
    starbench::test::SyntheticFrame light;
    light.width = starbench::test::nights_width;
    light.height = starbench::test::nights_height;
    light.stars = &starbench::test::nights_field();
    light.object = "M 31";
    light.filter = bayer ? "" : "R";
    light.bayer = bayer ? "RGGB" : "";
    light.gain = gain;
    light.exposure = exposure;
    for (unsigned i = 0; i < count; ++i) {
        light.seed = static_cast<unsigned>(gain) + i;
        light.shift_x = i;
        starbench::test::write_synthetic_frame(folder / ("light" + std::to_string(i) + ".fits"),
                                               light);
    }
}
} // namespace

TEST_CASE("Preprocessing never adopts a file from an intention to write",
          "[preprocessing][preprocessing_journal][record_basis]") {
    using starbench::preprocessing::detail::RunPoint;
    const auto root = starbench::test::fresh_directory("journal_alternate");
    make_lights(root / "a", 100, 60, true);
    make_lights(root / "b", 200, 60, true);
    const auto a = plan_of(lights_only(root / "a", root / "out"));
    const auto b = plan_of(lights_only(root / "b", root / "out"));
    const auto i = step_index(a, StepKind::debayer);
    REQUIRE(a.steps[i].outputs == b.steps[i].outputs);
    {
        const CrashAt stop(a, StepKind::debayer, RunPoint::started);
        REQUIRE(run_to_crash(a));
    }
    SECTION("foreign file") {
        const auto file = a.steps[i].outputs.front();
        fs::create_directories(file.parent_path());
        starbench::test::write_file(file, "mine");
        CHECK_FALSE(problems_of(a).empty());
        CHECK_FALSE(starbench::preprocessing::plan_reuse(a).unknown.empty());
    }
    SECTION("different gain") {
        require_done(b, run(b));
        const auto resumed = run(a);
        require_done(a, resumed);
        CHECK(resumed.steps[i].taken.empty());
        const auto whole = plan_of(lights_only(root / "a", root / "whole"));
        require_done(whole, run(whole));
        same_results(whole.output_folder, a.output_folder);
    }
}

TEST_CASE("Preprocessing resumes registrations made before candidate counts were stored",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_fitted_count");
    auto nights = small_nights({"L"}, 3);
    nights.nights = 2;
    starbench::test::write_synthetic_nights(root / "frames", nights);
    // A compact spot in the second group is detected but too sharp to fit.
    const auto file = root / "frames" / "lights" / "M31_L_1_0.fits";
    auto light = starbench::load_image(file);
    for (std::size_t y = 7; y <= 9; ++y) {
        for (std::size_t x = 7; x <= 9; ++x) {
            light.at(x, y) += 0.02F;
        }
    }
    light.at(8, 8) += 0.2F;
    starbench::save_image(light, file);
    auto arrangement = arrangement_of(root / "frames", root / "out");
    arrangement.settings.of(ProcessId::cosmetic_correction).on = false;
    auto& review = arrangement.settings.of(ProcessId::frame_review).all;
    review.set_from_text("weight_formula", "stars");
    review.set_from_text("rules", "stars above value 30 on");
    auto& integration = arrangement.settings.of(ProcessId::integration).all;
    integration.set_from_text("weights", "formula");
    integration.set_from_text("weight_formula", "stars");
    integration.set_from_text("weighted_copies", "true");
    integration.set_from_text("reference", "best");
    const auto plan = plan_of(arrangement);
    const auto i = step_index(plan, StepKind::registration);
    REQUIRE(steps_of(plan, {StepKind::registration}).size() == 2);
    {
        // A stop between groups remakes both registrations. Stop after both so that
        // the run takes a record of each format from the journal.
        const CrashAt stop(plan, StepKind::measures, detail::RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    auto journal = read_journal(plan.output_folder).journal;
    auto& step = journal.steps.at(step_digests(plan)[i].key);
    auto record = starbench::parse_registration_record(step.record);
    REQUIRE_FALSE(record.frames.empty());
    for (auto& frame : record.frames) {
        REQUIRE(frame.candidates);
        CHECK(step.measures.at(frame.output).stars == static_cast<double>(*frame.candidates));
        frame.candidates.reset();
        step.measures.at(frame.output).stars = static_cast<double>(frame.stars);
    }
    step.record = starbench::registration_record_text(record);
    starbench::test::write_file(journal_path(plan.output_folder),
                                journal_json(journal, plan.output_folder));
    REQUIRE(plan_reuse(plan).trust == JournalTrust::trusted);
    const auto resumed = run(plan);
    require_done(plan, resumed);
    CHECK_FALSE(resumed.steps.at(i).taken.empty());
    CHECK(std::ranges::any_of(resumed.log, [](const auto& line) {
        return line.find("fitted stars") != std::string::npos;
    }));
    const auto j = step_index(plan, StepKind::integration);
    REQUIRE(plan.steps[j].inputs.size() == 6);
    const auto saved = read_journal(plan.output_folder).journal;
    const auto digests = step_digests(plan);
    const auto& checked = saved.steps.at(digests[step_index(plan, StepKind::measures)].key);
    std::map<fs::path, double> fitted;
    bool different = false;
    double best = 0.0;
    for (const auto k : steps_of(plan, {StepKind::registration})) {
        const auto part =
            starbench::parse_registration_record(saved.steps.at(digests[k].key).record);
        for (const auto& frame : part.frames) {
            REQUIRE(frame.candidates.has_value() == (k != i));
            different |= frame.candidates && *frame.candidates != frame.stars;
            fitted[frame.output] = static_cast<double>(frame.stars);
            best = std::max(best, fitted[frame.output]);
        }
    }
    REQUIRE(different);
    for (const auto& [path, count] : fitted) {
        CAPTURE(path, count, best);
        CHECK(checked.measures.at(path).weight == Catch::Approx(count / best));
        CHECK((std::ranges::find(checked.kept, path) != checked.kept.end()) == (count <= 30));
        if (count > 30) {
            continue;
        }
        const auto image = starbench::load_image(plan.steps[j].weighted_copies.at(path));
        const auto weights = starbench::image_weights(image.metadata(), 1);
        REQUIRE(weights.size() == 1);
        CHECK(weights.front() == Catch::Approx(count / 30.0));
    }
    CHECK(plan_reuse(plan).trust == JournalTrust::trusted);
}

TEST_CASE("Preprocessing refuses a foreign kept light",
          "[preprocessing][preprocessing_journal][record_basis]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_members");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 3));
    auto a = arrangement_of(root / "frames", root / "out");
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    const auto plan = plan_of(a);
    require_waiting(plan, run_stopping(plan));
    auto journal = read_journal(plan.output_folder).journal;
    const auto digests = step_digests(plan);
    auto& measures = journal.steps.at(digests[step_index(plan, StepKind::measures)].key);
    auto& registration = journal.steps.at(digests[step_index(plan, StepKind::registration)].key);
    const auto other = root / "other.fits";
    fs::copy_file(measures.kept.front(), other);
    SECTION("foreign light") { measures.kept.front() = other; }
    SECTION("duplicate") { measures.kept.front() = measures.kept.back(); }
    SECTION("also left out") { measures.left_out.push_back(measures.kept.front()); }
    SECTION("wrong measures") {
        registration.measures[other] = registration.measures.begin()->second;
    }
    SECTION("wrong reference") {
        journal.steps.at(digests[step_index(plan, StepKind::reference)].key).reference = other;
    }
    SECTION("wrong registration") {
        auto record = starbench::parse_registration_record(registration.record);
        record.frames.front().output = other;
        registration.record = starbench::registration_record_text(record);
    }
    starbench::test::write_file(journal_path(plan.output_folder),
                                journal_json(journal, plan.output_folder));
    CHECK(plan_reuse(plan).trust == JournalTrust::damaged);
    CHECK_THROWS(run(plan));
    CHECK(fs::exists(other));
}

TEST_CASE("Preprocessing replays complete publications before a torn tail",
          "[preprocessing][preprocessing_journal][record_basis]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_tail");
    make_lights(root / "frames", 100, 60, true);
    const auto plan = plan_of(lights_only(root / "frames", root / "out"));
    const auto i = step_index(plan, StepKind::debayer);
    {
        const CrashAt stop(plan, StepKind::debayer, detail::RunPoint::published);
        REQUIRE(run_to_crash(plan));
    }
    const auto reading = read_journal(plan.output_folder);
    REQUIRE(reading.trust == JournalTrust::trusted);
    const auto log = detail::publication_log(plan.output_folder, reading.journal.publishing);
    starbench::test::write_file(log, starbench::test::read_file(log) + "{");
    const auto resumed = run(plan);
    require_done(plan, resumed);
    CHECK(resumed.steps[i].taken == plan.steps[i].outputs);
    CHECK_FALSE(fs::exists(log));
}

TEST_CASE("Preprocessing drops removed producers from the combined registration",
          "[preprocessing][preprocessing_journal][record_basis]") {
    const auto root = starbench::test::fresh_directory("journal_removed");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"G", "R"}, 3));
    auto a = lights_only(root / "frames" / "lights", root / "out");
    const auto initial = plan_of(a);
    const auto last = *steps_of(initial, {StepKind::registration}).rbegin();
    const auto& group = initial.steps[last];
    a.references[group.target] = text_of(group.inputs.front());
    const auto both = plan_of(a);
    require_done(both, run(both));
    std::erase_if(a.frames, [&](const auto& f) {
        return std::find(group.inputs.begin(), group.inputs.end(), fs::path(f.path)) ==
               group.inputs.end();
    });
    const auto one = plan_of(a);
    const auto done = run(one);
    require_done(one, done);
    CHECK(done.steps[step_index(one, StepKind::registration)].earlier.empty());
    CHECK(starbench::read_registration_record(group.record).frames.size() == 3);
    // Compare the remaining plan's files. Removed groups retain their unrelated intermediates.
    a.output_folder = text_of(root / "fresh");
    const auto fresh = plan_of(a);
    require_done(fresh, run(fresh));
    for (const auto& file : results_below(fresh.output_folder)) {
        INFO(file);
        CHECK(result_bytes(fresh.output_folder, file) == result_bytes(one.output_folder, file));
    }
}

TEST_CASE("Preprocessing waits for alternative colour stacks",
          "[preprocessing][preprocessing_journal][record_basis]") {
    const auto root = starbench::test::fresh_directory("journal_colour");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"R", "G", "B"}, 3));
    make_lights(root / "frames" / "lights" / "short", 100, 30, false);
    auto a = lights_only(root / "frames" / "lights", root / "out");
    a.settings.of(ProcessId::combine_channels).on = true;
    auto plan = plan_of(a);
    const auto colour = step_index(plan, StepKind::colour);
    const auto& needs = plan.steps[colour].needs;
    for (auto i : steps_of(plan, {StepKind::integration})) {
        if (std::find(needs.begin(), needs.end(), i) == needs.end()) {
            for (auto k : steps_of(plan, {StepKind::measures})) {
                if (plan.steps[k].scope.key == plan.steps[i].scope.key) {
                    plan.steps[k].review = true;
                }
            }
        }
    }
    const auto report = run_stopping(plan);
    REQUIRE(report.waiting.size() == 1);
    CHECK(report.steps[colour].state == StepState::waiting);
    CHECK_FALSE(fs::exists(plan.steps[colour].output));
}

TEST_CASE("Preprocessing goes on with the other groups where one fails to register",
          "[preprocessing][preprocessing_journal][record_engine]") {
    const auto root = starbench::test::fresh_directory("journal_failed_group");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"R", "G", "B"}, 3));
    const auto lights = root / "frames" / "lights";
    // Another stack of R, of which no light has stars.
    fs::create_directories(lights / "short");
    starbench::test::SyntheticFrame blank;
    blank.width = starbench::test::nights_width;
    blank.height = starbench::test::nights_height;
    blank.object = "M 31";
    blank.filter = "R";
    blank.gain = 100;
    blank.exposure = 30;
    for (unsigned i = 0; i < 3; ++i) {
        blank.seed = 900 + i;
        starbench::test::write_synthetic_frame(
            lights / "short" / ("light" + std::to_string(i) + ".fits"), blank);
    }
    auto a = lights_only(lights, root / "out");
    a.settings.of(ProcessId::combine_channels).on = true;
    const auto plan = plan_of(a);
    const auto report = run(plan);
    std::set<std::size_t> failed;
    const auto registrations = steps_of(plan, {StepKind::registration});
    REQUIRE(registrations.size() == 4);
    for (const auto i : registrations) {
        if (report.steps[i].state != StepState::done) {
            CHECK(report.steps[i].state == StepState::failed);
            failed.insert(i);
        }
    }
    REQUIRE(failed.size() == 1);
    // The registration that writes the target's record comes after the failed one.
    REQUIRE(*failed.begin() < *registrations.rbegin());
    CHECK(report.steps[step_index(plan, StepKind::colour)].state == StepState::done);
    CHECK(fs::exists(plan.steps[step_index(plan, StepKind::colour)].output));

    using namespace starbench::preprocessing;
    a.settings.of(ProcessId::frame_review).on = true;
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    const auto stopped = run_stopping(plan_of(a));
    REQUIRE(stopped.waiting.size() == 3);
    const auto retry = plan_of(a);
    const auto reuse = plan_reuse(retry);
    REQUIRE(reuse.reviewable.size() == 3);
    for (auto i : reuse.reviewable) {
        CHECK(reuse.steps[i] == StepReuse::make);
    }
    const auto key = stopped.waiting.front();
    for (auto i : registrations) {
        const auto& group = retry.steps[i];
        const auto& measures = retry.steps[*reuse.reviewable.begin()];
        if (group.outputs.front() == measures.inputs.front()) {
            a.left_out.insert(text_of(group.inputs.back()));
        }
    }
    REQUIRE(a.left_out.size() == 1);
    const auto continued = plan_of(a);
    const auto result = run_plan(continued, {}, nullptr, nullptr, RunStop::continue_review);
    CHECK(result.waiting.empty());
    CHECK(result.steps[step_index(continued, StepKind::colour)].state == StepState::done);
    for (auto i : steps_of(continued, {StepKind::integration})) {
        if (continued.steps[i].scope.key == key) {
            CHECK(result.steps[i].frames_done == 2);
        }
    }
    const auto later = run_stopping(continued);
    REQUIRE(later.waiting.size() == 3);
    // The failed group can now register. Its lights were never offered for review.
    blank.stars = &starbench::test::nights_field();
    for (unsigned i = 0; i < 3; ++i) {
        blank.seed = 900 + i;
        starbench::test::write_synthetic_frame(
            lights / "short" / ("light" + std::to_string(i) + ".fits"), blank);
    }
    const auto recovered = plan_of(a);
    const auto again = run_plan(recovered, {}, nullptr, nullptr, RunStop::continue_review);
    CHECK(std::any_of(again.waiting.begin(), again.waiting.end(), [&](const auto& stack) {
        return std::find(later.waiting.begin(), later.waiting.end(), stack) == later.waiting.end();
    }));
}

TEST_CASE("Preprocessing refuses a failed fixed reference even if an old file remains",
          "[preprocessing][preprocessing_journal][record_engine]") {
    const auto root = starbench::test::fresh_directory("journal_fixed");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 4));
    auto a = arrangement_of(root / "frames", root / "out");
    a.run.intermediates = Intermediates::keep_all;
    a.run.existing = starbench::ExistingResults::replace;
    const auto initial = plan_of(a);
    const auto initial_reg = step_index(initial, StepKind::registration);
    const auto cal = step_index(initial, StepKind::calibration);
    const auto& group = initial.steps[cal];
    a.references[initial.steps[initial_reg].target] = text_of(group.inputs.front());
    const auto plan = plan_of(a);
    require_done(plan, run(plan));
    const auto reg = step_index(plan, StepKind::registration);
    const auto fixed = group.outputs.front();
    REQUIRE(plan.steps[reg].registration.reference == fixed);
    starbench::detail::set_calibration_result_hook([&](const fs::path& path) {
        if (path == fixed) {
            throw starbench::ProcessError("Synthetic calibration failure");
        }
    });
    struct Clear {
        ~Clear() { starbench::detail::set_calibration_result_hook({}); }
    } clear;
    const auto report = run(plan);
    REQUIRE(report.steps[cal].state == StepState::done_with_failures);
    REQUIRE(fs::exists(fixed));
    CHECK(report.steps[reg].state == StepState::failed);
    CHECK_THAT(report.steps[reg].reason, ContainsSubstring(text_of(fixed.filename())));
}

TEST_CASE("Preprocessing reports a failed final record in both logs",
          "[preprocessing][preprocessing_journal][record_engine]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_last");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 3));
    auto a = arrangement_of(root / "frames", root / "out");
    bool review = false;
    SECTION("waiting") { review = true; }
    SECTION("done") {}
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", review ? "true" : "false");
    const auto plan = plan_of(a);
    const auto snapshot = journal_path(plan.output_folder);
    const auto last = review ? step_index(plan, StepKind::measures) : plan.steps.size() - 1;
    detail::run_seam = [&](detail::RunPoint point, std::size_t step) {
        if (step == last && point == detail::RunPoint::recorded) {
            fs::rename(snapshot, root / "saved.json");
            fs::create_directory(snapshot);
        }
    };
    struct Clear {
        ~Clear() { detail::run_seam = nullptr; }
    } clear;
    const auto report = run_stopping(plan);
    REQUIRE(fs::is_directory(snapshot));
    CHECK(report.waiting.empty());
    CHECK_FALSE(report.record_error.empty());
    CHECK_THAT(run_report_text(plan, report),
               ContainsSubstring("record of the run cannot be written"));
    CHECK_THAT(run_report_json(plan, report), ContainsSubstring("record_error"));
    const auto log = starbench::test::read_file(plan.output_folder / "logs/run.log");
    CHECK_THAT(log, ContainsSubstring("record of the run cannot be written"));
    CHECK(log.find("Waiting for the review") == std::string::npos);
    CHECK(std::any_of(report.log.begin(), report.log.end(), [](const auto& line) {
        return line.find("record of the run cannot be written") != std::string::npos;
    }));
    detail::run_seam = nullptr;
    fs::remove(snapshot);
    fs::rename(root / "saved.json", snapshot);
    require_done(plan, run(plan));
    a.output_folder = text_of(root / "fresh");
    const auto fresh = plan_of(a);
    require_done(fresh, run(fresh));
    same_results(fresh.output_folder, plan.output_folder);
}

TEST_CASE("Preprocessing resumes drizzle in a moved folder",
          "[preprocessing][preprocessing_journal][record_engine]") {
    const auto root = starbench::test::fresh_directory("journal_moved");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 4));
    auto a = arrangement_of(root / "frames", root / "before");
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    a.settings.of(ProcessId::drizzle_integration).on = true;
    const auto first = plan_of(a);
    require_waiting(first, run_stopping(first));
    fs::rename(root / "before", root / "after");
    a.output_folder = text_of(root / "after");
    const auto moved = plan_of(a);
    require_done(moved, run(moved));
    a.output_folder = text_of(root / "whole");
    const auto whole = plan_of(a);
    require_done(whole, run(whole));
    same_results(whole.output_folder, moved.output_folder);
}

TEST_CASE("Preprocessing observes cancellation before taking results or waiting",
          "[preprocessing][preprocessing_journal][record_engine]") {
    const auto root = starbench::test::fresh_directory("journal_cancel");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 3));
    auto a = arrangement_of(root / "frames", root / "out");
    a.run.intermediates = Intermediates::keep_all;
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    const auto plan = plan_of(a);
    SECTION("waiting") { require_waiting(plan, run_stopping(plan)); }
    SECTION("taking") { require_done(plan, run(plan)); }
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    const auto stopped = run_stopping(plan, context);
    CHECK(stopped.cancelled);
    CHECK(stopped.waiting.empty());
    CHECK(stopped.steps.front().state == StepState::cancelled);
}

TEST_CASE("Preprocessing recomputes drizzle only for the reviewed stack that changed",
          "[preprocessing][preprocessing_journal][record_sequences][selective_drizzle]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_selective");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L", "R"}, 4));
    auto a = arrangement_of(root / "frames", root / "out");
    a.run.intermediates = Intermediates::keep_all;
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    a.settings.of(ProcessId::drizzle_integration).on = true;
    a.settings.of(ProcessId::local_normalisation).on = true;
    const auto compare = [&](const std::string& name) {
        auto fresh = a;
        fresh.output_folder = text_of(root / name);
        const auto whole = plan_of(fresh);
        require_done(whole, run(whole));
        same_results(whole.output_folder, root / "out");
    };
    const auto first = plan_of(a);
    REQUIRE(steps_of(first, {StepKind::drizzle}).size() == 2);
    REQUIRE(run_stopping(first).waiting.size() == 2);
    const auto start = run(first);
    require_done(first, start);
    CHECK(made_steps(start) == steps_of(first, {StepKind::local_normalisation,
                                                StepKind::integration, StepKind::drizzle}));
    compare("all");

    const auto light = root / "frames" / "lights" / "M31_L_0_1.fits";
    REQUIRE(fs::exists(light));
    a.left_out.insert(text_of(light));
    const auto reduced = plan_of(a);
    std::set<std::size_t> changed;
    std::size_t integration = 0;
    for (auto i : steps_of(reduced, {StepKind::integration})) {
        if (!reduced.steps[i].left_out_by_hand.empty()) {
            integration = i;
        }
    }
    REQUIRE(integration > 0);
    const auto& stack = reduced.steps[integration].scope.key;
    for (auto i : steps_of(
             reduced, {StepKind::local_normalisation, StepKind::integration, StepKind::drizzle})) {
        if (reduced.steps[i].scope.key == stack) {
            changed.insert(i);
        }
    }
    REQUIRE(changed.size() == 3);
    REQUIRE(run_stopping(reduced).waiting == std::vector<std::string>{stack});
    const auto excluded = run(reduced);
    require_done(reduced, excluded);
    CHECK(made_steps(excluded) == changed);
    compare("excluded");

    a.left_out.clear();
    const auto restored = plan_of(a);
    REQUIRE(run_stopping(restored).waiting == std::vector<std::string>{stack});
    std::set<std::size_t> before;
    {
        struct Reset {
            ~Reset() { detail::run_seam = nullptr; }
        } reset;
        detail::run_seam = [&](detail::RunPoint point, std::size_t i) {
            if (point == detail::RunPoint::started) {
                before.insert(i);
            }
            if (i == integration && point == detail::RunPoint::recorded) {
                throw Crash{};
            }
        };
        REQUIRE(run_to_crash(restored));
    }
    const auto drizzle = *changed.rbegin();
    REQUIRE(restored.steps[drizzle].kind == StepKind::drizzle);
    changed.erase(drizzle);
    CHECK(before == changed);
    const auto resumed = run(restored);
    require_done(restored, resumed);
    CHECK(made_steps(resumed) == std::set<std::size_t>{drizzle});
    compare("restored");
}

TEST_CASE("Preprocessing alternates interrupted plans sharing destinations at every writing point",
          "[preprocessing][preprocessing_journal][record_sequences]") {
    using namespace starbench::preprocessing;
    using detail::RunPoint;
    const auto root = starbench::test::fresh_directory("journal_sequences");
    make_lights(root / "a", 100, 60, true, 4);
    make_lights(root / "b", 200, 60, true, 4);
    // One light fails registration in B. Its failed output must not leak into either plan.
    starbench::test::SyntheticFrame blank;
    blank.width = starbench::test::nights_width;
    blank.height = starbench::test::nights_height;
    blank.object = "M 31";
    blank.filter = "";
    blank.bayer = "RGGB";
    blank.gain = 200;
    starbench::test::write_synthetic_frame(root / "b" / "light3.fits", blank);
    const auto run_b = [](const Plan& plan) {
        const auto report = run(plan);
        const auto& reg = report.steps[step_index(plan, StepKind::registration)];
        REQUIRE(reg.state == StepState::done_with_failures);
        REQUIRE(reg.frames_failed == 1);
        REQUIRE(report.steps.back().state == StepState::done);
    };
    const auto full_a = plan_of(lights_only(root / "a", root / "whole_a"));
    const auto full_b = plan_of(lights_only(root / "b", root / "whole_b"));
    require_done(full_a, run(full_a));
    run_b(full_b);
    for (const auto kind : {StepKind::debayer, StepKind::registration, StepKind::integration}) {
        for (const auto point : {RunPoint::cleared, RunPoint::started, RunPoint::published,
                                 RunPoint::ended, RunPoint::recorded}) {
            const auto sequence = std::string(step_kind_identifier(kind)) + "_" + point_name(point);
            INFO("A interrupted at " << sequence << ", B with one failure, A again");
            const auto out = root / sequence;
            const auto a = plan_of(lights_only(root / "a", out));
            const auto b = plan_of(lights_only(root / "b", out));
            {
                const CrashAt stop(a, kind, point);
                REQUIRE(run_to_crash(a));
            }
            run_b(b);
            same_results(full_b.output_folder, out);
            require_done(a, run(a));
            same_results(full_a.output_folder, out);
        }
    }
}

TEST_CASE("Preprocessing restores registered lights for a drizzle review",
          "[preprocessing][record_engine]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_review_drizzle");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 4));
    auto a = lights_only(root / "frames" / "lights", root / "out");
    a.run.intermediates = Intermediates::keep_calibrated;
    a.settings.of(ProcessId::frame_review).on = true;
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    a.settings.of(ProcessId::drizzle_integration).on = true;
    const auto first = plan_of(a);
    require_done(first, run(first));
    const auto registered = first.steps[step_index(first, StepKind::measures)].inputs;
    REQUIRE_FALSE(fs::exists(registered.front()));
    a.settings.of(ProcessId::drizzle_integration).all.set_from_text("drop_shrink", "0.7");
    REQUIRE(run_stopping(plan_of(a)).waiting.size() == 1);
    for (const auto& file : registered) {
        CHECK(fs::is_regular_file(file));
    }
}

TEST_CASE("Preprocessing Replace discards inherited interrupted lights", "[preprocessing]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_restart");
    make_lights(root / "frames", 100, 60, true);
    auto a = lights_only(root / "frames", root / "out");
    const auto plan = plan_of(a);
    const auto i = step_index(plan, StepKind::debayer);
    {
        const CrashAt stop(plan, StepKind::debayer, detail::RunPoint::published);
        REQUIRE(run_to_crash(plan));
    }
    REQUIRE_FALSE(plan_reuse(plan).finished[i].empty());
    a.run.existing = starbench::ExistingResults::replace;
    const auto replace = plan_of(a);
    {
        const CrashAt stop(replace, StepKind::debayer, detail::RunPoint::cleared);
        REQUIRE(run_to_crash(replace));
    }
    CHECK(plan_reuse(plan).finished[i].empty());
    const auto resumed = run(plan);
    require_done(plan, resumed);
    CHECK(resumed.steps[i].taken.empty());
}

TEST_CASE("Preprocessing retains the earlier publication on a failed rename", "[preprocessing]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_pending");
    auto nights = small_nights({"L"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(root / "frames", nights);
    const auto out = root / "out";
    auto arrangement = arrangement_of(root / "frames", out);
    arrangement.run.intermediates = Intermediates::keep_all;
    StepKind kind = StepKind::plate_solve;
    SECTION("plate solve") { arrangement.settings.of(ProcessId::plate_solve).on = true; }
    SECTION("replace") {
        kind = StepKind::integration;
        const auto first = plan_of(arrangement);
        require_done(first, run(first));
        arrangement.run.existing = starbench::ExistingResults::replace;
    }
    const auto plan = plan_of(arrangement);
    {
        const CrashAt stop(plan, kind, detail::RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    const auto file = plan.steps[step_index(plan, kind)].output;
    auto journal = read_journal(out).journal;
    const auto original = journal.files.at(file);
    auto& entry = journal.steps.at(step_digests(plan)[step_index(plan, kind)].key);
    REQUIRE(entry.state == StepState::running);
    const auto temporary = out / "pending";
    starbench::test::write_file(temporary, "replacement");
    detail::NewFile writer;
    std::map<fs::path, JournalFile> pending;
    detail::record_publication(writer, pending, entry, out, temporary, file);
    writer.close();
    CHECK(journal.files.at(file) == original);
    fs::remove(temporary);
    std::error_code failure;
    fs::rename(temporary, file, failure);
    REQUIRE(failure);
    detail::confirm_publications(journal, pending);
    CHECK(journal.files.at(file) == original);
    CHECK(detail::journal_knows(journal, file));
    CHECK(read_journal(out).journal.files.at(file) == original);
    journal.publishing.clear();
    entry.state = StepState::failed;
    starbench::test::write_file(journal_path(out), journal_json(journal, out));
    const auto saved = read_journal(out);
    REQUIRE(saved.trust == JournalTrust::trusted);
    CHECK(saved.journal.files.at(file) == original);
    arrangement.run.existing = starbench::ExistingResults::skip;
    const auto retry = plan_of(arrangement);
    CHECK(plan_reuse(retry).unknown.empty());
    require_done(retry, run(retry));
}

TEST_CASE("Preprocessing writes file clock counts without narrowing", "[preprocessing]") {
    using starbench::detail::file_time_text;
    CHECK(file_time_text(0) == "0");
    CHECK(file_time_text(std::numeric_limits<long long>::min()) ==
          std::to_string(std::numeric_limits<long long>::min()));
#ifdef __SIZEOF_INT128__
    const __int128_t wide = __int128_t{1} << 100;
    CHECK(file_time_text(wide) == "1267650600228229401496703205376");
    CHECK(file_time_text(-wide) == "-1267650600228229401496703205376");
#endif
}

TEST_CASE("Preprocessing compares registration paths escaped in JSON", "[preprocessing]") {
    const auto root = starbench::test::fresh_directory("journal_escaped");
    make_lights(root / "frames", 100, 60, true);
    const auto first = plan_of(lights_only(root / "frames", root / "out\\first"));
    const auto other = plan_of(lights_only(root / "frames", root / "out\\other"));
    require_done(first, run(first));
    require_done(other, run(other));
    same_results(first.output_folder, other.output_folder);
}

TEST_CASE("Preprocessing recovers a partial batch at the rename of one light",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_one_light");
    make_lights(root / "frames", 100, 60, true);
    const auto whole = plan_of(lights_only(root / "frames", root / "whole"));
    require_done(whole, run(whole));
    auto arrangement = lights_only(root / "frames", root / "out");
    arrangement.run.existing = starbench::ExistingResults::replace;
    const auto start = plan_of(arrangement);
    const auto i = step_index(start, StepKind::debayer);
    {
        const CrashAt stop(start, StepKind::debayer, detail::RunPoint::started);
        REQUIRE(run_to_crash(start));
    }
    const auto reading = read_journal(start.output_folder);
    REQUIRE(reading.trust == JournalTrust::trusted);
    const auto& entry = reading.journal.steps.at(step_digests(start)[i].key);
    const auto& outputs = start.steps[i].outputs;
    REQUIRE(outputs.size() >= 3);
    fs::create_directories(outputs.front().parent_path());
    detail::NewFile writer;
    std::map<fs::path, JournalFile> pending;
    const auto publish = [&](std::size_t n, bool interrupt) {
        starbench::detail::save_through_temporary_file(outputs[n], [&](const fs::path& temporary) {
            fs::copy_file(whole.steps[i].outputs[n], temporary,
                          fs::copy_options::overwrite_existing);
            detail::record_publication(writer, pending, entry, start.output_folder, temporary,
                                       outputs[n]);
            if (interrupt) {
                throw Crash{};
            }
        });
    };
    std::vector<fs::path> expected;
    SECTION("failed append") {
        const auto log = detail::publication_log(start.output_folder, entry.generation);
        REQUIRE(fs::create_directory(log));
        REQUIRE_THROWS(publish(0, false));
        CHECK_FALSE(fs::exists(outputs[0]));
        CHECK(pending.empty());
        REQUIRE(fs::remove(log));
    }
    SECTION("before rename") {
        publish(0, false);
        REQUIRE_THROWS_AS(publish(1, true), starbench::ImageIoError);
        REQUIRE(pending.contains(outputs[1]));
        expected.push_back(outputs[0]);
        CHECK_FALSE(fs::exists(outputs[1]));
    }
    SECTION("after rename") {
        publish(0, false);
        expected.push_back(outputs[0]);
    }
    arrangement.run.existing = starbench::ExistingResults::skip;
    const auto retry = plan_of(arrangement);
    if (writer.is_open()) {
        writer.close();
    }
    REQUIRE(plan_reuse(retry).finished[i] == expected);
    const auto report = run(retry);
    require_done(retry, report);
    CHECK(report.steps[i].taken == expected);
    same_results(whole.output_folder, retry.output_folder);
}

TEST_CASE("Preprocessing takes and removes only verified intermediate files",
          "[preprocessing][preprocessing_journal][journal_ownership]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_ownership");
    starbench::test::write_synthetic_nights(root / "frames", small_nights({"L"}, 3));
    auto arrangement = arrangement_of(root / "frames", root / "out");
    arrangement.run.intermediates = Intermediates::remove;
    const auto plan = plan_of(arrangement);
    const auto index = step_index(plan, StepKind::registration);
    const auto file = plan.steps[index].outputs.front();
    SECTION("a directory at the path of a removed light") {
        require_done(plan, run(plan));
        REQUIRE_FALSE(fs::exists(file));
        REQUIRE(fs::create_directories(file));
        REQUIRE(plan_reuse(plan).steps[index] == StepReuse::take_without_files);
        const auto report = run(plan);
        require_done(plan, report);
        CHECK(fs::is_directory(file));
        const auto& taken = report.steps[index].taken;
        CHECK(std::find(taken.begin(), taken.end(), file) == taken.end());
    }
    SECTION("a light changed after planning or before removal") {
        arrangement.run.intermediates = Intermediates::keep_all;
        const auto first = plan_of(arrangement);
        require_done(first, run(first));
        REQUIRE(fs::is_regular_file(file));
        struct Substitute : RunObserver {
            fs::path path;
            std::size_t registration = 0;
            bool before = false;
            void note(const std::string&, NoteLevel) override {
                if (before) {
                    starbench::test::write_file(path, "mine");
                    before = false;
                }
            }
            void step_finished(std::size_t step, const StepReport&) override {
                if (step == registration) {
                    starbench::test::write_file(path, "mine");
                }
            }
        } observer;
        observer.path = file;
        observer.registration = index;
        SECTION("before taking") { observer.before = true; }
        SECTION("after taking") {}
        const bool changed = observer.before;
        const auto report = run(plan, {}, &observer);
        REQUIRE(fs::is_regular_file(file));
        CHECK(starbench::test::read_file(file) == "mine");
        if (changed) {
            CHECK(report.steps[index].state == StepState::failed);
            CHECK(report.steps[index].taken.empty());
        } else {
            CHECK_FALSE(report.steps[index].taken.empty());
        }
    }
}

TEST_CASE("Preprocessing leaves existing temporary names and linked files alone",
          "[preprocessing][preprocessing_journal][journal_ownership]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_links");
    make_lights(root / "frames", 100, 60, true);
    const auto plan = plan_of(lights_only(root / "frames", root / "out"));
    const auto journal = journal_path(plan.output_folder);
    fs::create_directories(journal.parent_path());
    const auto other = root / "other";
    starbench::test::write_file(other, "mine");
    auto partial = journal;
    partial += ".partial";
    SECTION("snapshot hard link") {
        fs::create_hard_link(other, partial);
        require_done(plan, run(plan));
        CHECK(fs::equivalent(partial, other));
        CHECK(read_journal(plan.output_folder).trust == JournalTrust::trusted);
    }
    SECTION("directory") {
        fs::create_directory(partial);
        require_done(plan, run(plan));
        CHECK(fs::is_directory(partial));
    }
#ifndef _WIN32
    SECTION("report symbolic link") {
        const auto link = journal.parent_path() / "report.json.partial";
        fs::create_symlink(other, link);
        require_done(plan, run(plan));
        CHECK(fs::is_symlink(link));
    }
#endif
    SECTION("publication log hard link") {
        const auto i = step_index(plan, StepKind::debayer);
        fs::path log;
        detail::run_seam = [&](detail::RunPoint point, std::size_t step) {
            if (point == detail::RunPoint::started && step == i) {
                const auto reading = read_journal(plan.output_folder);
                log = detail::publication_log(plan.output_folder, reading.journal.publishing);
                fs::create_hard_link(other, log);
            }
        };
        struct Clear {
            ~Clear() { detail::run_seam = nullptr; }
        } clear;
        const auto report = run(plan);
        CHECK(report.steps[i].state == StepState::failed);
        CHECK_FALSE(fs::exists(plan.steps[i].outputs.front()));
        CHECK(fs::equivalent(log, other));
    }
    CHECK(starbench::test::read_file(other) == "mine");
}

TEST_CASE("A frame revision tolerates permission changes but cannot certify the content",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto file = starbench::test::fresh_directory("frame_revision") / "frame";
    starbench::test::write_file(file, "abcd");
    const auto before = frame_identity(file).value();
    const auto digest = frame_digest(file).value();
    const auto modified = fs::last_write_time(file);
#ifndef _WIN32
    fs::permissions(file, fs::perms::owner_exec, fs::perm_options::add);
    CHECK(same_frame_revision(before, frame_identity(file).value()));
    CHECK(frame_digest(file) == digest);
#endif
    starbench::test::write_file(file, "abce");
    fs::last_write_time(file, modified);
    CHECK(same_frame_revision(before, frame_identity(file).value()));
    CHECK(frame_digest(file).value() != digest);
    starbench::test::write_file(file, "longer");
    CHECK_FALSE(same_frame_revision(before, frame_identity(file).value()));
    fs::remove(file);
    CHECK_FALSE(frame_digest(file));
}

TEST_CASE("Preprocessing refuses incomplete or duplicate ownership records",
          "[preprocessing][preprocessing_journal][journal_ownership]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_claims");
    make_lights(root / "frames", 100, 60, true);
    const auto plan = plan_of(lights_only(root / "frames", root / "out"));
    const auto i = step_index(plan, StepKind::debayer);
    {
        const CrashAt stop(plan, StepKind::debayer, detail::RunPoint::started);
        REQUIRE(run_to_crash(plan));
    }
    const auto file = plan.steps[i].outputs.front();
    fs::create_directories(file.parent_path());
    starbench::test::write_file(file, "mine");
    auto journal = read_journal(plan.output_folder).journal;
    const auto digest = step_digests(plan)[i];
    auto stamp = detail::file_stamp(file).value();
    stamp.step = digest.key;
    stamp.digest = digest.digest;
    stamp.generation = journal.publishing;
    bool replace = false;
    bool duplicate = false;
    SECTION("missing identity") { stamp = detail::file_stamp(file).value(); }
    SECTION("empty step") { stamp.step.clear(); }
    SECTION("unrecorded step") { stamp.step = "debayer|group:other|other"; }
    SECTION("inconsistent digest") { stamp.digest = std::string(64, '0'); }
    SECTION("invalid time") { stamp.time = "later"; }
    SECTION("bad digest") { stamp.digest = "0123"; }
    SECTION("empty generation") { stamp.generation.clear(); }
    SECTION("bad generation") { stamp.generation = "not-a-generation"; }
    SECTION("replace without identity") {
        replace = true;
        stamp = detail::file_stamp(file).value();
    }
    SECTION("replace with generation") { replace = true; }
    SECTION("replace with invalid step") {
        replace = true;
        stamp.generation.clear();
        stamp.step = "debayer|other|other";
    }
    SECTION("duplicate normalised path") { duplicate = true; }
    auto& files = replace ? journal.found.replaced : journal.files;
    files[file] = stamp;
    auto text = journal_json(journal, plan.output_folder);
    if (duplicate) {
        const auto start = text.find('{', text.find("\"files\": ["));
        auto copy = text.substr(start, text.find('}', start) - start + 1);
        constexpr std::string_view prefix = "\"path\": \"";
        REQUIRE(copy.find(prefix) != std::string::npos);
        copy.insert(copy.find(prefix) + prefix.size(), "./");
        text.insert(start, copy + ", ");
    }
    starbench::test::write_file(journal_path(plan.output_folder), text);
    CHECK(read_journal(plan.output_folder).trust == JournalTrust::damaged);
    CHECK_THROWS(run(plan));
    CHECK(starbench::test::read_file(file) == "mine");
}

TEST_CASE("Preprocessing checks review decisions against the recorded measures",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_decisions");
    make_lights(root / "frames", 100, 60, false);
    auto a = lights_only(root / "frames", root / "out");
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    auto plan = plan_of(a);
    const auto i = step_index(plan, StepKind::measures);
    auto& step = plan.steps[i];
    step.rules.clear();
    bool reorder = false;
    SECTION("no rules") {}
    SECTION("below threshold") {
        step.rules = {starbench::review::Rule{}};
        step.least_lights = 4;
    }
    SECTION("the rule keeps all frames") {
        starbench::review::Rule rule;
        rule.measure = starbench::review::Measure::stars;
        rule.amount = 100000;
        step.rules = {rule};
        step.least_lights = 2;
    }
    SECTION("mixed star and header rules with missing values") {
        using starbench::review::Measure;
        step.rules = {{Measure::stars}, {Measure::focus_temperature}, {Measure::airmass}};
        step.rules.front().amount = 100000;
        step.least_lights = 2;
    }
    SECTION("wrong order") { reorder = true; }
    require_waiting(plan, run_stopping(plan));
    auto reuse = plan_reuse(plan);
    REQUIRE(reuse.trust == JournalTrust::trusted);
    auto& entry = reuse.journal.steps.at(reuse.digests[i].key);
    REQUIRE(entry.kept.size() == 3);
    if (reorder) {
        std::swap(entry.kept.front(), entry.kept.back());
    } else {
        entry.left_out.push_back(entry.kept.back());
        entry.kept.pop_back();
        --entry.frames_done;
    }
    starbench::test::write_file(journal_path(plan.output_folder),
                                journal_json(reuse.journal, plan.output_folder));
    CHECK(plan_reuse(plan).trust == JournalTrust::damaged);
}

TEST_CASE("Preprocessing replays measured and unavailable header values",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    using starbench::review::Measure;
    const auto root = starbench::test::fresh_directory("journal_header_review");
    make_lights(root / "frames", 100, 60, false);
    const auto path = root / "frames" / "light1.fits";
    auto light = starbench::load_image(path);
    light.metadata().keywords.push_back({"AIRMASS", 2.5, ""});
    starbench::save_image(light, path);
    auto a = lights_only(root / "frames", root / "out");
    a.settings.of(ProcessId::frame_review).all.set_from_text("review", "true");
    auto plan = plan_of(a);
    const auto i = step_index(plan, StepKind::measures);
    auto& step = plan.steps[i];
    step.rules = {{Measure::airmass}, {Measure::focus_temperature}, {Measure::stars}};
    step.rules.front().amount = 2;
    step.rules.back().amount = 100000;
    step.least_lights = 2;
    require_waiting(plan, run_stopping(plan));
    auto reuse = plan_reuse(plan);
    REQUIRE(reuse.trust == JournalTrust::trusted);
    auto& entry = reuse.journal.steps.at(reuse.digests[i].key);
    REQUIRE(entry.kept.size() == 2);
    REQUIRE(entry.left_out.size() == 1);
    auto& header = entry.measures.at(entry.left_out.front()).header;
    CHECK(header.at(Measure::airmass) == 2.5);
    CHECK(std::isnan(header.at(Measure::focus_temperature)));
    SECTION("changed measurement") { header.at(Measure::airmass) = 1.5; }
    SECTION("omitted measurement") { header.erase(Measure::focus_temperature); }
    SECTION("omitted row") { entry.measures.erase(entry.kept.front()); }
    starbench::test::write_file(journal_path(plan.output_folder),
                                journal_json(reuse.journal, plan.output_folder));
    CHECK(plan_reuse(plan).trust == JournalTrust::damaged);
}

TEST_CASE("Preprocessing checks mandatory outputs and counts before reuse",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_mandatory");
    auto nights = small_nights({"L"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(root / "frames", nights);
    auto a = arrangement_of(root / "frames", root / "out");
    a.run.intermediates = Intermediates::keep_all;
    a.settings.of(ProcessId::plate_solve).on = true;
    a.settings.of(ProcessId::local_normalisation).on = true;
    auto plan = plan_of(a);
    const auto integration = step_index(plan, StepKind::integration);
    plan.steps[integration].integration.local_fallback = false;
    require_done(plan, run(plan));
    auto reuse = plan_reuse(plan);
    REQUIRE(reuse.trust == JournalTrust::trusted);
    auto entry = [&](StepKind kind) -> JournalStep& {
        return reuse.journal.steps.at(reuse.digests[step_index(plan, kind)].key);
    };
    auto& solve = entry(StepKind::plate_solve);
    SECTION("no solved output") {
        solve.outputs.clear();
        solve.results.clear();
    }
    SECTION("no solved result") { solve.results.clear(); }
    SECTION("missing integration result") { entry(StepKind::integration).results.clear(); }
    SECTION("wrong count") { solve.frames_done = 0; }
    bool stale = false;
    SECTION("no matching publication") {
        stale = true;
        auto& stamp = reuse.journal.files.at(solve.outputs.at(0));
        stamp.generation = entry(StepKind::integration).generation;
    }
    SECTION("missing normalisation without global fallback") {
        auto& local = entry(StepKind::local_normalisation);
        const auto& data = plan.steps[step_index(plan, StepKind::local_normalisation)].outputs;
        REQUIRE(std::erase(local.outputs, data.at(0)) == 1);
        std::erase(local.results, data.at(0));
        --local.frames_done;
    }
    SECTION("invalid star count") {
        entry(StepKind::registration).measures.begin()->second.stars = 1e30;
    }
    SECTION("fractional star count") {
        entry(StepKind::registration).measures.begin()->second.stars = 10.5;
    }
    SECTION("different count from the registration record") {
        entry(StepKind::registration).measures.begin()->second.stars += 1;
    }
    auto json = journal_json(reuse.journal, plan.output_folder);
    SECTION("out of range count") {
        const auto field = json.find("\"frames_failed\"");
        REQUIRE(field != std::string::npos);
        const auto digit = json.find_first_of("0123456789", field);
        json.replace(digit, 1, "1e30");
    }
    starbench::test::write_file(journal_path(plan.output_folder), json);
    const auto checked = plan_reuse(plan);
    if (stale) {
        // A file belonging to a different generation must be remade.
        CHECK(checked.steps.at(step_index(plan, StepKind::plate_solve)) == StepReuse::make);
    } else {
        CHECK(checked.trust == JournalTrust::damaged);
    }
}

TEST_CASE("Preprocessing prefers the named reference among hard links",
          "[preprocessing][preprocessing_journal]") {
    using namespace starbench::preprocessing;
    const auto root = starbench::test::fresh_directory("journal_linked_lights");
    make_lights(root / "frames", 100, 60, false);
    const auto fixed = root / "frames" / "other.fits";
    fs::create_hard_link(root / "frames" / "light0.fits", fixed);
    auto a = lights_only(root / "frames", root / "out");
    const auto initial = plan_of(a);
    const auto& group = initial.steps[step_index(initial, StepKind::registration)];
    a.references[group.target] = text_of(fixed);
    const auto plan = plan_of(a);
    const auto i = step_index(plan, StepKind::registration);
    REQUIRE(plan.steps[i].registration.reference == fixed);
    require_done(plan, run(plan));
    CHECK(plan_reuse(plan).trust == JournalTrust::trusted);
}
