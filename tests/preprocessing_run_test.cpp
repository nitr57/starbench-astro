// SPDX-License-Identifier: GPL-3.0-or-later

// The plan and the run of preprocessing (preprocessing_plan.h, preprocessing_run.h) on small
// synthetic nights (preprocessing_test_frames.h): a mono camera's and a colour camera's run from
// raw frames to integrated stacks per target and filter, own settings of a group and of a stack,
// the presets, the checks, a cancelled run, the same bits with one and four threads and on the CPU
// and the GPU; the line pattern, local normalisation, drizzle integration, colour images and
// plate solving each alone and all together, the automatic rejection by count, and existing
// results under Skip, Fail and Replace. Plate solving solves against a catalogue in memory made
// of the synthetic field (plate_test_support.h).

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "plate_test_support.h"
#include "preprocessing_test_frames.h"
#include "test_support.h"

#include <starbench/image_io.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <unistd.h>
#endif

using Catch::Matchers::ContainsSubstring;
using starbench::Image;
using starbench::preprocessing::ArrangedFrame;
using starbench::preprocessing::Arrangement;
using starbench::preprocessing::Finding;
using starbench::preprocessing::Intermediates;
using starbench::preprocessing::Plan;
using starbench::preprocessing::ProcessId;
using starbench::preprocessing::RunReport;
using starbench::preprocessing::Scope;
using starbench::preprocessing::ScopeKind;
using starbench::preprocessing::Severity;
using starbench::preprocessing::Step;
using starbench::preprocessing::StepKind;
using starbench::preprocessing::StepState;
using starbench::test::SyntheticFrame;
using starbench::test::SyntheticNights;

namespace {

namespace fs = std::filesystem;

std::string text_of(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// Compare path components in UTF-8 without depending on the native separator.
std::string with_slashes(std::string path) {
#ifdef _WIN32
    std::replace(path.begin(), path.end(), '\\', '/');
#endif
    return path;
}

/// The entries directly in a folder whose names begin with the prefix.
std::vector<std::string> entries_beginning(const fs::path& folder, std::string_view prefix) {
    std::vector<std::string> found;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const std::string name = text_of(entry.path().filename());
        if (name.rfind(prefix, 0) == 0) {
            found.push_back(name);
        }
    }
    return found;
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
    for (const std::string& path : paths) {
        arrangement.frames.push_back(ArrangedFrame{path, std::nullopt, std::nullopt});
    }
    return arrangement;
}

Plan plan_of(const Arrangement& arrangement) {
    return starbench::preprocessing::make_plan(arrangement,
                                               starbench::preprocessing::read_frames(arrangement));
}

/// The files below a folder, relative and sorted.
std::vector<std::string> files_below(const fs::path& folder) {
    std::vector<std::string> files;
    if (!fs::exists(folder)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file()) {
            files.push_back(with_slashes(text_of(fs::relative(entry.path(), folder))));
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

/// The problem under Skip where the output folder holds results that no trusted record knows.
constexpr std::string_view unrecorded_form =
    "The output folder holds {1} result(s) of the plan, such as {2}, but no trusted record of the "
    "run that made them: Skip takes results only through that record. Choose Replace for "
    "existing results to make them again, or another output folder.";

std::size_t count_kind(const Plan& plan, StepKind kind) {
    return static_cast<std::size_t>(std::count_if(
        plan.steps.begin(), plan.steps.end(), [&](const Step& step) { return step.kind == kind; }));
}

const Step& step_of(const Plan& plan, StepKind kind, std::string_view title_part) {
    for (const Step& step : plan.steps) {
        if (step.kind == kind && step.title.find(title_part) != std::string::npos) {
            return step;
        }
    }
    FAIL("no step " << title_part);
    return plan.steps.front();
}

/// The findings as text, for the messages of failed checks.
std::string findings_of(const Plan& plan) {
    return starbench::preprocessing::findings_text(plan.findings);
}

/// A catalogue of the stars of nights_field where the lights of nights with pointing show them:
/// their pixels through a solution at nights_pointing and nights_scale, north up.
const starbench::test::MemoryCatalogue& nights_catalogue() {
    static const starbench::test::MemoryCatalogue catalogue = [] {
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
        return starbench::test::MemoryCatalogue(std::move(sky));
    }();
    return catalogue;
}

/// Runs the plan, requiring that it runs.
RunReport run(const Plan& plan, const starbench::ExecutionContext& context = {},
              starbench::preprocessing::RunObserver* observer = nullptr) {
    INFO(findings_of(plan));
    REQUIRE(plan.runnable());
    return starbench::preprocessing::run_plan(plan, context, observer, &nights_catalogue());
}

/// The report of the first step of a kind whose title holds the text.
const starbench::preprocessing::StepReport& report_of(const Plan& plan, const RunReport& report,
                                                      StepKind kind, std::string_view title_part) {
    const Step& step = step_of(plan, kind, title_part);
    return report.steps[static_cast<std::size_t>(&step - plan.steps.data())];
}

/// Switches the processes the run makes after the integration on or off, with the line pattern.
void switch_new_processes(Arrangement& arrangement, bool on) {
    for (const ProcessId process : {ProcessId::local_normalisation, ProcessId::drizzle_integration,
                                    ProcessId::combine_channels, ProcessId::plate_solve}) {
        arrangement.settings.of(process).on = on;
    }
    arrangement.settings.of(ProcessId::cosmetic_correction)
        .all.set_from_text("line_pattern", on ? "true" : "false");
}

bool solved(const fs::path& file) {
    return starbench::read_world_coordinates(starbench::inspect_image_header(file).metadata)
        .solution.has_value();
}

void require_done(const Plan& plan, const RunReport& report) {
    REQUIRE(report.steps.size() == plan.steps.size());
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        INFO(plan.steps[i].title << ": " << report.steps[i].summary << " "
                                 << report.steps[i].reason);
        for (const std::string& failure : report.steps[i].failures) {
            INFO(failure);
        }
        CHECK(report.steps[i].state == StepState::done);
    }
}

/// Small nights for the runs: one night, lights of the filters given, no odd lights.
SyntheticNights small_nights(std::vector<std::string> filters, unsigned lights = 4) {
    SyntheticNights nights;
    nights.nights = 1;
    nights.filters = std::move(filters);
    nights.lights = lights;
    nights.odd_lights = false;
    return nights;
}

bool same_image(const fs::path& a, const fs::path& b) {
    return starbench::test::identical(starbench::load_image(a), starbench::load_image(b));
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

} // namespace

TEST_CASE("Preprocessing reuses formula weights and publishes only weighted copies",
          "[preprocessing][preprocessing_run]") {
    const auto folder = starbench::test::fresh_directory("preprocessing_weights");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    auto arrangement = arrangement_of(folder / "frames", folder / "out");
    auto& settings = arrangement.settings.of(ProcessId::integration).all;
    settings.set_from_text("weights", "formula");
    settings.set_from_text("weight_formula", "stars / max(fwhm,0.1)");
    settings.set_from_text("weighted_copies", "true");
    settings.set_from_text("weights_csv", "true");
    arrangement.settings.of(ProcessId::frame_review).all.set_from_text("weight_formula", "1/fwhm");
    const auto plan = plan_of(arrangement);
    INFO(findings_of(plan));
    REQUIRE(plan.runnable());
    const auto report = run(plan);
    require_done(plan, report);
    const auto& stack = step_of(plan, StepKind::integration, "Integration");
    REQUIRE(fs::exists(stack.weights_csv));
    const auto csv = starbench::test::read_file(stack.weights_csv);
    CHECK(csv.starts_with("file,included,channel,weight"));
    CHECK(csv.find(",1,0,") != std::string::npos);
    std::size_t written = 0;
    for (const auto& [source, copy] : stack.weighted_copies) {
        if (fs::exists(copy)) {
            ++written;
            CHECK_FALSE(
                starbench::image_weights(starbench::load_image(copy).metadata(), 1).empty());
            CHECK(copy != source);
        }
    }
    CHECK(written > 0);
    arrangement.run.existing = starbench::ExistingResults::skip;
    const auto again = plan_of(arrangement);
    const auto reused = run(again);
    require_done(again, reused);
    CHECK_FALSE(report_of(again, reused, StepKind::integration, "Integration").taken.empty());
}

TEST_CASE("Overscan follows light groups to the masters they share", "[preprocessing]") {
    const auto folder = starbench::test::fresh_directory("preprocessing_master_scan");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    auto arrangement = arrangement_of(folder / "frames", folder / "out");
    auto& calibration = arrangement.settings.of(ProcessId::calibration);
    calibration.all.set_from_text("overscan", "1,0,40,20; 0,0,1,20 > 1,0,40,20");
    const auto plan = plan_of(arrangement);
    INFO(findings_of(plan));
    REQUIRE(plan.runnable());
    for (const auto& step : plan.steps) {
        if (step.kind == StepKind::master) {
            CHECK_FALSE(step.combination.overscan.empty());
        }
    }
    const auto& light = step_of(plan, StepKind::calibration, "L ");
    calibration.own_settings(light.scope).values["overscan"] = "1,0,40,20; 0,0,1,12 > 1,0,40,20";
    CHECK_FALSE(plan_of(arrangement).runnable());
}

TEST_CASE("A mono run of preprocessing makes masters and integrated stacks per target and filter",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_run_mono");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    // A light of poor seeing, which the rules of Frame Review leave out.
    SyntheticFrame blurred;
    blurred.width = starbench::test::nights_width;
    blurred.height = starbench::test::nights_height;
    blurred.filter = "L";
    blurred.object = "M 31";
    blurred.local_time = "2026-11-13T22:00:00";
    blurred.seed = 300;
    blurred.stars = &starbench::test::nights_field();
    blurred.star_fwhm = 6.0;
    blurred.shift_x = 1.5;
    starbench::test::write_synthetic_frame(folder / "frames" / "lights" / "M31_L_blurred.fits",
                                           blurred);
    const Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    const Plan plan = plan_of(arrangement);
    INFO(findings_of(plan));
    REQUIRE(plan.runnable());
    // Bias, dark, two flats; two groups of lights; a target; two stacks.
    CHECK(count_kind(plan, StepKind::master) == 4);
    CHECK(count_kind(plan, StepKind::calibration) == 2);
    CHECK(count_kind(plan, StepKind::debayer) == 0);
    CHECK(count_kind(plan, StepKind::reference) == 1);
    CHECK(count_kind(plan, StepKind::registration) == 2);
    CHECK(count_kind(plan, StepKind::measures) == 2);
    CHECK(count_kind(plan, StepKind::integration) == 2);
    // The darks of 60 s fit the lights of 60 s: Automatic subtracts them as they are.
    const Step& calibration = step_of(plan, StepKind::calibration, "L ");
    CHECK(calibration.calibration.dark_scaling == starbench::DarkScaling::automatic);
    REQUIRE(calibration.calibration.dark_fits.has_value());
    CHECK(*calibration.calibration.dark_fits);
    REQUIRE(calibration.calibration.cosmetic_correction.has_value());
    CHECK(calibration.calibration.cosmetic_correction->master_dark ==
          calibration.calibration.master_dark);
    // Balanced weighs by the PSF signal.
    CHECK(step_of(plan, StepKind::integration, "· L").integration.weighting ==
          starbench::IntegrationWeighting::psf_signal);
    CHECK(plan.peak_bytes > plan.final_bytes);
    CHECK(plan.final_bytes > 0);

    const RunReport report = run(plan);
    require_done(plan, report);
    CHECK_FALSE(report.cancelled);
    const fs::path out = folder / "out";
    const std::vector<std::string> files = files_below(out);
    INFO(::Catch::Detail::stringify(files));
    // Masters, the record, the stacks and the logs stay; the intermediate lights do not.
    CHECK(fs::exists(out / "masters" / "master_bias.fits"));
    CHECK(fs::exists(out / "masters" / "master_dark_60s.fits"));
    CHECK(fs::exists(out / "masters" / "master_flat_L_1s_2026-11-13.fits"));
    CHECK(fs::exists(out / "masters" / "master_flat_R_1s_2026-11-13.fits"));
    CHECK(fs::exists(out / "registered" / "M_31" / "registration.json"));
    CHECK(fs::exists(out / "stacks" / "M_31_L.fits"));
    CHECK(fs::exists(out / "stacks" / "M_31_R.fits"));
    for (const char* log : {"report.txt", "report.json", "run.log", "arrangement.json"}) {
        CHECK(fs::exists(out / "logs" / log));
    }
    CHECK_FALSE(fs::exists(out / "calibrated"));
    CHECK(entries_beginning(out, ".starbench-temporary-").empty());
    CHECK(std::none_of(files.begin(), files.end(), [](const std::string& file) {
        return file.find(".partial") != std::string::npos ||
               file.find("_registered.fits") != std::string::npos;
    }));
    // Frame Review left the blurred light out of the stack of L.
    const auto review = std::find_if(plan.steps.begin(), plan.steps.end(), [](const Step& step) {
        return step.kind == StepKind::measures && step.title.find("· L") != std::string::npos;
    });
    REQUIRE(review != plan.steps.end());
    const auto& reviewed = report.steps[static_cast<std::size_t>(review - plan.steps.begin())];
    REQUIRE(reviewed.left_out.size() == 1);
    CHECK_THAT(text_of(reviewed.left_out.front()), ContainsSubstring("M31_L_blurred"));
    const Image stack = starbench::load_image(out / "stacks" / "M_31_L.fits");
    CHECK(stack.width() == starbench::test::nights_width);
    CHECK(stack.height() == starbench::test::nights_height);
    CHECK(stack.channels() == 1);
    CHECK(std::isfinite(stack.at(64, 48)));
    // The logs say what was done.
    const std::string text = starbench::test::read_file(out / "logs" / "report.txt");
    CHECK_THAT(text, ContainsSubstring("Integration: M 31 · L: done"));
    const auto arrangement_back =
        starbench::preprocessing::read_arrangement(out / "logs" / "arrangement.json");
    CHECK(arrangement_back == arrangement);
}

TEST_CASE("A colour camera's run of preprocessing debayers its lights before registering them",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_run_colour");
    SyntheticNights nights = small_nights({""});
    nights.bayer = "RGGB";
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.run.intermediates = Intermediates::keep_calibrated;
    const Plan plan = plan_of(arrangement);
    INFO(findings_of(plan));
    REQUIRE(count_kind(plan, StepKind::debayer) == 1);
    const Step& debayer = step_of(plan, StepKind::debayer, "Debayer");
    CHECK(debayer.debayer.method == starbench::DebayerMethod::rcd);
    const RunReport report = run(plan);
    require_done(plan, report);
    const fs::path out = folder / "out";
    const Image stack = starbench::load_image(out / "stacks" / "M_31_nofilter.fits");
    CHECK(stack.channels() == 3);
    CHECK(stack.width() == starbench::test::nights_width);
    // Keep calibrated: the calibrated and debayered lights stay, the registered ones go.
    CHECK(files_below(out / "calibrated").size() == 4);
    CHECK(files_below(out / "debayered").size() == 4);
    CHECK_FALSE(fs::exists(out / "registered" / "M_31" / "colour_60s_2026-11-13"));
}

TEST_CASE("Own settings of preprocessing hold for their group or stack",
          "[preprocessing][preprocessing_plan]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_own_settings");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    const Plan first = plan_of(arrangement);
    const std::string group_r = step_of(first, StepKind::calibration, "R ").scope.key;
    const std::string stack_l = step_of(first, StepKind::integration, "· L").scope.key;
    auto& calibration = arrangement.settings.of(ProcessId::calibration);
    auto& own_group = calibration.own_settings(Scope{ScopeKind::group, group_r});
    own_group.values["output_pedestal_mode"] = "literal";
    own_group.values["output_pedestal"] = "100";
    auto& integration = arrangement.settings.of(ProcessId::integration);
    integration.own_settings(Scope{ScopeKind::stack, stack_l}).values["rejection"] = "min_max";
    arrangement.settings.of(ProcessId::frame_review)
        .own_settings(Scope{ScopeKind::stack, stack_l})
        .on = false;
    // Own settings of a group that is not there.
    calibration.own_settings(Scope{ScopeKind::group, "gone"}).values["clip"] = "true";

    const Plan plan = plan_of(arrangement);
    INFO(findings_of(plan));
    REQUIRE(plan.runnable());
    const Step& r = step_of(plan, StepKind::calibration, "R ");
    const Step& l = step_of(plan, StepKind::calibration, "L ");
    CHECK(r.calibration.output_pedestal_mode == starbench::OutputPedestal::literal);
    CHECK(r.calibration.output_pedestal == 100.0);
    CHECK(l.calibration.output_pedestal_mode == starbench::OutputPedestal::automatic);
    CHECK(step_of(plan, StepKind::integration, "· L").integration.rejection ==
          starbench::IntegrationRejection::min_max);
    CHECK_FALSE(step_of(plan, StepKind::integration, "· L").automatic_rejection);
    // The stack of R keeps the rejection Automatic by count.
    CHECK(step_of(plan, StepKind::integration, "· R").automatic_rejection);
    // Frame Review is off for the stack of L only.
    CHECK(count_kind(plan, StepKind::measures) == 1);
    CHECK(step_of(plan, StepKind::measures, "Frame Review").scope.key != stack_l);
    CHECK(count_form(plan.findings, "{1} has own settings of {2}, which is not among the frames "
                                    "of the plan; they are not used.") == 1);

    // A masters' own setting of a kind and of a group: the group's over the kind's.
    auto& masters = arrangement.settings.of(ProcessId::masters);
    masters.own_settings(Scope{ScopeKind::kind, "dark"}).values["rejection"] = "min_max";
    const Plan with_kind = plan_of(arrangement);
    const Step& dark = step_of(with_kind, StepKind::master, "Master dark");
    const Step& bias = step_of(with_kind, StepKind::master, "Master bias");
    CHECK(dark.combination.rejection == starbench::FrameRejection::min_max);
    CHECK(bias.combination.rejection == starbench::FrameRejection::automatic);
    masters.own_settings(Scope{ScopeKind::group, dark.scope.key}).values["rejection"] = "none";
    CHECK(step_of(plan_of(arrangement), StepKind::master, "Master dark").combination.rejection ==
          starbench::FrameRejection::none);
}

TEST_CASE("Each preset of preprocessing runs with its settings",
          "[preprocessing][preprocessing_run]") {
    using starbench::preprocessing::Preset;
    const fs::path folder = starbench::test::fresh_directory("preprocessing_presets");
    SyntheticNights nights = small_nights({""});
    nights.bayer = "RGGB";
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    for (const Preset preset : {Preset::quick, Preset::balanced, Preset::thorough}) {
        const std::string name(starbench::preprocessing::preset_identifier(preset));
        DYNAMIC_SECTION(name) {
            Arrangement arrangement = arrangement_of(folder / "frames", folder / ("out_" + name));
            arrangement.settings = starbench::preprocessing::preset_settings(preset);
            CHECK(
                starbench::preprocessing::preset_differences(arrangement.settings, preset).empty());
            const Plan plan = plan_of(arrangement);
            const Step& calibration = step_of(plan, StepKind::calibration, "Calibration");
            const Step& debayer = step_of(plan, StepKind::debayer, "Debayer");
            const Step& registration = step_of(plan, StepKind::registration, "Star Alignment");
            const Step& integration = step_of(plan, StepKind::integration, "Integration");
            REQUIRE(calibration.calibration.cosmetic_correction.has_value());
            const auto& cosmetic = *calibration.calibration.cosmetic_correction;
            // Local normalisation on the small lights, at the largest scale they take.
            const std::size_t normalisation_warnings =
                count_form(plan.findings, "{1}: the scale of {2} px needs lights of twice its "
                                          "size; {3} px is used, the largest that fits {4} x {5} "
                                          "px.");
            CHECK(count_kind(plan, StepKind::local_normalisation) == normalisation_warnings);
            switch (preset) {
            case Preset::quick:
                CHECK_FALSE(cosmetic.detect);
                CHECK_FALSE(cosmetic.series);
                CHECK(debayer.debayer.method == starbench::DebayerMethod::bilinear);
                CHECK(registration.registration.matching.model ==
                      starbench::TransformModel::affine);
                CHECK(normalisation_warnings == 0);
                CHECK(integration.outputs.size() == 1);
                break;
            case Preset::balanced:
                CHECK(cosmetic.detect);
                CHECK(cosmetic.series);
                CHECK(debayer.debayer.method == starbench::DebayerMethod::rcd);
                CHECK(registration.registration.matching.model ==
                      starbench::TransformModel::projective);
                CHECK_FALSE(registration.registration.matching.distortion);
                CHECK(normalisation_warnings == 1);
                CHECK_FALSE(integration.integration.large_scale_high);
                break;
            case Preset::thorough:
                CHECK(registration.registration.matching.distortion);
                CHECK(integration.integration.large_scale_high);
                CHECK(integration.outputs.size() == 3);
                break;
            }
            const RunReport report = run(plan);
            require_done(plan, report);
            for (const fs::path& output : integration.outputs) {
                CHECK(fs::exists(output));
            }
            // A value changed afterwards: the preset reads as changed, in that value only.
            arrangement.settings.of(ProcessId::integration).all.set_from_text("sigma_low", "5");
            const auto differences =
                starbench::preprocessing::preset_differences(arrangement.settings, preset);
            REQUIRE(differences.size() == 1);
            CHECK(differences.front().first == ProcessId::integration);
            CHECK(differences.front().second == "sigma_low");
        }
    }
}

TEST_CASE("The checks of preprocessing find each problem and warning once",
          "[preprocessing][preprocessing_plan]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_checks");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    const Arrangement base = arrangement_of(folder / "frames", folder / "out");
    const auto check_once = [](const Plan& plan, std::string_view form, Severity severity) {
        INFO(form << "\n" << findings_of(plan));
        REQUIRE(count_form(plan.findings, form) == 1);
        const auto found =
            std::find_if(plan.findings.begin(), plan.findings.end(),
                         [&](const Finding& finding) { return finding.form == form; });
        CHECK(found->severity == severity);
        if (severity == Severity::problem) {
            CHECK_FALSE(plan.runnable());
        }
    };
    // Every finding of the plan is one of the message forms.
    const auto forms = starbench::preprocessing::plan_message_forms();
    const auto known = [&](const Plan& plan) {
        for (const Finding& finding : plan.findings) {
            INFO(finding.form);
            CHECK(std::find(forms.begin(), forms.end(), finding.form) != forms.end());
        }
    };

    SECTION("the output folder") {
        Arrangement arrangement = base;
        arrangement.output_folder.clear();
        check_once(plan_of(arrangement), "Choose an output folder.", Severity::problem);
        starbench::test::write_file(folder / "a_file", "x");
        arrangement.output_folder = text_of(folder / "a_file");
        check_once(plan_of(arrangement), "The output folder {1} is a file.", Severity::problem);
        arrangement.output_folder = text_of(folder / std::string(4200, 'o'));
        check_once(plan_of(arrangement),
                   "The path {1} is longer than the system takes ({2} characters).",
                   Severity::warning);
    }
    SECTION("existing results") {
        Arrangement arrangement = base;
        // Skip is no problem: the run decides per result.
        arrangement.run.existing = starbench::ExistingResults::skip;
        CHECK(plan_of(arrangement).runnable());
        arrangement.run.existing = starbench::ExistingResults::fail;
        const Plan plan = plan_of(arrangement);
        REQUIRE(plan.runnable());
        fs::create_directories(folder / "out" / "stacks");
        starbench::test::write_file(folder / "out" / "stacks" / "M_31_L.fits", "x");
        const auto system = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(system));
        CHECK(count_form(system, "{1} exists already; choose Replace for existing results or "
                                 "another output folder.") == 1);
        CHECK(count_form(system, "No file can be written in {1}.") == 0);
        // Under Skip a result without a record of the run that made it refuses the run.
        arrangement.run.existing = starbench::ExistingResults::skip;
        const auto skipping = starbench::preprocessing::system_findings(plan_of(arrangement));
        INFO(starbench::preprocessing::findings_text(skipping));
        CHECK(count_form(skipping, unrecorded_form) == 1);
        fs::remove_all(folder / "out");
    }
    SECTION("nothing to do, and frames that cannot be read or are of unknown kind") {
        Arrangement arrangement = base;
        arrangement.frames.clear();
        check_once(plan_of(arrangement), "There is nothing to do: add frames.", Severity::problem);
        arrangement = base;
        starbench::test::write_file(folder / "broken.fits", "no FITS file");
        arrangement.frames.push_back({text_of(folder / "broken.fits"), std::nullopt, std::nullopt});
        SyntheticFrame unknown;
        unknown.image_type.clear();
        starbench::test::write_synthetic_frame(folder / "misc" / "frame_0001.fits", unknown);
        arrangement.frames.push_back(
            {text_of(folder / "misc" / "frame_0001.fits"), std::nullopt, std::nullopt});
        const Plan plan = plan_of(arrangement);
        check_once(plan, "{1} file(s) cannot be read and are left out.", Severity::warning);
        check_once(plan, "{1} file(s) are of unknown kind and are left out.", Severity::warning);
        known(plan);
    }
    SECTION("masters that are missing, doubtful or not there at all") {
        Arrangement arrangement = base;
        // Without the flats of R, and with the darks at another temperature.
        std::erase_if(arrangement.frames, [](const ArrangedFrame& frame) {
            return frame.path.find("flat_R") != std::string::npos;
        });
        const fs::path warm = folder / "warm_darks";
        for (unsigned i = 0; i < 3; ++i) {
            SyntheticFrame dark;
            dark.image_type = "Dark";
            dark.width = starbench::test::nights_width;
            dark.height = starbench::test::nights_height;
            dark.temperature = -4.0;
            dark.seed = 40 + i;
            starbench::test::write_synthetic_frame(warm / ("dark_" + std::to_string(i) + ".fits"),
                                                   dark);
        }
        std::erase_if(arrangement.frames, [](const ArrangedFrame& frame) {
            return with_slashes(frame.path).find("/darks/") != std::string::npos;
        });
        for (unsigned i = 0; i < 3; ++i) {
            arrangement.frames.push_back({text_of(warm / ("dark_" + std::to_string(i) + ".fits")),
                                          std::nullopt, std::nullopt});
        }
        const Plan plan = plan_of(arrangement);
        check_once(plan, "{1}: no {2} fits: {3}.", Severity::warning);
        // Both groups of lights take the warm dark with a doubt.
        CHECK(count_form(plan.findings, "{1}: the {2} fits with a doubt: {3}.") == 2);
        // A dark of another temperature does not fit: Automatic optimises it.
        const Step& calibration = step_of(plan, StepKind::calibration, "L ");
        REQUIRE(calibration.calibration.dark_fits.has_value());
        CHECK_FALSE(*calibration.calibration.dark_fits);
        known(plan);
        // Lights alone have no master at all.
        Arrangement lights = base;
        std::erase_if(lights.frames, [](const ArrangedFrame& frame) {
            return with_slashes(frame.path).find("/lights/") == std::string::npos;
        });
        const Plan alone = plan_of(lights);
        CHECK(count_form(alone.findings, "{1}: no master to calibrate them with.") == 2);
        CHECK_FALSE(alone.runnable());
    }
    SECTION("few lights") {
        Arrangement arrangement = base;
        std::erase_if(arrangement.frames, [](const ArrangedFrame& frame) {
            return frame.path.find("M31_R_0_2") != std::string::npos ||
                   frame.path.find("M31_R_0_3") != std::string::npos;
        });
        const Plan plan = plan_of(arrangement);
        check_once(plan, "Lights {1}: only {2} light(s); rejection needs at least {3}.",
                   Severity::warning);
        check_once(plan, "{1}: only {2} light(s); rejection needs at least {3}.",
                   Severity::warning);
        // Fewer than 8 lights for the defects that recur: in both groups.
        CHECK(count_form(plan.findings, "{1}: {2} lights are fewer than the {3} that the defects "
                                        "that recur need; none are looked for.") == 2);
        known(plan);
    }
    SECTION("settings that do not fit or that a run does not take") {
        Arrangement arrangement = base;
        const Plan first = plan_of(arrangement);
        const std::string stack = step_of(first, StepKind::integration, "· L").scope.key;
        arrangement.settings.of(ProcessId::integration)
            .own_settings(Scope{ScopeKind::stack, stack})
            .values["sigma_low"] = "many";
        check_once(plan_of(arrangement), "{1}: the setting {2} does not fit: {3}",
                   Severity::problem);
        arrangement = base;
        arrangement.settings.of(ProcessId::local_normalisation).on = false;
        arrangement.settings.of(ProcessId::integration).all.set_from_text("normalisation", "local");
        CHECK(count_form(plan_of(arrangement).findings,
                         "{1} takes local normalisation data, but the stack is not normalised "
                         "locally: switch Local Normalisation on or choose another "
                         "normalisation.") == 2);
        arrangement = base;
        arrangement.settings.of(ProcessId::integration).all.set_from_text("weights", "keyword");
        CHECK(count_form(plan_of(arrangement).findings,
                         "{1} weighs by a header keyword, which an arrangement does not name: "
                         "choose the weights by noise, by PSF signal or by exposure time "
                         "instead.") == 2);
        arrangement = base;
        arrangement.settings.of(ProcessId::star_alignment).on = false;
        check_once(plan_of(arrangement), "Integration needs Star Alignment, which is off.",
                   Severity::problem);
    }
    SECTION("the processes after the integration") {
        Arrangement arrangement = base;
        switch_new_processes(arrangement, true);
        arrangement.settings.of(ProcessId::frame_review)
            .all.set_from_text("rules", "weight below factor 0.5 on; nonsense; fwhm above value "
                                        "4 on");
        const Plan plan = plan_of(arrangement);
        INFO(findings_of(plan));
        REQUIRE(plan.runnable());
        // Each is a step of the plan; the scale of 1024 px is too large for the lights.
        CHECK(count_kind(plan, StepKind::line_pattern) == 2);
        CHECK(count_kind(plan, StepKind::local_normalisation) == 2);
        CHECK(count_kind(plan, StepKind::drizzle) == 2);
        CHECK(count_kind(plan, StepKind::plate_solve) == 4);
        CHECK(count_form(plan.findings,
                         "{1}: the scale of {2} px needs lights of twice its size; "
                         "{3} px is used, the largest that fits {4} x {5} px.") == 2);
        CHECK(count_form(plan.findings, "Frame Review of {1}: {2} of its rules cannot be read and "
                                        "are left out.") == 2);
        // The rule on the weight measures it.
        CHECK(step_of(plan, StepKind::measures, "· L").measure_weight);
        // L and R make no colour image.
        check_once(plan,
                   "{1}: its stacks make no colour image: there are no stacks of red, green and "
                   "blue, nor of H-alpha and O III.",
                   Severity::note);
        known(plan);
        // Without Integration each of them is a problem, Frame Review as well.
        Arrangement without = arrangement;
        without.settings.of(ProcessId::integration).on = false;
        const Plan stopped = plan_of(without);
        CHECK(count_form(stopped.findings, "{1} needs Integration, which is off.") == 5);
        CHECK_FALSE(stopped.runnable());
        known(stopped);
        // A reference from a file, a palette without its stacks, filter names that cannot be
        // read, a drizzle weighed by a keyword.
        Arrangement odd = arrangement;
        odd.settings.of(ProcessId::local_normalisation).all.set_from_text("reference", "file");
        const Plan from_file = plan_of(odd);
        CHECK(count_form(from_file.findings, "{1} takes its reference from a file, which an "
                                             "arrangement does not name: choose the best frames "
                                             "or the best frame.") == 2);
        CHECK_FALSE(from_file.runnable());
        odd = arrangement;
        odd.settings.of(ProcessId::combine_channels).all.set_from_text("palette", "sho");
        check_once(plan_of(odd),
                   "{1}: no colour image of the palette {2} is made: no stack of {3}.",
                   Severity::warning);
        odd.settings.of(ProcessId::combine_channels).all.set_from_text("filters", "nonsense");
        check_once(plan_of(odd), "{1}: the setting {2} does not fit: {3}", Severity::problem);
        odd = arrangement;
        odd.settings.of(ProcessId::drizzle_integration).all.set_from_text("weights", "keyword");
        CHECK(count_form(plan_of(odd).findings,
                         "{1} weighs by a header keyword, which an arrangement does not name: "
                         "choose the weights by noise, by PSF signal or by exposure time "
                         "instead.") == 2);
        // Stacks cropped each to its own area do not make one colour image.
        const fs::path rgb = folder / "rgb";
        starbench::test::write_synthetic_nights(rgb, small_nights({"R", "G", "B"}, 3));
        Arrangement cropped = arrangement_of(rgb, folder / "out");
        cropped.settings.of(ProcessId::combine_channels).on = true;
        cropped.settings.of(ProcessId::integration)
            .all.set_from_text("crop_to_common_area", "true");
        check_once(plan_of(cropped),
                   "{1}: its stacks are cropped each to the area its own lights cover; the colour "
                   "image {2} needs stacks of one size.",
                   Severity::warning);
    }
    SECTION("a stack and its drizzled stack of different weights") {
        // Once for all stacks where the settings are those for all, and at the stack where one of
        // the two processes has settings of its own there; none where both weigh alike.
        const char* const form = "{1} weights the lights by {2}, {3} by {4}: a stack and its "
                                 "drizzled stack are weighted differently.";
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::integration).all.set_from_text("weights", "psf_signal");
        CHECK(count_form(plan_of(arrangement).findings, form) == 0);
        arrangement.settings.of(ProcessId::drizzle_integration).on = true;
        const Plan plan = plan_of(arrangement);
        REQUIRE(count_kind(plan, StepKind::drizzle) == 2);
        check_once(plan, form, Severity::note);
        known(plan);
        const auto found = [&](const Plan& planned) {
            return *std::find_if(planned.findings.begin(), planned.findings.end(),
                                 [&](const Finding& finding) { return finding.form == form; });
        };
        CHECK(found(plan).values == std::vector<std::string>{"Integration", "psf_signal",
                                                             "Drizzle Integration", "noise"});
        CHECK(found(plan).place.process == ProcessId::drizzle_integration);
        CHECK(found(plan).place.scope.kind == ScopeKind::all);
        Arrangement alike = arrangement;
        alike.settings.of(ProcessId::drizzle_integration)
            .all.set_from_text("weights", "psf_signal");
        CHECK(count_form(plan_of(alike).findings, form) == 0);
        // A median takes no weights: there is nothing to compare.
        Arrangement median = arrangement;
        median.settings.of(ProcessId::integration).all.set_from_text("combination", "median");
        CHECK(count_form(plan_of(median).findings, form) == 0);
        // Two formulas are named as they are.
        Arrangement formulas = arrangement;
        for (const auto& [process, formula] :
             {std::pair{ProcessId::integration, "exposure"},
              std::pair{ProcessId::drizzle_integration, "1 / noise"}}) {
            formulas.settings.of(process).all.set_from_text("weights", "formula");
            formulas.settings.of(process).all.set_from_text("weight_formula", formula);
        }
        CHECK(found(plan_of(formulas)).values == std::vector<std::string>{"Integration", "exposure",
                                                                          "Drizzle Integration",
                                                                          "1 / noise"});
        // One stack's own weights.
        const Scope scope = step_of(plan, StepKind::drizzle, "· L").scope;
        Arrangement own = alike;
        own.settings.of(ProcessId::drizzle_integration).own_settings(scope).values["weights"] =
            "exposure_time";
        const Plan own_plan = plan_of(own);
        check_once(own_plan, form, Severity::note);
        CHECK(found(own_plan).place.scope == scope);
        CHECK_THAT(found(own_plan).values[0], ContainsSubstring("Integration of M 31"));
        CHECK(found(own_plan).values[3] == "exposure_time");
    }
    SECTION("local normalisation of small lights and of lights of one name") {
        const fs::path tiny = folder / "tiny";
        Arrangement arrangement = base;
        for (unsigned i = 0; i < 3; ++i) {
            SyntheticFrame light;
            light.width = 40;
            light.height = 30;
            light.object = "NGC 1";
            light.filter = "Ha";
            light.stars = &starbench::test::nights_field();
            light.seed = 600 + i;
            const fs::path file = tiny / ("tiny_" + std::to_string(i) + ".fits");
            starbench::test::write_synthetic_frame(file, light);
            arrangement.frames.push_back({text_of(file), std::nullopt, std::nullopt});
            // A bias of their size to calibrate them with.
            SyntheticFrame bias = light;
            bias.image_type = "Bias";
            bias.exposure = 0.0;
            bias.stars = nullptr;
            const fs::path bias_file = tiny / ("bias_" + std::to_string(i) + ".fits");
            starbench::test::write_synthetic_frame(bias_file, bias);
            arrangement.frames.push_back({text_of(bias_file), std::nullopt, std::nullopt});
        }
        const Plan plan = plan_of(arrangement);
        check_once(plan,
                   "{1}: the lights of {2} x {3} px are smaller than twice the least scale of "
                   "Local Normalisation; the stack is integrated without it.",
                   Severity::warning);
        known(plan);
        // Lights of one name in two folders, of two nights of a stack.
        const fs::path twins = folder / "twins";
        Arrangement named = base;
        for (unsigned night = 0; night < 2; ++night) {
            for (unsigned i = 0; i < 2; ++i) {
                SyntheticFrame twin;
                twin.width = starbench::test::nights_width;
                twin.height = starbench::test::nights_height;
                twin.filter = "Ha";
                twin.object = "M 31";
                twin.stars = &starbench::test::nights_field();
                twin.seed = 700 + 2 * night + i;
                twin.local_time = night == 0 ? "2026-11-13T22:00:00" : "2026-11-15T01:00:00";
                const fs::path file = twins / ("night_" + std::to_string(night)) /
                                      ("M31_Ha_" + std::to_string(i) + ".fits");
                starbench::test::write_synthetic_frame(file, twin);
                named.frames.push_back({text_of(file), std::nullopt, std::nullopt});
            }
        }
        const Plan twin_plan = plan_of(named);
        check_once(twin_plan,
                   "Lights of {1} have names in common: the data of its local normalisation are "
                   "written beside the registered lights.",
                   Severity::note);
        known(twin_plan);
    }
    SECTION("a colour camera's lights") {
        const fs::path colour = folder / "colour";
        SyntheticNights nights = small_nights({""});
        nights.bayer = "RGGB";
        starbench::test::write_synthetic_nights(colour, nights);
        Arrangement arrangement = arrangement_of(colour, folder / "out");
        arrangement.settings.of(ProcessId::debayer).on = false;
        const Plan plan = plan_of(arrangement);
        check_once(plan,
                   "The lights {1} are of a colour camera and are not debayered: registration "
                   "mixes the colours of their filters, and their integration is grey.",
                   Severity::warning);
        CHECK(count_kind(plan, StepKind::debayer) == 0);
    }
    SECTION("settings of Calibration and Debayer that a run does not take") {
        const fs::path colour = folder / "colour";
        SyntheticNights nights = small_nights({""});
        nights.bayer = "RGGB";
        starbench::test::write_synthetic_nights(colour, nights);
        const Arrangement plain = arrangement_of(colour, folder / "out");
        const auto of_setting = [](const Plan& plan, ProcessId process,
                                   std::string_view identifier) {
            std::vector<Finding> found;
            for (const Finding& finding : plan.findings) {
                if (finding.place.process == process && finding.values.size() == 2 &&
                    finding.values[1] == identifier) {
                    found.push_back(finding);
                }
            }
            return found;
        };
        struct Case {
            ProcessId process;
            const char* identifier;
            const char* value;
            const char* form;
        };
        const char* const format = "{1}: the setting {2} has no effect in Preprocessing; the file "
                                   "format of the run decides.";
        const char* const existing = "{1}: the setting {2} has no effect in Preprocessing; the "
                                     "run's choice for existing results decides.";
        const char* const failure = "{1}: the setting {2} has no effect in Preprocessing; a frame "
                                    "that fails never stops the others.";
        const char* const cosmetic = "{1}: the setting {2} has no effect while Cosmetic "
                                     "Correction is on, whose settings decide.";
        const std::vector<Case> cases{
            {ProcessId::calibration, "sample_format", "uint16",
             "{1}: the setting {2} has no effect in Preprocessing; calibrated lights are always "
             "32-bit floating point."},
            {ProcessId::calibration, "file_format", "xisf", format},
            {ProcessId::calibration, "overwrite", "replace", existing},
            {ProcessId::calibration, "stop_on_error", "true", failure},
            {ProcessId::calibration, "cosmetic_correction", "true", cosmetic},
            {ProcessId::calibration, "detect_defects", "true", cosmetic},
            {ProcessId::debayer, "file_format", "xisf", format},
            {ProcessId::debayer, "overwrite", "true", existing},
            {ProcessId::debayer, "stop_on_error", "true", failure},
        };
        const Plan silent = plan_of(plain);
        for (const Case& each : cases) {
            INFO(each.identifier);
            CHECK(of_setting(silent, each.process, each.identifier).empty());
            // For all: one warning, whatever the number of groups.
            Arrangement arrangement = plain;
            arrangement.settings.of(each.process).all.set_from_text(each.identifier, each.value);
            const Plan plan = plan_of(arrangement);
            known(plan);
            CHECK(plan.runnable());
            check_once(plan, each.form, Severity::warning);
            const auto all = of_setting(plan, each.process, each.identifier);
            REQUIRE(all.size() == 1);
            CHECK(all.front().place.scope.kind == ScopeKind::all);
            // As an own setting: at the group it belongs to.
            Arrangement own = plain;
            const Scope scope = step_of(silent, StepKind::debayer, "Debayer").scope;
            own.settings.of(each.process).own_settings(scope).values[each.identifier] = each.value;
            const auto one = of_setting(plan_of(own), each.process, each.identifier);
            REQUIRE(one.size() == 1);
            CHECK(one.front().form == each.form);
            CHECK(one.front().place.scope == scope);
        }
        // Without Cosmetic Correction the settings of Calibration for defects hold.
        Arrangement without = plain;
        without.settings.of(ProcessId::cosmetic_correction).on = false;
        without.settings.of(ProcessId::calibration).all.set_from_text("detect_defects", "true");
        const Plan plan = plan_of(without);
        CHECK(of_setting(plan, ProcessId::calibration, "detect_defects").empty());
        CHECK(step_of(plan, StepKind::calibration, "Calibration").calibration.detect_defects);
        // The channels of Debayer have an effect of their own, and its samples are as set.
        Arrangement debayered = plain;
        debayered.settings.of(ProcessId::debayer).all.set_from_text("output", "both");
        debayered.settings.of(ProcessId::debayer).all.set_from_text("sample_format", "uint16");
        const Plan channels = plan_of(debayered);
        CHECK(of_setting(channels, ProcessId::debayer, "output").empty());
        CHECK(of_setting(channels, ProcessId::debayer, "sample_format").empty());
    }
    SECTION("notes: exposures together, a reference that is not among the lights") {
        const fs::path more = folder / "more";
        SyntheticFrame light;
        light.width = starbench::test::nights_width;
        light.height = starbench::test::nights_height;
        light.filter = "L";
        light.object = "M 31";
        light.exposure = 120.0;
        light.local_time = "2026-11-13T22:00:00";
        light.stars = &starbench::test::nights_field();
        for (unsigned i = 0; i < 3; ++i) {
            light.seed = 500 + i;
            light.shift_x = 0.7 * i;
            starbench::test::write_synthetic_frame(more / ("long_" + std::to_string(i) + ".fits"),
                                                   light);
        }
        Arrangement arrangement = base;
        for (unsigned i = 0; i < 3; ++i) {
            arrangement.frames.push_back({text_of(more / ("long_" + std::to_string(i) + ".fits")),
                                          std::nullopt, std::nullopt});
        }
        arrangement.grouping.stack_exposure = {starbench::preprocessing::Tolerance::Kind::any, 0.0};
        const Plan first = plan_of(arrangement);
        check_once(first, "{1} integrates lights of {2} exposures together: {3}.", Severity::note);
        arrangement.references[first.targets.front().key] = "/nowhere/light.fits";
        check_once(plan_of(arrangement),
                   "The reference chosen for {1}, {2}, is not among its lights; the light of the "
                   "sharpest stars is chosen in the run.",
                   Severity::note);
    }
    SECTION("an output folder that cannot be written") {
        const fs::path locked = folder / "locked";
        fs::create_directories(locked);
        fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec);
        Arrangement arrangement = base;
        arrangement.output_folder = text_of(locked / "out");
        const auto system = starbench::preprocessing::system_findings(plan_of(arrangement));
        fs::permissions(locked, fs::perms::owner_all);
        // Not where the tests run with every right (as root).
        if (std::find_if(system.begin(), system.end(), [](const Finding& finding) {
                return finding.form == "No file can be written in {1}.";
            }) == system.end()) {
            WARN("the folder could be written although it was made read-only");
        } else {
            CHECK(count_form(system, "No file can be written in {1}.") == 1);
        }
    }
}

TEST_CASE("A cancelled run of preprocessing leaves no partial results",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_cancel");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    for (const StepKind kind :
         {StepKind::calibration, StepKind::registration, StepKind::integration}) {
        const std::string name(starbench::preprocessing::step_kind_identifier(kind));
        DYNAMIC_SECTION(name) {
            const fs::path out = folder / ("out_" + name);
            const Plan plan = plan_of(arrangement_of(folder / "frames", out));
            REQUIRE(plan.runnable());
            std::atomic<bool> cancel{false};
            Canceller canceller(plan, kind, cancel);
            starbench::ExecutionContext context;
            context.cancel = &cancel;
            const RunReport report = starbench::preprocessing::run_plan(plan, context, &canceller);
            CHECK(report.cancelled);
            bool reached = false;
            for (std::size_t i = 0; i < plan.steps.size(); ++i) {
                if (plan.steps[i].kind == kind) {
                    reached = true;
                }
                INFO(plan.steps[i].title);
                if (!reached) {
                    CHECK(report.steps[i].state == StepState::done);
                } else {
                    CHECK(report.steps[i].state == StepState::cancelled);
                }
            }
            // The masters made stay; no intermediate light, no stack, no partial file.
            const std::vector<std::string> files = files_below(out);
            INFO(::Catch::Detail::stringify(files));
            CHECK(fs::exists(out / "masters" / "master_dark_60s.fits"));
            CHECK(files_below(out / "calibrated").empty());
            // The registration record of a registration that was done is a result.
            const auto registered = files_below(out / "registered");
            if (kind == StepKind::integration) {
                CHECK(registered == std::vector<std::string>{"M_31/registration.json"});
            } else {
                CHECK(registered.empty());
            }
            CHECK(files_below(out / "stacks").empty());
            CHECK(entries_beginning(out, ".starbench-temporary-").empty());
            CHECK(std::none_of(files.begin(), files.end(), [](const std::string& file) {
                return file.find(".partial") != std::string::npos ||
                       file.find(".tmp") != std::string::npos;
            }));
            CHECK(fs::exists(out / "logs" / "report.txt"));
        }
    }
}

TEST_CASE("A run of preprocessing gives the same bits with one and four threads and on the GPU",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_threads");
    // Two narrowband filters, with every process after the integration: local normalisation,
    // drizzle, a colour image and plate solving.
    SyntheticNights nights = small_nights({"Ha", "OIII"});
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    std::set<std::string> resampled_on;
    const auto run_into = [&](const std::string& name, starbench::ExecutionContext context) {
        const fs::path out = folder / name;
        fs::remove_all(out);
        Arrangement arrangement = arrangement_of(folder / "frames", out);
        switch_new_processes(arrangement, true);
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan, context);
        require_done(plan, report);
        resampled_on.clear();
        for (const auto& step : report.steps) {
            for (const std::string& detail : step.details) {
                if (detail.starts_with("Resampled on ")) {
                    resampled_on.insert(detail);
                }
            }
        }
        return out;
    };
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    starbench::ExecutionContext four;
    four.thread_limit = 4;
    const fs::path single = run_into("one", one);
    const fs::path many = run_into("four", four);
    const std::vector<std::string> results{"masters/master_bias.fits",
                                           "masters/master_dark_60s.fits",
                                           "masters/master_flat_Ha_1s_2026-11-13.fits",
                                           "stacks/M_31_Ha.fits",
                                           "stacks/M_31_OIII.fits",
                                           "drizzled/M_31_Ha_drizzle.fits",
                                           "drizzled/M_31_OIII_drizzle_weights.fits",
                                           "colour/M_31_HOO.fits"};
    const auto same_results = [&](const fs::path& other) {
        for (const std::string& result : results) {
            INFO(result);
            CHECK(same_image(single / result, other / result));
        }
        // The local normalisation data and the solutions, byte for byte.
        for (const std::string& file : files_below(single / "normalised")) {
            INFO(file);
            CHECK(starbench::test::read_file(single / "normalised" / file) ==
                  starbench::test::read_file(other / "normalised" / file));
        }
        CHECK(solved(other / "colour" / "M_31_HOO.fits"));
        // The stack too, but for the time of the save.
        using starbench::test::without_written_date;
        CHECK(
            without_written_date(starbench::test::read_file(single / "stacks" / "M_31_Ha.fits")) ==
            without_written_date(starbench::test::read_file(other / "stacks" / "M_31_Ha.fits")));
    };
    same_results(many);
    CHECK(resampled_on.empty());
    starbench::test::on_each_device([&](starbench::GpuDevice& device) {
        starbench::ExecutionContext gpu;
        gpu.gpu.device = &device;
        // Whatever other programs leave of the device's memory.
        starbench::detail::fix_gpu_memory_allowance(
            device, starbench::detail::GpuMemoryAllowance{
                        .bytes = std::uint64_t{1} << 30U,
                        .device_memory = device.info().device_local_memory,
                        .free = std::nullopt});
        same_results(run_into("gpu", gpu));
        // The registration takes a device that divides 64-bit numbers exactly by itself.
        using starbench::detail::Float64Arithmetic;
        using starbench::detail::Float64Way;
        const bool takes_part =
            device.info().float64 &&
            starbench::detail::float64_way(device, Float64Arithmetic::with_division) ==
                Float64Way::native;
        CHECK(resampled_on ==
              (takes_part ? std::set<std::string>{"Resampled on " + device.info().name + "."}
                          : std::set<std::string>{}));
    });
}

TEST_CASE("Each process of preprocessing after the integration runs alone and with the others",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_run_processes");
    SyntheticNights nights = small_nights({"L", "R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    for (const std::string name : {"line_pattern", "local_normalisation", "drizzle_integration",
                                   "combine_channels", "plate_solve", "all"}) {
        DYNAMIC_SECTION(name) {
            const fs::path out = folder / ("out_" + name);
            Arrangement arrangement = arrangement_of(folder / "frames", out);
            switch_new_processes(arrangement, name == "all");
            arrangement.run.intermediates = Intermediates::keep_all;
            const bool all = name == "all";
            const auto is = [&](const char* process) { return all || name == process; };
            if (name == "line_pattern") {
                arrangement.settings.of(ProcessId::cosmetic_correction)
                    .all.set_from_text("line_pattern", "true");
            } else if (!all) {
                arrangement.settings.of(*starbench::preprocessing::process_from_identifier(name))
                    .on = true;
            }
            const Plan plan = plan_of(arrangement);
            INFO(findings_of(plan));
            const RunReport report = run(plan);
            require_done(plan, report);
            const std::vector<std::string> files = files_below(out);
            INFO(::Catch::Detail::stringify(files));
            const auto count_files = [&](std::string_view part) {
                return std::count_if(files.begin(), files.end(), [&](const std::string& file) {
                    return file.find(part) != std::string::npos;
                });
            };
            CHECK(count_kind(plan, StepKind::line_pattern) == (is("line_pattern") ? 4 : 0));
            // The line pattern removed into the calibrated lights' folder, with _cc.
            CHECK(count_files("_calibrated_cc.fits") == (is("line_pattern") ? 12 : 0));
            if (is("line_pattern")) {
                CHECK_THAT(report_of(plan, report, StepKind::line_pattern, "L · 60 s").summary,
                           ContainsSubstring("Removed the line pattern from 3 of 3"));
            }
            // Local normalisation data of each stack's lights in normalised/.
            CHECK(count_files(".sbnorm") == (is("local_normalisation") ? 12 : 0));
            if (is("local_normalisation")) {
                CHECK(files_below(out / "normalised" / "M_31" / "M_31_L").size() == 3);
                const auto& integrated = report_of(plan, report, StepKind::integration, "· L");
                CHECK_THAT(integrated.summary, ContainsSubstring("Normalised locally"));
                // The data are of the lights as the integration reads them.
                CHECK(std::none_of(integrated.warnings.begin(), integrated.warnings.end(),
                                   [](const std::string& warning) {
                                       return warning.find("other samples") != std::string::npos;
                                   }));
            }
            // A drizzle per stack, larger than the lights.
            if (is("drizzle_integration")) {
                for (const char* filter : {"L", "R", "G", "B"}) {
                    const fs::path drizzled =
                        out / "drizzled" / ("M_31_" + std::string(filter) + "_drizzle.fits");
                    REQUIRE(fs::exists(drizzled));
                    CHECK(starbench::inspect_image_header(drizzled).width >
                          starbench::test::nights_width);
                }
            } else {
                CHECK_FALSE(fs::exists(out / "drizzled"));
            }
            // RGB, and LRGB with the lightness of L.
            if (is("combine_channels")) {
                const Image rgb = starbench::load_image(out / "colour" / "M_31_RGB.fits");
                const Image lrgb = starbench::load_image(out / "colour" / "M_31_LRGB.fits");
                CHECK(rgb.channels() == 3);
                CHECK(lrgb.channels() == 3);
                CHECK(rgb.width() == starbench::test::nights_width);
                CHECK_FALSE(starbench::test::identical(rgb, lrgb));
                CHECK(files_below(out / "colour").size() == 2);
            } else {
                CHECK_FALSE(fs::exists(out / "colour"));
            }
            // Every result solved against the catalogue.
            std::vector<fs::path> results;
            for (const char* file : {"M_31_L.fits", "M_31_R.fits", "M_31_G.fits", "M_31_B.fits"}) {
                results.push_back(out / "stacks" / file);
            }
            CHECK(count_kind(plan, StepKind::plate_solve) ==
                  (is("plate_solve") ? (all ? 10 : 4) : 0));
            for (const fs::path& result : results) {
                INFO(text_of(result));
                CHECK(solved(result) == is("plate_solve"));
            }
            if (all) {
                CHECK(solved(out / "drizzled" / "M_31_L_drizzle.fits"));
                CHECK(solved(out / "colour" / "M_31_RGB.fits"));
                CHECK(solved(out / "colour" / "M_31_LRGB.fits"));
                // The report names each process.
                const std::string text = starbench::test::read_file(out / "logs" / "report.txt");
                for (const char* line :
                     {"Line Pattern: L · 60 s", "Local Normalisation: M 31 · L: done",
                      "Drizzle Integration: M 31 · L: done", "Combine Channels: M 31 · LRGB: done",
                      "Plate Solve: M_31_L.fits: done"}) {
                    CHECK_THAT(text, ContainsSubstring(line));
                }
            }
        }
    }
}

TEST_CASE("Plate solving of preprocessing needs a catalogue, and an unsolved result stays",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_run_unsolved");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 3));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::plate_solve).on = true;
    const Plan plan = plan_of(arrangement);
    REQUIRE(plan.runnable());
    // Without a catalogue: not run.
    const RunReport without = starbench::preprocessing::run_plan(plan);
    const auto& not_run = report_of(plan, without, StepKind::plate_solve, "M_31_L");
    CHECK(not_run.state == StepState::not_run);
    CHECK_THAT(not_run.reason, ContainsSubstring("no star catalogue"));
    // Lights without a hint of where they point: the stack stays unsolved.
    arrangement.run.existing = starbench::ExistingResults::replace;
    const Plan again = plan_of(arrangement);
    const RunReport report = run(again);
    const auto& unsolved = report_of(again, report, StepKind::plate_solve, "M_31_L");
    CHECK(unsolved.state == StepState::failed);
    CHECK_THAT(unsolved.reason, ContainsSubstring("stays unsolved"));
    CHECK(fs::exists(folder / "out" / "stacks" / "M_31_L.fits"));
    CHECK_FALSE(solved(folder / "out" / "stacks" / "M_31_L.fits"));
}

TEST_CASE("A colour camera's run makes channel stacks, a colour image and a drizzle of mosaics",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_run_colour_new");
    SyntheticNights nights = small_nights({""});
    nights.bayer = "RGGB";
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    for (const std::string output : {"both", "channels"}) {
        DYNAMIC_SECTION(output) {
            const fs::path out = folder / ("out_" + output);
            Arrangement arrangement = arrangement_of(folder / "frames", out);
            arrangement.settings.of(ProcessId::debayer).all.set_from_text("output", output);
            arrangement.settings.of(ProcessId::combine_channels).on = true;
            arrangement.settings.of(ProcessId::drizzle_integration).on = true;
            // Weights the colour mosaics take: they are drizzled colour by colour.
            arrangement.settings.of(ProcessId::drizzle_integration)
                .all.set_from_text("weights", "exposure_time");
            const Plan plan = plan_of(arrangement);
            INFO(findings_of(plan));
            const Step& drizzle = step_of(plan, StepKind::drizzle, "Drizzle");
            CHECK(drizzle.mosaic);
            const RunReport report = run(plan);
            require_done(plan, report);
            const fs::path stacks = out / "stacks";
            CHECK(fs::exists(stacks / "M_31_nofilter.fits") == (output == "both"));
            const Image red = starbench::load_image(stacks / "M_31_nofilter_R.fits");
            const Image green = starbench::load_image(stacks / "M_31_nofilter_G.fits");
            const Image blue = starbench::load_image(stacks / "M_31_nofilter_B.fits");
            CHECK(red.channels() == 1);
            // The colour image of the three channels is the colour stack again.
            const Image colour = starbench::load_image(out / "colour" / "M_31_RGB.fits");
            REQUIRE(colour.channels() == 3);
            for (std::size_t y = 0; y < colour.height(); y += 7) {
                for (std::size_t x = 0; x < colour.width(); x += 5) {
                    CHECK(colour.at(x, y, 0) == red.at(x, y));
                    CHECK(colour.at(x, y, 1) == green.at(x, y));
                    CHECK(colour.at(x, y, 2) == blue.at(x, y));
                }
            }
            if (output == "both") {
                const Image stack = starbench::load_image(stacks / "M_31_nofilter.fits");
                bool same = true;
                for (std::size_t c = 0; c < 3; ++c) {
                    for (std::size_t y = 0; y < colour.height(); ++y) {
                        for (std::size_t x = 0; x < colour.width(); ++x) {
                            same = same && stack.at(x, y, c) == colour.at(x, y, c);
                        }
                    }
                }
                CHECK(same);
            }
            const auto& drizzled = report_of(plan, report, StepKind::drizzle, "Drizzle");
            CHECK_THAT(drizzled.summary, ContainsSubstring("from the colour mosaics"));
            CHECK(starbench::inspect_image_header(out / "drizzled" / "M_31_nofilter_drizzle.fits")
                      .channels == 3);
        }
    }
    // With weights by the PSF signal, the debayered lights are drizzled, with a note.
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out_psf");
    arrangement.settings.of(ProcessId::drizzle_integration).on = true;
    arrangement.settings.of(ProcessId::drizzle_integration)
        .all.set_from_text("weights", "psf_signal");
    const Plan psf = plan_of(arrangement);
    const Step& drizzle = step_of(psf, StepKind::drizzle, "Drizzle");
    CHECK_FALSE(drizzle.mosaic);
    REQUIRE(drizzle.notes.size() == 1);
    CHECK_THAT(drizzle.notes.front(), ContainsSubstring("PSF signal"));
}

TEST_CASE("Colour images of preprocessing come from narrowband and named stacks",
          "[preprocessing][preprocessing_plan]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_colour_images");
    const auto colour_titles = [](const Plan& plan) {
        std::vector<std::string> titles;
        for (const Step& step : plan.steps) {
            if (step.kind == StepKind::colour) {
                titles.push_back(step.title);
            }
        }
        return titles;
    };
    const auto arranged = [&](const std::string& name, std::vector<std::string> filters) {
        starbench::test::write_synthetic_nights(folder / name, small_nights(std::move(filters), 3));
        Arrangement arrangement = arrangement_of(folder / name, folder / ("out_" + name));
        arrangement.settings.of(ProcessId::combine_channels).on = true;
        arrangement.settings.of(ProcessId::local_normalisation).on = false;
        return arrangement;
    };
    SECTION("S II, H-alpha and O III, run") {
        const Arrangement arrangement = arranged("sho", {"Ha", "OIII", "SII"});
        const Plan plan = plan_of(arrangement);
        CHECK(colour_titles(plan) == std::vector<std::string>{"Combine Channels: M 31 · SHO"});
        const RunReport report = run(plan);
        require_done(plan, report);
        const Image sho = starbench::load_image(folder / "out_sho" / "colour" / "M_31_SHO.fits");
        const Image ha = starbench::load_image(folder / "out_sho" / "stacks" / "M_31_Ha.fits");
        CHECK(sho.channels() == 3);
        CHECK(sho.at(64, 48, 1) == ha.at(64, 48));
    }
    SECTION("H-alpha and O III; a palette chosen") {
        Arrangement arrangement = arranged("hoo", {"Ha", "OIII"});
        CHECK(colour_titles(plan_of(arrangement)) ==
              std::vector<std::string>{"Combine Channels: M 31 · HOO"});
        arrangement.settings.of(ProcessId::combine_channels).all.set_from_text("palette", "h_ho_o");
        const Plan plan = plan_of(arrangement);
        REQUIRE(colour_titles(plan).size() == 1);
        CHECK(step_of(plan, StepKind::colour, "Combine").mix.weights[1] ==
              std::vector<double>{0.5, 0.5});
    }
    SECTION("filter names of the user's, and lightness off") {
        Arrangement arrangement = arranged("named", {"Rot", "Gruen", "Blau", "Klar"});
        CHECK(colour_titles(plan_of(arrangement)).empty());
        arrangement.settings.of(ProcessId::combine_channels)
            .all.set_from_text("filters", "Rot=R; Gruen=G; Blau=B; Klar=L");
        CHECK(colour_titles(plan_of(arrangement)) ==
              std::vector<std::string>{"Combine Channels: M 31 · RGB",
                                       "Combine Channels: M 31 · LRGB"});
        arrangement.settings.of(ProcessId::combine_channels)
            .all.set_from_text("lightness", "false");
        CHECK(colour_titles(plan_of(arrangement)) ==
              std::vector<std::string>{"Combine Channels: M 31 · RGB"});
    }
    SECTION("several stacks of a filter") {
        Arrangement arrangement = arranged("several", {"Ha", "OIII"});
        SyntheticFrame light;
        light.width = starbench::test::nights_width;
        light.height = starbench::test::nights_height;
        light.filter = "Ha";
        light.object = "M 31";
        light.exposure = 120.0;
        light.local_time = "2026-11-13T22:00:00";
        light.stars = &starbench::test::nights_field();
        for (unsigned i = 0; i < 3; ++i) {
            light.seed = 800 + i;
            light.shift_x = 0.5 * i;
            const fs::path file = folder / "long" / ("long_" + std::to_string(i) + ".fits");
            starbench::test::write_synthetic_frame(file, light);
            arrangement.frames.push_back({text_of(file), std::nullopt, std::nullopt});
        }
        const Plan plan = plan_of(arrangement);
        INFO(findings_of(plan));
        CHECK(count_form(plan.findings, "{1} has several stacks of {2}; the colour images take "
                                        "the one whose integration holds the most exposure, by "
                                        "the plan {3}.") == 1);
        // The lights of 120 s hold more light than those of 60 s; the run chooses between them.
        const Step& colour = step_of(plan, StepKind::colour, "HOO");
        CHECK_THAT(text_of(colour.inputs.front()), ContainsSubstring("M_31_Ha_120s"));
        REQUIRE(colour.colour_choices.size() == colour.inputs.size());
        REQUIRE(colour.colour_choices.front().size() == 2);
        CHECK(colour.colour_choices.front().front() == colour.inputs.front());
        CHECK_THAT(text_of(colour.colour_choices.front().back()), ContainsSubstring("M_31_Ha_60s"));
        CHECK(colour.colour_choices.back().empty());
    }
}

TEST_CASE("Integration of preprocessing chooses its rejection by the count of lights",
          "[preprocessing][preprocessing_run]") {
    using starbench::IntegrationRejection;
    using starbench::preprocessing::automatic_integration_rejection;
    CHECK(automatic_integration_rejection(1) == IntegrationRejection::none);
    CHECK(automatic_integration_rejection(2) == IntegrationRejection::none);
    CHECK(automatic_integration_rejection(3) == IntegrationRejection::percentile_clipping);
    CHECK(automatic_integration_rejection(5) == IntegrationRejection::percentile_clipping);
    CHECK(automatic_integration_rejection(6) == IntegrationRejection::robust_sigma_clipping);
    CHECK(automatic_integration_rejection(9) == IntegrationRejection::robust_sigma_clipping);
    CHECK(automatic_integration_rejection(10) == IntegrationRejection::winsorised_sigma_clipping);
    CHECK(automatic_integration_rejection(400) == IntegrationRejection::winsorised_sigma_clipping);
    // Each boundary in a run.
    const fs::path folder = starbench::test::fresh_directory("preprocessing_automatic_rejection");
    for (const unsigned lights : {2U, 3U, 5U, 6U, 9U, 10U}) {
        DYNAMIC_SECTION(lights << " lights") {
            const fs::path frames = folder / ("frames_" + std::to_string(lights));
            starbench::test::write_synthetic_nights(frames, small_nights({"L"}, lights));
            Arrangement arrangement =
                arrangement_of(frames, folder / ("out_" + std::to_string(lights)));
            arrangement.settings.of(ProcessId::local_normalisation).on = false;
            arrangement.settings.of(ProcessId::frame_review).on = false;
            const Plan plan = plan_of(arrangement);
            REQUIRE(step_of(plan, StepKind::integration, "· L").automatic_rejection);
            const RunReport report = run(plan);
            require_done(plan, report);
            const std::string expected =
                std::string(starbench::identifier(automatic_integration_rejection(lights))) +
                " (automatic by count: " + std::to_string(lights) + " lights)";
            CHECK_THAT(report_of(plan, report, StepKind::integration, "· L").summary,
                       ContainsSubstring(expected));
        }
    }
}

TEST_CASE("Frame Review of preprocessing measures the weight where a rule asks for it",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_weight_rule");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    SyntheticFrame blurred;
    blurred.width = starbench::test::nights_width;
    blurred.height = starbench::test::nights_height;
    blurred.filter = "L";
    blurred.object = "M 31";
    blurred.seed = 300;
    blurred.stars = &starbench::test::nights_field();
    blurred.star_fwhm = 6.0;
    blurred.shift_x = 1.5;
    starbench::test::write_synthetic_frame(folder / "frames" / "lights" / "M31_L_blurred.fits",
                                           blurred);
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::frame_review)
        .all.set_from_text("rules", "weight below factor 0.5 on");
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    const auto& reviewed = report_of(plan, report, StepKind::measures, "· L");
    REQUIRE(reviewed.left_out.size() == 1);
    CHECK_THAT(text_of(reviewed.left_out.front()), ContainsSubstring("M31_L_blurred"));
    CHECK(
        std::any_of(reviewed.details.begin(), reviewed.details.end(), [](const std::string& line) {
            return line.find(", weight 1") != std::string::npos;
        }));
}

TEST_CASE("Frame Review of preprocessing takes the total exposure in a weight formula",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_formula_exposure");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    // Every light stands for a total of its own, with exposures of one length.
    std::vector<fs::path> lights;
    for (const auto& entry : fs::recursive_directory_iterator(folder / "frames" / "lights")) {
        if (entry.is_regular_file()) {
            lights.push_back(entry.path());
        }
    }
    std::sort(lights.begin(), lights.end());
    REQUIRE(lights.size() == 4);
    for (std::size_t k = 0; k < lights.size(); ++k) {
        starbench::Image light = starbench::load_image(lights[k]);
        light.metadata().keywords.push_back({"DIT", 60.0, "[s]"});
        light.metadata().keywords.push_back({"TEXPTIME", k == 0 ? 120.0 : 240.0, "[s]"});
        starbench::save_image(light, lights[k]);
    }
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    auto& review = arrangement.settings.of(ProcessId::frame_review).all;
    review.set_from_text("weight_formula", "exposure");
    review.set_from_text("rules", "weight below value 0.75 on");
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    const auto& reviewed = report_of(plan, report, StepKind::measures, "· L");
    REQUIRE(reviewed.left_out.size() == 1);
    CHECK_THAT(text_of(reviewed.left_out.front()), ContainsSubstring(text_of(lights[0].stem())));
}

TEST_CASE("Existing results of preprocessing are skipped, refused or replaced",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_existing");
    SyntheticNights nights = small_nights({"R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    switch_new_processes(arrangement, true);
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first_plan = plan_of(arrangement);
    require_done(first_plan, run(first_plan));
    // The results of the first run, by their file; a FITS file without the time of its save,
    // which is another when a run makes the file again.
    using starbench::test::without_written_date;
    std::map<std::string, std::string> first;
    for (const std::string& file : files_below(out)) {
        if (file.rfind("logs", 0) != 0) {
            first[file] = without_written_date(starbench::test::read_file(out / file));
        }
    }
    const auto unchanged = [&](const std::string& file) {
        return without_written_date(starbench::test::read_file(out / file)) == first.at(file);
    };
    for (const char* kind : {"masters/", "calibrated/", "registered/", "normalised/", "stacks/",
                             "drizzled/", "colour/"}) {
        INFO(kind);
        CHECK(std::any_of(first.begin(), first.end(),
                          [&](const auto& entry) { return entry.first.rfind(kind, 0) == 0; }));
    }

    SECTION("Fail: every result that exists is a problem") {
        arrangement.run.existing = starbench::ExistingResults::fail;
        const Plan plan = plan_of(arrangement);
        const auto system = starbench::preprocessing::system_findings(plan);
        for (const char* kind : {"/masters/", "/calibrated/", "/registered/", "/normalised/",
                                 "/stacks/", "/drizzled/", "/colour/"}) {
            INFO(kind);
            CHECK(std::any_of(system.begin(), system.end(), [&](const Finding& finding) {
                return finding.form == "{1} exists already; choose Replace for existing results "
                                       "or another output folder." &&
                       with_slashes(finding.values.front()).find(kind) != std::string::npos;
            }));
        }
    }
    SECTION("Skip without a record of the run: the run is refused and changes nothing") {
        arrangement.run.existing = starbench::ExistingResults::skip;
        const fs::path journal = starbench::preprocessing::journal_path(out);
        REQUIRE(fs::exists(journal));
        fs::remove(journal);
        // Some results gone: those there still refuse the run, which reads or removes none.
        fs::remove(out / "stacks" / "M_31_G.fits");
        first.erase("stacks/M_31_G.fits");
        const std::vector<std::string> before = files_below(out);
        const Plan plan = plan_of(arrangement);
        INFO(findings_of(plan));
        REQUIRE(plan.runnable());
        const auto system = starbench::preprocessing::system_findings(plan);
        REQUIRE(count_form(system, unrecorded_form) == 1);
        const auto refusal = std::find_if(system.begin(), system.end(), [](const Finding& each) {
            return each.form == unrecorded_form;
        });
        CHECK(refusal->severity == Severity::problem);
        CHECK(refusal->values.front() == std::to_string(first.size()));
        CHECK_THROWS_WITH(
            starbench::preprocessing::run_plan(plan, {}, nullptr, &nights_catalogue()),
            ContainsSubstring("but no trusted record of the run that made them"));
        CHECK_FALSE(fs::exists(journal));
        CHECK_FALSE(fs::exists(out / "stacks" / "M_31_G.fits"));
        for (const auto& [file, bytes] : first) {
            INFO(file);
            CHECK(unchanged(file));
        }
        CHECK(files_below(out) == before);
    }
    SECTION("Skip with the record of the run: what is unchanged is taken from the earlier run") {
        arrangement.run.existing = starbench::ExistingResults::skip;
        const Plan plan = plan_of(arrangement);
        const auto system = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(system));
        CHECK(count_form(system, "{1} of {2} steps are taken from an earlier run: their "
                                 "settings are unchanged, and their frames by path, size and "
                                 "time of change.") == 1);
        const RunReport report = run(plan);
        require_done(plan, report);
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title << ": " << report.steps[i].summary);
            CHECK_FALSE(report.steps[i].earlier.empty());
        }
        for (const auto& [file, bytes] : first) {
            INFO(file);
            CHECK(unchanged(file));
        }
        // A stack and a light without the line pattern gone: they are made again, and every
        // step that reads what they make, as nothing proves that they made the same again; the
        // steps before them stay taken.
        fs::remove(out / "stacks" / "M_31_G.fits");
        const fs::path calibrated = out / "calibrated" / "R_60s_2026-11-13";
        fs::remove(calibrated / "M31_R_0_1_calibrated_cc.fits");
        const RunReport again = run(plan);
        require_done(plan, again);
        CHECK(report_of(plan, again, StepKind::integration, "· G").earlier.empty());
        CHECK(report_of(plan, again, StepKind::plate_solve, "M_31_G.fits").earlier.empty());
        CHECK_FALSE(report_of(plan, again, StepKind::calibration, "R · 60 s").earlier.empty());
        CHECK_FALSE(report_of(plan, again, StepKind::line_pattern, "B · 60 s").earlier.empty());
        const auto& pattern = report_of(plan, again, StepKind::line_pattern, "R · 60 s");
        CHECK(pattern.earlier.empty());
        CHECK(pattern.taken.size() == 2);
        CHECK(pattern.frames_done == 3);
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title);
            const StepKind kind = plan.steps[i].kind;
            const bool before = kind == StepKind::master || kind == StepKind::calibration ||
                                kind == StepKind::line_pattern;
            if (!before) {
                CHECK(again.steps[i].earlier.empty());
            }
        }
        // Made again of the same frames and settings, they are the same.
        for (const auto& [file, bytes] : first) {
            INFO(file);
            CHECK(unchanged(file));
        }
        // A registered light gone: the target is registered again, whole, and what comes after
        // it is made again; what comes before is taken.
        fs::remove(out / "registered" / "M_31" / "R_60s_2026-11-13" /
                   "M31_R_0_0_calibrated_cc_registered.fits");
        const RunReport registered = run(plan);
        require_done(plan, registered);
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title);
            const StepKind kind = plan.steps[i].kind;
            const bool before = kind == StepKind::master || kind == StepKind::calibration ||
                                kind == StepKind::line_pattern || kind == StepKind::reference;
            CHECK(registered.steps[i].earlier.empty() == !before);
        }
        // A record that lists a file under a step of the plan that the step does not make is not
        // trusted: nothing is taken from it, and Skip is refused.
        const fs::path journal = starbench::preprocessing::journal_path(out);
        const std::string written = starbench::test::read_file(journal);
        const std::string known = "\"path\": \"stacks/M_31_B.fits\"";
        REQUIRE(written.find(known) != std::string::npos);
        std::string text = written;
        text.replace(text.find(known), known.size(), "\"path\": \"stacks/elsewhere.fits\"");
        starbench::test::write_file(journal, text);
        const auto foreign = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(foreign));
        CHECK(count_form(foreign, "The record of the earlier run in {1} is not trusted, as {2}: no "
                                  "result is taken from it.") == 1);
        CHECK(count_form(foreign, unrecorded_form) == 1);
        // Listed as a file of an earlier plan instead (another step), it is no file of this
        // plan's steps: the stack in the way of the steps made is one the record does not know,
        // which is a problem, and the step fails rather than replace it.
        namespace pre = starbench::preprocessing;
        starbench::test::write_file(journal, written);
        auto earlier = pre::read_journal(out).journal;
        const auto elsewhere = out / "stacks/elsewhere.fits";
        auto stamp = earlier.files.at(out / "stacks/M_31_B.fits");
        earlier.files.erase(out / "stacks/M_31_B.fits");
        stamp.step = "integration|stack:earlier|stacks/elsewhere.fits";
        stamp.generation = "1234567890abcdef";
        auto& producer = earlier.steps[stamp.step];
        producer.key = stamp.step;
        producer.digest = stamp.digest;
        producer.generation = stamp.generation;
        producer.state = StepState::failed;
        earlier.files.emplace(elsewhere, stamp);
        starbench::test::write_file(journal, pre::journal_json(earlier, out));
        const auto unknown = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(unknown));
        CHECK(count_form(unknown, "{1} exists already, but the record of the earlier run does "
                                  "not know it; choose Replace for existing results or another "
                                  "output folder.") == 1);
        const RunReport refused = run(plan);
        const auto& stack = report_of(plan, refused, StepKind::integration, "· B");
        CHECK(stack.state == StepState::failed);
        CHECK_THAT(stack.reason, ContainsSubstring("does not know it"));
        CHECK(unchanged("stacks/M_31_B.fits"));
    }
    SECTION("Replace: every result is made again, the same") {
        arrangement.run.existing = starbench::ExistingResults::replace;
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        for (const auto& step : report.steps) {
            CHECK(step.taken.empty());
        }
        for (const char* result :
             {"stacks/M_31_R.fits", "drizzled/M_31_R_drizzle.fits", "colour/M_31_RGB.fits"}) {
            INFO(result);
            CHECK(unchanged(result));
        }
    }
}

TEST_CASE("A run of preprocessing cancelled in a process after the integration leaves no "
          "partial results",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_cancel_new");
    SyntheticNights nights = small_nights({"R", "G", "B"}, 3);
    nights.pointing = true;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    for (const StepKind kind : {StepKind::line_pattern, StepKind::local_normalisation,
                                StepKind::drizzle, StepKind::colour, StepKind::plate_solve}) {
        const std::string name(starbench::preprocessing::step_kind_identifier(kind));
        DYNAMIC_SECTION(name) {
            const fs::path out = folder / ("out_" + name);
            Arrangement arrangement = arrangement_of(folder / "frames", out);
            switch_new_processes(arrangement, true);
            const Plan plan = plan_of(arrangement);
            REQUIRE(plan.runnable());
            std::atomic<bool> cancel{false};
            Canceller canceller(plan, kind, cancel);
            starbench::ExecutionContext context;
            context.cancel = &cancel;
            const RunReport report = run(plan, context, &canceller);
            CHECK(report.cancelled);
            bool reached = false;
            for (std::size_t i = 0; i < plan.steps.size(); ++i) {
                reached = reached || plan.steps[i].kind == kind;
                INFO(plan.steps[i].title);
                CHECK(report.steps[i].state == (reached ? StepState::cancelled : StepState::done));
            }
            const std::vector<std::string> files = files_below(out);
            INFO(::Catch::Detail::stringify(files));
            CHECK(files_below(out / "calibrated").empty());
            const std::vector<std::string> drizzled = files_below(out / "drizzled");
            CHECK(std::count_if(drizzled.begin(), drizzled.end(), [](const std::string& file) {
                      return file.ends_with("_drizzle.fits");
                  }) == (kind == StepKind::colour || kind == StepKind::plate_solve ? 3 : 0));
            CHECK(files_below(out / "colour").size() == (kind == StepKind::plate_solve ? 1 : 0));
            if (kind == StepKind::plate_solve) {
                CHECK_FALSE(solved(out / "stacks" / "M_31_R.fits"));
            }
            CHECK(entries_beginning(out, ".starbench-temporary-").empty());
            CHECK(std::none_of(files.begin(), files.end(), [](const std::string& file) {
                return file.find(".partial") != std::string::npos ||
                       file.find(".tmp") != std::string::npos ||
                       file.find("_registered.fits") != std::string::npos;
            }));
            CHECK(fs::exists(out / "logs" / "report.txt"));
        }
    }
}

namespace {

/// Notes at each step's start whether the run's own temporary folder is there.
class TemporaryWatcher : public starbench::preprocessing::RunObserver {
  public:
    explicit TemporaryWatcher(fs::path out) : out_(std::move(out)) {}

    void step_started(std::size_t /*step*/) override {
        const auto own = entries_beginning(out_, ".starbench-temporary-");
        folders.insert(own.begin(), own.end());
#ifndef _WIN32
        for (const auto& name : own) {
            if (name != ".starbench-temporary-0123456789abcdef") {
                const auto shared = fs::perms::group_all | fs::perms::others_all;
                private_folder = private_folder && (fs::status(out_ / name).permissions() &
                                                    shared) == fs::perms::none;
            }
        }
#endif
        ++started;
    }

    std::set<std::string> folders;
    bool private_folder = true;
    std::size_t started = 0;

  private:
    fs::path out_;
};

} // namespace

TEST_CASE("The checks and the run of preprocessing leave every file they did not make",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_foreign_files");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    const fs::path out = folder / "out";
    fs::create_directories(out / ".temporary");
    fs::create_directories(out / ".starbench-temporary-0123456789abcdef");
    // Files of the user, or of another run, of the names the checks and the run once used.
    starbench::test::write_file(out / ".starbench-write-test", "mine");
    starbench::test::write_file(out / ".temporary" / "other-work.fits", "other work");
    starbench::test::write_file(out / ".starbench-temporary-0123456789abcdef" / "work.fits",
                                "another run");
    const std::vector<std::string> foreign = files_below(out);
    REQUIRE(foreign.size() == 3);
    const auto unchanged = [&] {
        CHECK(starbench::test::read_file(out / ".starbench-write-test") == "mine");
        CHECK(starbench::test::read_file(out / ".temporary" / "other-work.fits") == "other work");
        CHECK(starbench::test::read_file(out / ".starbench-temporary-0123456789abcdef" /
                                         "work.fits") == "another run");
    };
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    for (const auto existing : {starbench::ExistingResults::fail, starbench::ExistingResults::skip,
                                starbench::ExistingResults::replace}) {
        arrangement.run.existing = existing;
        const Plan plan = plan_of(arrangement);
        const auto system = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(system));
        CHECK(count_form(system, "No file can be written in {1}.") == 0);
        unchanged();
        CHECK(entries_beginning(out, ".starbench-write-test-").empty());
    }
    // A folder the checks cannot write in is found.
#ifndef _WIN32
    if (::getuid() != 0) {
        const fs::path closed = folder / "closed";
        fs::create_directories(closed);
        fs::permissions(closed, fs::perms::owner_read | fs::perms::owner_exec);
        Arrangement refused = arrangement;
        refused.output_folder = text_of(closed / "out");
        const auto system = starbench::preprocessing::system_findings(plan_of(refused));
        CHECK(count_form(system, "No file can be written in {1}.") == 1);
        fs::permissions(closed, fs::perms::owner_all);
        CHECK(fs::is_empty(closed));
    }
#endif
    arrangement.run.existing = starbench::ExistingResults::fail;
    const Plan plan = plan_of(arrangement);
    TemporaryWatcher watcher(out);
    const RunReport report = run(plan, {}, &watcher);
    require_done(plan, report);
    unchanged();
    // Each step had the run's own temporary folder, one and new, which is gone at the end.
    CHECK(watcher.started > 0);
    REQUIRE(watcher.folders.size() == 2);
    CHECK(watcher.private_folder);
    CHECK(watcher.folders.count(".starbench-temporary-0123456789abcdef") == 1);
    CHECK(entries_beginning(out, ".starbench-temporary-") ==
          std::vector<std::string>{".starbench-temporary-0123456789abcdef"});
    CHECK(entries_beginning(out, ".starbench-write-test-").empty());
}

TEST_CASE("The registration record of preprocessing is a result: it is checked and a cancelled "
          "run leaves the one of an earlier run",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_record_owned");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    const Plan first = plan_of(arrangement);
    const fs::path record = step_of(first, StepKind::registration, "L").record;
    REQUIRE_FALSE(record.empty());
    require_done(first, run(first));
    REQUIRE(fs::exists(record));
    const std::string earlier = starbench::test::read_file(record);

    SECTION("Fail: the record alone is a result that exists") {
        for (const std::string& file : files_below(out)) {
            if (out / file != record && file.rfind("logs", 0) != 0) {
                fs::remove(out / file);
            }
        }
        arrangement.run.existing = starbench::ExistingResults::fail;
        const Plan plan = plan_of(arrangement);
        const auto system = starbench::preprocessing::system_findings(plan);
        INFO(starbench::preprocessing::findings_text(system));
        CHECK(std::count_if(system.begin(), system.end(), [&](const Finding& finding) {
                  return finding.form == "{1} exists already; choose Replace for existing "
                                         "results or another output folder." &&
                         finding.values.front() == text_of(record);
              }) == 1);
        // A run that does not ask the checks fails the registration rather than replace it.
        const RunReport report = run(plan);
        const auto& registration = report_of(plan, report, StepKind::registration, "L");
        CHECK(registration.state == StepState::failed);
        CHECK_THAT(registration.reason, ContainsSubstring("registration.json exists already"));
        CHECK(starbench::test::read_file(record) == earlier);
    }
    SECTION("Replace, cancelled in the registration") {
        arrangement.run.existing = starbench::ExistingResults::replace;
        const Plan plan = plan_of(arrangement);
        std::atomic<bool> cancel{false};
        Canceller canceller(plan, StepKind::registration, cancel);
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        const RunReport report = run(plan, context, &canceller);
        REQUIRE(report.cancelled);
        CHECK(report_of(plan, report, StepKind::registration, "L").state == StepState::cancelled);
        REQUIRE(fs::exists(record));
        CHECK(starbench::test::read_file(record) == earlier);
    }
}

namespace {

/// Writes three darks of the nights' size, with their hot pixels, of an exposure and temperature.
std::vector<ArrangedFrame> write_darks(const fs::path& folder, double exposure, double temperature,
                                       std::size_t warm_pixels = 0) {
    std::vector<ArrangedFrame> darks;
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame dark;
        dark.image_type = "Dark";
        dark.width = starbench::test::nights_width;
        dark.height = starbench::test::nights_height;
        dark.exposure = exposure;
        dark.temperature = temperature;
        dark.hot_pixels = starbench::test::nights_hot_pixels();
        dark.warm_pixels = warm_pixels;
        dark.seed = 40 + i;
        const fs::path file = folder / ("dark_" + std::to_string(i) + ".fits");
        starbench::test::write_synthetic_frame(file, dark);
        darks.push_back({text_of(file), std::nullopt, std::nullopt});
    }
    return darks;
}

/// The arrangement with other darks in place of the nights' own.
void replace_darks(Arrangement& arrangement, const std::vector<ArrangedFrame>& darks) {
    std::erase_if(arrangement.frames, [](const ArrangedFrame& frame) {
        return with_slashes(frame.path).find("/darks/") != std::string::npos;
    });
    arrangement.frames.insert(arrangement.frames.end(), darks.begin(), darks.end());
}

bool any_detail(const starbench::preprocessing::StepReport& report, std::string_view text) {
    return std::any_of(report.details.begin(), report.details.end(), [&](const std::string& line) {
        return line.find(text) != std::string::npos;
    });
}

} // namespace

TEST_CASE("Dark optimisation of preprocessing gets the bias it needs: a warm dark is optimised and "
          "the factor of a dark that fits is measured",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_dark_optimised");
    // Darks and lights of many warm pixels, whose dark current the lights have one and a half
    // times as strong.
    SyntheticNights nights = small_nights({"L"});
    nights.warm_pixels = 400;
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    for (const bool warm : {false, true}) {
        DYNAMIC_SECTION((warm ? "a warm dark" : "a dark that fits")) {
            Arrangement arrangement =
                arrangement_of(folder / "frames", folder / (warm ? "out_warm" : "out_fits"));
            if (warm) {
                replace_darks(arrangement, write_darks(folder / "warm", 60.0, -4.0, 400));
            }
            arrangement.settings.of(ProcessId::local_normalisation).on = false;
            const Plan plan = plan_of(arrangement);
            const Step& calibration = step_of(plan, StepKind::calibration, "L ");
            REQUIRE(calibration.calibration.dark_fits == !warm);
            CHECK(calibration.calibration.dark_scaling == starbench::DarkScaling::automatic);
            REQUIRE(calibration.calibration.master_bias.has_value());
            const RunReport report = run(plan);
            require_done(plan, report);
            const auto& calibrated = report_of(plan, report, StepKind::calibration, "L ");
            INFO(::Catch::Detail::stringify(calibrated.details));
            INFO(::Catch::Detail::stringify(calibrated.warnings));
            if (warm) {
                CHECK(any_detail(calibrated, "; dark scaled by 1.5"));
                CHECK_FALSE(any_detail(calibrated, "the dark fits and is not scaled"));
            } else {
                CHECK(any_detail(calibrated, "; the dark fits and is not scaled, its factor "
                                             "measures 1.5"));
            }
            CHECK(std::none_of(calibrated.warnings.begin(), calibrated.warnings.end(),
                               [](const std::string& warning) {
                                   return warning.find("the master bias is not used") !=
                                          std::string::npos;
                               }));
        }
    }
    SECTION("Never: the dark that fits is subtracted as it is, without the bias") {
        Arrangement arrangement = arrangement_of(folder / "frames", folder / "out_never");
        arrangement.settings.of(ProcessId::calibration)
            .all.set_from_text("dark_optimisation", "never");
        const Plan plan = plan_of(arrangement);
        CHECK_FALSE(step_of(plan, StepKind::calibration, "L ").calibration.master_bias);
    }
}

TEST_CASE("The masters of a group of preprocessing follow its own calibration settings",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_own_rules");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    // Darks of 120 s for lights of 60 s.
    replace_darks(arrangement, write_darks(folder / "long", 120.0, -10.0));
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    const Plan first = plan_of(arrangement);
    const std::string r_group = step_of(first, StepKind::calibration, "R ").scope.key;
    // Automatic for all: no dark fits the lights of 60 s.
    CHECK_FALSE(step_of(first, StepKind::calibration, "R ").calibration.master_dark);
    // The group of R scales its dark by the exposure time: the dark of 120 s and the bias.
    auto& own = arrangement.settings.of(ProcessId::calibration)
                    .own_settings(Scope{ScopeKind::group, r_group})
                    .values;
    own["dark_optimisation"] = "never";
    own["scale_dark"] = "true";
    const Plan plan = plan_of(arrangement);
    INFO(findings_of(plan));
    const Step& r = step_of(plan, StepKind::calibration, "R ");
    REQUIRE(r.calibration.master_dark.has_value());
    REQUIRE(r.calibration.master_bias.has_value());
    CHECK(r.calibration.dark_scaling == starbench::DarkScaling::exposure_time);
    CHECK_FALSE(step_of(plan, StepKind::calibration, "L ").calibration.master_dark);
    const RunReport report = run(plan);
    require_done(plan, report);
    const auto& calibrated = report_of(plan, report, StepKind::calibration, "R ");
    INFO(::Catch::Detail::stringify(calibrated.details));
    CHECK(any_detail(calibrated, "; dark scaled by 0.500"));

    // A group whose dark does not contain the bias takes the bias, alone.
    Arrangement without = arrangement_of(folder / "frames", folder / "out_without");
    without.settings.of(ProcessId::calibration).all.set_from_text("dark_optimisation", "never");
    without.settings.of(ProcessId::calibration)
        .own_settings(Scope{ScopeKind::group, r_group})
        .values["dark_includes_bias"] = "no";
    const Plan apart = plan_of(without);
    CHECK(step_of(apart, StepKind::calibration, "R ").calibration.master_bias.has_value());
    CHECK_FALSE(step_of(apart, StepKind::calibration, "L ").calibration.master_bias.has_value());
}

TEST_CASE("Each switch of preprocessing has its effect for all and for each scope, or a problem "
          "says what it needs",
          "[preprocessing][preprocessing_plan]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_switches");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L", "R"}));
    Arrangement base = arrangement_of(folder / "frames", folder / "out");
    base.settings.of(ProcessId::local_normalisation).on = false;
    const Plan whole = plan_of(base);
    REQUIRE(whole.runnable());
    const std::string r_group = step_of(whole, StepKind::calibration, "R ").scope.key;
    // "Calibration: R · 60 s · 2026-11-13": the group's title after the process.
    const std::string calibration_title = step_of(whole, StepKind::calibration, "R ").title;
    const std::string r_title = calibration_title.substr(calibration_title.find(": ") + 2);
    const std::string dark_group = step_of(whole, StepKind::master, "Master dark").scope.key;
    REQUIRE(whole.targets.size() == 1);
    const std::string target = whole.targets.front().key;
    std::string r_stack;
    for (const auto& stack : whole.stacks) {
        if (stack.stack.filter == "R") {
            r_stack = stack.stack.key;
        }
    }
    REQUIRE_FALSE(r_stack.empty());
    const auto needs = [](const Plan& plan, const std::string& process, const std::string& needed,
                          const std::string& scope) {
        return std::count_if(plan.findings.begin(), plan.findings.end(), [&](const Finding& f) {
            return f.form == "{1} needs {2}, which is off for {3}." &&
                   f.values == std::vector<std::string>{process, needed, scope};
        });
    };
    const auto forms = starbench::preprocessing::plan_message_forms();
    const auto known = [&](const Plan& plan) {
        for (const Finding& finding : plan.findings) {
            INFO(finding.form);
            CHECK(std::find(forms.begin(), forms.end(), finding.form) != forms.end());
        }
    };

    SECTION("Masters, for all, a kind and a group") {
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::masters).on = false;
        Plan plan = plan_of(arrangement);
        CHECK(count_kind(plan, StepKind::master) == 0);
        CHECK(count_form(plan.findings, "{1} is not made: Masters is off for these frames.") == 4);
        CHECK(count_form(plan.findings, "{1}: no master to calibrate them with.") == 2);
        CHECK_FALSE(plan.runnable());
        known(plan);
        for (const Scope& scope :
             {Scope{ScopeKind::kind, "dark"}, Scope{ScopeKind::group, dark_group}}) {
            arrangement = base;
            arrangement.settings.of(ProcessId::masters).own_settings(scope).on = false;
            plan = plan_of(arrangement);
            INFO(findings_of(plan));
            CHECK(count_kind(plan, StepKind::master) == 3);
            CHECK(count_form(plan.findings, "{1} is not made: Masters is off for these frames.") ==
                  1);
            const Step& calibration = step_of(plan, StepKind::calibration, "L ");
            CHECK_FALSE(calibration.calibration.master_dark);
            CHECK(calibration.calibration.master_bias);
            CHECK(plan.runnable());
        }
    }
    SECTION("Calibration, for a group: its lights go on as they are") {
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::calibration)
            .own_settings(Scope{ScopeKind::group, r_group})
            .on = false;
        // Cosmetic Correction works within the calibration.
        Plan plan = plan_of(arrangement);
        CHECK(needs(plan, "Cosmetic Correction", "Calibration", "Lights " + r_title) == 1);
        CHECK_FALSE(plan.runnable());
        known(plan);
        arrangement.settings.of(ProcessId::cosmetic_correction)
            .own_settings(Scope{ScopeKind::group, r_group})
            .on = false;
        plan = plan_of(arrangement);
        INFO(findings_of(plan));
        CHECK(count_kind(plan, StepKind::calibration) == 1);
        CHECK(count_form(plan.findings,
                         "The lights {1} are not calibrated: Calibration is off for them.") == 1);
        known(plan);
        const Step& registration = step_of(plan, StepKind::registration, "R ");
        for (const fs::path& input : registration.inputs) {
            CHECK(text_of(input.parent_path()) == text_of(folder / "frames" / "lights"));
        }
        for (const Step& step : plan.steps) {
            for (const fs::path& file : step.remove_after) {
                CHECK(with_slashes(text_of(file)).find("/frames/") == std::string::npos);
            }
        }
        const std::string light =
            starbench::test::read_file(folder / "frames" / "lights" / "M31_R_0_0.fits");
        const RunReport report = run(plan);
        require_done(plan, report);
        CHECK(fs::exists(folder / "out" / "stacks" / "M_31_R.fits"));
        CHECK(starbench::test::read_file(folder / "frames" / "lights" / "M31_R_0_0.fits") == light);
        fs::remove_all(folder / "out");
    }
    SECTION("Integration, for a stack, and what needs it") {
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::integration)
            .own_settings(Scope{ScopeKind::stack, r_stack})
            .on = false;
        Plan plan = plan_of(arrangement);
        CHECK(count_kind(plan, StepKind::integration) == 1);
        CHECK(needs(plan, "Frame Review", "Integration", "M 31 · R") == 1);
        CHECK_FALSE(plan.runnable());
        known(plan);
        arrangement.settings.of(ProcessId::frame_review)
            .own_settings(Scope{ScopeKind::stack, r_stack})
            .on = false;
        plan = plan_of(arrangement);
        INFO(findings_of(plan));
        CHECK(plan.runnable());
        CHECK(count_kind(plan, StepKind::integration) == 1);
        CHECK(count_kind(plan, StepKind::measures) == 1);
        CHECK(count_kind(plan, StepKind::registration) == 2);
        // Combine Channels of a target none of whose stacks is integrated.
        arrangement.settings.of(ProcessId::integration).on = false;
        arrangement.settings.of(ProcessId::frame_review).on = false;
        arrangement.settings.of(ProcessId::combine_channels)
            .own_settings(Scope{ScopeKind::target, target})
            .on = true;
        plan = plan_of(arrangement);
        CHECK(count_form(plan.findings, "{1} needs Integration, which is off.") == 1);
        known(plan);
    }
    SECTION("Star Alignment, for a target, and what needs it") {
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::star_alignment)
            .own_settings(Scope{ScopeKind::target, target})
            .on = false;
        Plan plan = plan_of(arrangement);
        CHECK(count_kind(plan, StepKind::registration) == 0);
        CHECK(count_kind(plan, StepKind::integration) == 0);
        CHECK(needs(plan, "Integration", "Star Alignment", "M 31") == 1);
        CHECK_FALSE(plan.runnable());
        known(plan);
        // Off for all, the problem is the one of all.
        arrangement = base;
        arrangement.settings.of(ProcessId::star_alignment).on = false;
        plan = plan_of(arrangement);
        CHECK(count_form(plan.findings, "Integration needs Star Alignment, which is off.") == 1);
        // Calibration alone.
        arrangement.settings.of(ProcessId::integration).on = false;
        arrangement.settings.of(ProcessId::frame_review).on = false;
        plan = plan_of(arrangement);
        INFO(findings_of(plan));
        CHECK(plan.runnable());
        CHECK(count_kind(plan, StepKind::calibration) == 2);
        CHECK(count_kind(plan, StepKind::reference) == 0);
        // Its stacks are named all the same, for own settings.
        CHECK(plan.stacks.size() == 2);
    }
    SECTION("Own settings of a scope a process does not take") {
        Arrangement arrangement = base;
        arrangement.settings.of(ProcessId::integration)
            .own_settings(Scope{ScopeKind::group, r_group})
            .values["sigma_low"] = "3";
        const Plan plan = plan_of(arrangement);
        const auto found =
            std::find_if(plan.findings.begin(), plan.findings.end(), [](const Finding& finding) {
                return finding.form == "{1} takes no own settings of a {3}: those of "
                                       "{2} are not used.";
            });
        REQUIRE(found != plan.findings.end());
        CHECK(found->values == std::vector<std::string>{"Integration", r_title, "group"});
        CHECK(found->severity == Severity::note);
        known(plan);
    }
}

TEST_CASE("Frame Review of preprocessing leaves out the same lights under Skip with the record of "
          "the run and under Replace without it",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_skip_review");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 5));
    // A light of twice the sky's background, which the rule on the background leaves out.
    SyntheticFrame bright;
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
    starbench::test::write_synthetic_frame(folder / "frames" / "lights" / "M31_L_bright.fits",
                                           bright);
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::frame_review)
        .all.set_from_text("rules", "background above factor 1.5 on");
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first_plan = plan_of(arrangement);
    const RunReport first = run(first_plan);
    require_done(first_plan, first);
    const auto left_out = [](const Plan& plan, const RunReport& report) {
        return report_of(plan, report, StepKind::measures, "· L").left_out;
    };
    REQUIRE(left_out(first_plan, first).size() == 1);
    CHECK_THAT(text_of(left_out(first_plan, first).front()), ContainsSubstring("M31_L_bright"));
    const auto integrated = [](const Plan& plan, const RunReport& report) {
        return report_of(plan, report, StepKind::integration, "· L").frames_done;
    };
    CHECK(integrated(first_plan, first) == 5);
    const fs::path stack = out / "stacks" / "M_31_L.fits";
    const fs::path journal = starbench::preprocessing::journal_path(out);
    arrangement.run.existing = starbench::ExistingResults::skip;

    SECTION("With the record: the measures of the registration are taken from it") {
        fs::remove(stack);
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        CHECK_FALSE(report_of(plan, report, StepKind::registration, "L").earlier.empty());
        CHECK(report_of(plan, report, StepKind::integration, "· L").earlier.empty());
        CHECK(integrated(plan, report) == 5);
        CHECK(fs::exists(stack));
    }
    SECTION("Without the record: Skip is refused, and Replace makes the registration again") {
        fs::remove(stack);
        fs::remove(journal);
        CHECK(count_form(starbench::preprocessing::system_findings(plan_of(arrangement)),
                         unrecorded_form) == 1);
        arrangement.run.existing = starbench::ExistingResults::replace;
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        CHECK(report_of(plan, report, StepKind::registration, "L").taken.empty());
        REQUIRE(left_out(plan, report).size() == 1);
        CHECK_THAT(text_of(left_out(plan, report).front()), ContainsSubstring("M31_L_bright"));
        CHECK(integrated(plan, report) == 5);
    }
}

namespace {

/// Writes a light of the nights whose stars are faint: its weight is low.
void write_faint_light(const fs::path& frames) {
    SyntheticFrame faint;
    faint.width = starbench::test::nights_width;
    faint.height = starbench::test::nights_height;
    faint.filter = "L";
    faint.object = "M 31";
    faint.local_time = "2026-11-13T22:00:00";
    faint.seed = 500;
    faint.stars = &starbench::test::nights_field();
    faint.star_light = 0.25;
    faint.shift_x = -1.5;
    faint.hot_pixels = starbench::test::nights_hot_pixels();
    starbench::test::write_synthetic_frame(frames / "lights" / "M31_L_faint.fits", faint);
}

/// Integration by PSF signal, leaving out lights below half the highest weight.
void leave_out_light_weights(Arrangement& arrangement) {
    auto& integration = arrangement.settings.of(ProcessId::integration).all;
    integration.set_from_text("weights", "psf_signal");
    integration.set_from_text("minimum_weight", "0.5");
}

} // namespace

TEST_CASE("The automatic rejection of preprocessing counts the lights the integration takes",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_rejection_counted");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 5));
    write_faint_light(folder / "frames");
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::frame_review).on = false;
    leave_out_light_weights(arrangement);
    const Plan plan = plan_of(arrangement);
    REQUIRE(step_of(plan, StepKind::integration, "· L").automatic_rejection);
    REQUIRE(step_of(plan, StepKind::integration, "· L").inputs.size() == 6);
    const RunReport report = run(plan);
    require_done(plan, report);
    const auto& integrated = report_of(plan, report, StepKind::integration, "· L");
    INFO(integrated.summary);
    // Six lights reach the integration; its least weight leaves the faint one out, and five
    // take percentile clipping, not the robust sigma clipping of six.
    CHECK(integrated.frames_done == 5);
    CHECK_THAT(integrated.summary,
               ContainsSubstring("percentile_clipping (automatic by count: 5 lights)"));
}

TEST_CASE("A drizzle of preprocessing takes the lights its stack took, also under Skip with the "
          "record of the run and under Replace without it",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_skip_drizzle");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 5));
    write_faint_light(folder / "frames");
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::frame_review).on = false;
    arrangement.settings.of(ProcessId::drizzle_integration).on = true;
    leave_out_light_weights(arrangement);
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first_plan = plan_of(arrangement);
    const RunReport first = run(first_plan);
    require_done(first_plan, first);
    const auto drizzled = [](const Plan& plan, const RunReport& report) {
        return report_of(plan, report, StepKind::drizzle, "· L").summary;
    };
    REQUIRE(report_of(first_plan, first, StepKind::integration, "· L").frames_done == 5);
    CHECK_THAT(drizzled(first_plan, first), ContainsSubstring(" of 5 light(s)"));
    const fs::path drizzle = out / "drizzled" / "M_31_L_drizzle.fits";
    REQUIRE(fs::exists(drizzle));
    fs::remove(drizzle);
    arrangement.run.existing = starbench::ExistingResults::skip;

    SECTION("With the record: the lights the stack took are taken from it") {
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        CHECK_FALSE(report_of(plan, report, StepKind::integration, "· L").earlier.empty());
        CHECK_THAT(drizzled(plan, report), ContainsSubstring(" of 5 light(s)"));
    }
    SECTION("Without the record: Skip is refused, and Replace integrates the stack again") {
        fs::remove(starbench::preprocessing::journal_path(out));
        CHECK(count_form(starbench::preprocessing::system_findings(plan_of(arrangement)),
                         unrecorded_form) == 1);
        arrangement.run.existing = starbench::ExistingResults::replace;
        const Plan plan = plan_of(arrangement);
        const RunReport report = run(plan);
        require_done(plan, report);
        const auto& integrated = report_of(plan, report, StepKind::integration, "· L");
        CHECK(integrated.taken.empty());
        CHECK(integrated.frames_done == 5);
        CHECK_THAT(drizzled(plan, report), ContainsSubstring(" of 5 light(s)"));
    }
}

TEST_CASE("The integration of preprocessing takes no local normalisation data of an earlier run "
          "for a light whose normalisation failed",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_stale_normalisation");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::frame_review).on = false;
    arrangement.settings.of(ProcessId::local_normalisation)
        .all.set_from_text("normalised_frames", "true");
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first_plan = plan_of(arrangement);
    require_done(first_plan, run(first_plan));
    // The normalised frame of one light cannot be written again: its normalisation fails, and
    // its data file of the first run stays.
    fs::path blocked;
    for (const std::string& file : files_below(out / "normalised")) {
        if (file.find("M31_L_0_1") != std::string::npos && file.ends_with("_n.fits")) {
            blocked = out / "normalised" / file;
        }
    }
    REQUIRE_FALSE(blocked.empty());
    fs::remove(blocked);
    fs::create_directories(blocked);
    starbench::test::write_file(blocked / "in_the_way", "x");
    // Its data file of the first run cut short as well: it cannot be read, and is not opened.
    for (const std::string& file : files_below(out / "normalised")) {
        if (file.find("M31_L_0_1") != std::string::npos && file.ends_with(".sbnorm")) {
            starbench::test::write_file(out / "normalised" / file, "{ cut");
        }
    }
    arrangement.run.existing = starbench::ExistingResults::replace;
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    const auto& normalised = report_of(plan, report, StepKind::local_normalisation, "· L");
    CHECK(normalised.frames_failed == 1);
    const auto& integrated = report_of(plan, report, StepKind::integration, "· L");
    INFO(::Catch::Detail::stringify(integrated.warnings));
    CHECK(integrated.state == StepState::done);
    CHECK(integrated.frames_done == 3);
    CHECK(std::any_of(integrated.warnings.begin(), integrated.warnings.end(),
                      [](const std::string& warning) {
                          return warning.find("M31_L_0_1") != std::string::npos &&
                                 warning.find("left out, it has no local normalisation data") !=
                                     std::string::npos;
                      }));
}

TEST_CASE("A colour image of preprocessing takes the stack of a filter whose integration took the "
          "most exposure",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_colour_choice");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"Ha", "OIII"}));
    // Three lights of 120 s, two of them of poor seeing, which Frame Review leaves out: the
    // stack of 120 s takes 120 s, that of 60 s 240 s.
    for (unsigned i = 0; i < 3; ++i) {
        SyntheticFrame light;
        light.width = starbench::test::nights_width;
        light.height = starbench::test::nights_height;
        light.filter = "Ha";
        light.object = "M 31";
        light.exposure = 120.0;
        light.local_time = "2026-11-13T22:00:00";
        light.stars = &starbench::test::nights_field();
        light.star_fwhm = i == 0 ? 2.6 : 6.0;
        light.hot_pixels = starbench::test::nights_hot_pixels();
        light.seed = 800 + i;
        light.shift_x = 0.5 * i;
        starbench::test::write_synthetic_frame(
            folder / "frames" / "lights" / ("long_" + std::to_string(i) + ".fits"), light);
    }
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::combine_channels).on = true;
    arrangement.settings.of(ProcessId::frame_review)
        .all.set_from_text("rules", "fwhm above value 4 on");
    const Plan plan = plan_of(arrangement);
    const Step& colour = step_of(plan, StepKind::colour, "HOO");
    // The plan takes the stack of 120 s, of 360 s planned.
    REQUIRE_THAT(text_of(colour.inputs.front()), ContainsSubstring("M_31_Ha_120s"));
    const RunReport report = run(plan);
    require_done(plan, report);
    REQUIRE(report_of(plan, report, StepKind::measures, "Ha · 120 s").left_out.size() == 2);
    const auto& made = report_of(plan, report, StepKind::colour, "HOO");
    INFO(::Catch::Detail::stringify(made.details));
    CHECK_THAT(made.summary, ContainsSubstring("from M_31_Ha_60s.fits, M_31_OIII.fits"));
    CHECK(any_detail(made, "M_31_Ha_60s.fits: its integration took 240 s, the most of the 2 "
                           "stacks of its filter."));
}

TEST_CASE("The steps of a stack name the gain and read noise of the sensor model",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_sensor_model");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::drizzle_integration).on = true;
    for (const ProcessId process : {ProcessId::integration, ProcessId::drizzle_integration}) {
        auto& settings = arrangement.settings.of(process).all;
        settings.set_from_text("rejection", "sensor_noise_clipping");
        settings.set_from_text("sensor_gain", "0.5");
        settings.set_from_text("sensor_read_noise", "3");
    }
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    for (const StepKind kind : {StepKind::integration, StepKind::drizzle}) {
        const auto& made = report_of(plan, report, kind, "· L");
        CHECK_THAT(made.summary,
                   ContainsSubstring(". Sensor noise model: gain 0.5 e-/DN, read noise 3 e-."));
    }
}

TEST_CASE("The room a run of preprocessing needs counts its temporary files and, under Skip, only "
          "what it writes",
          "[preprocessing][preprocessing_plan]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_room");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::local_normalisation).on = false;
    arrangement.settings.of(ProcessId::drizzle_integration).on = true;
    arrangement.settings.of(ProcessId::frame_review)
        .all.set_from_text("rules", "fwhm above factor 3 on");
    arrangement.run.intermediates = Intermediates::keep_all;
    const Plan first = plan_of(arrangement);
    using starbench::preprocessing::room_needed;
    // The first pass of the drizzle's rejection: each light at the frames' size.
    const Step& drizzle = step_of(first, StepKind::drizzle, "· L");
    const std::uint64_t frame = static_cast<std::uint64_t>(starbench::test::nights_width) *
                                starbench::test::nights_height * sizeof(float);
    CHECK(drizzle.temporary_bytes == 4 * frame);
    CHECK(first.peak_bytes >= drizzle.temporary_bytes);
    CHECK(room_needed(first) == first.peak_bytes);
    require_done(first, run(first));

    arrangement.run.existing = starbench::ExistingResults::skip;
    SECTION("With the record: nothing is written again") {
        const Plan plan = plan_of(arrangement);
        CHECK(plan.peak_bytes == first.peak_bytes);
        CHECK(room_needed(plan) == 0);
        // Replace writes all again.
        arrangement.run.existing = starbench::ExistingResults::replace;
        CHECK(room_needed(plan_of(arrangement)) == first.peak_bytes);
    }
    SECTION("Without the record: nothing is taken, and the run is refused") {
        fs::remove(starbench::preprocessing::journal_path(out));
        const Plan plan = plan_of(arrangement);
        CHECK(room_needed(plan) == plan.peak_bytes);
        CHECK(count_form(starbench::preprocessing::system_findings(plan), unrecorded_form) == 1);
    }
}

TEST_CASE("A run of preprocessing passes on the weights' overshoot, the criterion of the "
          "normalisation's reference and the circular drizzle at scale 4",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_p7_settings");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    const fs::path out = folder / "out";
    Arrangement arrangement = arrangement_of(folder / "frames", out);
    arrangement.settings.of(ProcessId::frame_review).on = false;
    arrangement.settings.of(ProcessId::drizzle_integration).on = true;
    auto& integration = arrangement.settings.of(ProcessId::integration).all;
    integration.set_from_text("weight_overshoot", "leave_out");
    integration.set_from_text("weight_overshoot_limit", "4");
    arrangement.settings.of(ProcessId::local_normalisation)
        .all.set_from_text("reference_criterion", "stars");
    auto& drizzle = arrangement.settings.of(ProcessId::drizzle_integration).all;
    drizzle.set_from_text("kernel", "circular");
    drizzle.set_from_text("scale", "4");
    drizzle.set_from_text("weight_overshoot", "median");
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    CHECK_THAT(report_of(plan, report, StepKind::local_normalisation, "· L").summary,
               ContainsSubstring("frames with the most stars"));
    // The HISTORY entries as written, a long one over several cards.
    const auto history_has = [](const Image& image, const std::string& text) {
        std::string history;
        for (const auto& keyword : image.metadata().keywords) {
            if (keyword.name == "HISTORY") {
                history += keyword.comment;
            }
        }
        return history.find(text) != std::string::npos;
    };
    const Image stack = starbench::load_image(out / "stacks" / "M_31_L.fits");
    CHECK(history_has(stack, "weights above 4 times the upper quartile left out"));
    const Image drizzled = starbench::load_image(out / "drizzled" / "M_31_L_drizzle.fits");
    CHECK(drizzled.width() == 4 * starbench::test::nights_width);
    CHECK(history_has(drizzled, "circular drizzle of 4 frames, scale 4"));
    CHECK(history_has(drizzled, "weights above 10 times the upper quartile made the median"));
}

TEST_CASE("A run of preprocessing reports the warnings of the local normalisation of each light",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_light_warnings");
    starbench::test::write_synthetic_nights(folder / "frames", small_nights({"L"}, 4));
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::frame_review).on = false;
    // More stars asked for than a light has: each gets the scale 1, which its warning says.
    auto& normalisation = arrangement.settings.of(ProcessId::local_normalisation).all;
    normalisation.set_from_text("least_stars", "1000");
    normalisation.set_from_text("unmeasured_scale", "offsets_only");
    const Plan plan = plan_of(arrangement);
    const RunReport report = run(plan);
    require_done(plan, report);
    const auto& normalised = report_of(plan, report, StepKind::local_normalisation, "· L");
    INFO(::Catch::Detail::stringify(normalised.warnings));
    for (const std::string light : {"M31_L_0_0", "M31_L_0_1", "M31_L_0_2", "M31_L_0_3"}) {
        CHECK(std::count_if(normalised.warnings.begin(), normalised.warnings.end(),
                            [&](const std::string& warning) {
                                return warning.starts_with(light) &&
                                       warning.ends_with("it is normalised with the scale 1 "
                                                         "(offsets only)");
                            }) == 1);
    }
}

TEST_CASE("A run of preprocessing reports the warnings of Debayer with the name of each light",
          "[preprocessing][preprocessing_run]") {
    const fs::path folder = starbench::test::fresh_directory("preprocessing_debayer_warnings");
    SyntheticNights nights = small_nights({""}, 4);
    nights.bayer = "RGGB";
    starbench::test::write_synthetic_nights(folder / "frames", nights);
    // Lights with an astrometric solution, which does not fit the superpixels.
    const auto solution =
        starbench::WorldCoordinates::from_pointing({150.0, 30.0}, starbench::test::nights_width,
                                                   starbench::test::nights_height, 2.0, 0.0, false);
    for (const std::string& name : files_below(folder / "frames" / "lights")) {
        const fs::path light = folder / "frames" / "lights" / name;
        Image image = starbench::load_image(light);
        starbench::write_world_coordinates(image.metadata(), solution);
        starbench::save_image(image, light);
    }
    Arrangement arrangement = arrangement_of(folder / "frames", folder / "out");
    arrangement.settings.of(ProcessId::debayer).all.set_from_text("method", "superpixel");
    const Plan plan = plan_of(arrangement);
    INFO(findings_of(plan));
    const RunReport report = run(plan);
    const auto& debayered = report_of(plan, report, StepKind::debayer, "Debayer");
    INFO(::Catch::Detail::stringify(debayered.warnings));
    CHECK(debayered.frames_done == 4);
    CHECK(debayered.warnings.size() == 4);
    for (const std::string number : {"0", "1", "2", "3"}) {
        CHECK(std::count_if(debayered.warnings.begin(), debayered.warnings.end(),
                            [&](const std::string& warning) {
                                return warning.starts_with("M31_colour_0_" + number) &&
                                       warning.find("the astrometric solution was removed") !=
                                           std::string::npos;
                            }) == 1);
    }
}
