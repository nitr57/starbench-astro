// SPDX-License-Identifier: GPL-3.0-or-later

// Carrying out a plan of preprocessing (preprocessing_plan.h): run_plan runs its steps one after
// the other on the calling thread, each with the engine's function and the threads, memory budget
// and GPU device of the context, as the single commands run (a step that uses a device, the
// masters, the registrations and the integrations, takes its reservation of the device's memory as
// they do). The results are the same, bit for bit, with any number of threads and on the CPU and
// the GPU.
//
// A step runs when the steps it needs succeeded (a calibration or registration that failed for
// some lights succeeded for the others); otherwise it is not run, with the reason. Each step works
// on the files the steps before it wrote in this run: a registration takes the lights its
// calibration wrote, an integration those its registration wrote and its Frame Review kept.
// Every file is written under a temporary name and renamed when complete. The engine's temporary
// files (frames decoded for reading by rows, drizzle's first pass) go into a folder the run makes
// for itself in the output folder, .starbench-temporary-<a random number>, which no other run
// shares; after each step the files of its remove_after and what is in that folder are removed,
// and the folder itself at the end. Nothing else in the output folder is removed but files of the
// plan.
//
// Cancelling (the context's cancel flag) stops the running step as soon as the engine can; the
// files that step wrote are removed, as are the intermediate files of the run, so that only the
// complete results of the steps done stay; the steps left are reported as cancelled. At the end
// the logs are written into logs/ of the output folder: report.txt, report.json, run.log and
// arrangement.json (the arrangement as run), and the run's journal, journal.json
// (preprocessing_journal.h), which is written as well when each step starts and ends.
//
// Existing results under Skip, where the output folder holds a journal that is trusted: the
// journal decides (preprocessing_journal.h); a step whose frames and settings are unchanged is
// taken from the earlier run (StepReport::earlier), the others are made again. A run cancelled,
// failed or stopped is thus resumed by running it again.
//
// Existing results under Skip without a trusted journal (none, damaged, of another version, or
// listing files the plan may not touch): no result is taken. Where results of the plan are in
// the output folder, run_plan refuses the run before it reads or removes anything
// (ReusePlan::unrecorded; system_findings says so as a problem): choose Replace, or another output
// folder. Where there are none, every step is made.
//
// Plate Solve solves against the star catalogue passed to run_plan; without one its steps are
// not run.
//
// The review before integrating (Frame Review's "Review before integrating", Step::review): with
// RunStop::continue_review, which only the Preprocessing window passes, a run stops for the review
// of each stack whose review is on and not accepted yet (JournalRun::accepted), and whose steps
// after its measures (local normalisation, integration, drizzle integration, and what needs them:
// colour images, plate solving) are to be made rather than taken. Every other step runs; those wait
// (StepState::waiting) and nothing of them is made. The run ends in a state of its own:
// RunReport::waiting names the stacks, the journal's latest run is JournalRunState::waiting with
// them, the logs say so, the lock is freed, and the intermediate files those steps read stay. What
// the review decides goes into the arrangement (Arrangement::left_out) and so into the digests of
// those steps; a run that goes on (Skip, RunStop::continue_review) checks the lights again before
// integrating, as for any run that goes on. The command line, Python and MCP pass RunStop::never:
// their runs never stop.

#pragma once

#include <starbench/preprocessing_plan.h>
#include <starbench/process.h>
#include <starbench/star_catalogue.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace starbench::preprocessing {

enum class StepState {
    waiting,
    running,
    done,
    /// Done, but some frames failed.
    done_with_failures,
    failed,
    /// Not run: a step it needs did not succeed, or nothing was left for it.
    not_run,
    cancelled,
};

[[nodiscard]] std::string_view step_state_identifier(StepState state) noexcept;

/// What a step did.
struct StepReport {
    StepState state = StepState::waiting;
    /// What went in and came out, in a sentence or two.
    std::string summary;
    /// Why the step was not run or failed.
    std::string reason;
    /// Remarks that did not stop the step, and frames that failed, with the reason.
    std::vector<std::string> warnings;
    std::vector<std::string> failures;
    /// A line per frame: its figures or what became of it.
    std::vector<std::string> details;
    /// The files made that can be opened: a master, a stack and its rejection maps.
    std::vector<std::filesystem::path> results;
    /// The choice of a reference step, and the lights a measures step left out.
    std::filesystem::path reference;
    std::vector<std::filesystem::path> left_out;
    /// The results that existed and were taken as they are (Skip).
    std::vector<std::filesystem::path> taken;
    /// For a step taken whole from an earlier run (Skip with a journal): when that run made it, in
    /// UTC ("2026-12-15T21:04:11Z"). Empty for a step this run carried out.
    std::string earlier;
    std::size_t frames_done = 0;
    std::size_t frames_failed = 0;
    double seconds = 0.0;
};

/// Hears what a run does; every call comes from the thread that runs the plan.
/// How much a line of the run's log matters to who reads it.
enum class NoteLevel { information, warning, error };

class RunObserver {
  public:
    virtual ~RunObserver() = default;

    virtual void step_started(std::size_t step);
    /// The share of the step done, from 0 to 1.
    virtual void progress(std::size_t step, double fraction);
    virtual void step_finished(std::size_t step, const StepReport& report);
    /// A line of the run's log: a step started or ended (a warning where some of its frames
    /// failed, an error where it failed), or something that needs a look, such as a device that
    /// cannot be used.
    virtual void note(const std::string& line, NoteLevel level);
};

/// What a run did: a report per step of the plan.
struct RunReport {
    std::vector<StepReport> steps;
    bool cancelled = false;
    /// A run that stopped for the review before integrating (RunStop): the keys of
    /// the stacks it waits for, in the order of the plan; empty otherwise.
    std::vector<std::string> waiting;
    /// How long the run took, in seconds: its own time, without that of the earlier runs whose
    /// steps it took.
    double seconds = 0.0;
    /// Failure to persist the terminal state. Completed steps keep their actual outcome.
    std::string record_error;
    /// The lines of the run's log (logs/run.log).
    std::vector<std::string> log;
};

/// Whether a run stops for the review before integrating.
enum class RunStop {
    /// It goes on to the end: the command line, Python, and MCP.
    never,
    /// It stops at every stack whose Frame Review says so (Step::review), also where the review
    /// was accepted; no program passes it, the tests do.
    for_review,
    /// It stops at every such stack but those whose review the journal has as accepted: the
    /// Preprocessing window, for a new run and for one that goes on.
    continue_review,
};

/// Runs a plan whose findings hold no problem (throws ProcessError otherwise). The context's
/// cancel flag, threads and GPU device hold for every step; progress goes to the observer, not to
/// the context. The catalogue serves the steps of Plate Solve; it is used from the calling
/// thread and those of the context. stop says whether it stops for the review before
/// integrating.
[[nodiscard]] RunReport run_plan(const Plan& plan, const ExecutionContext& context = {},
                                 RunObserver* observer = nullptr,
                                 const StarCatalogue* catalogue = nullptr,
                                 RunStop stop = RunStop::never);

} // namespace starbench::preprocessing
