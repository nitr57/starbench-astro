// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_run.h>

#include "io/binary_file.h"
#include "io/format.h"
#include "preprocessing_journal_detail.h"
#include "preprocessing_json.h"

#include <starbench/channels.h>
#include <starbench/defects.h>
#include <starbench/image_io.h>
#include <starbench/lrgb_combine.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/registration_record.h>
#include <starbench/star_field.h>
#include <starbench/star_measurement.h>
#include <starbench/version.h>
#include <starbench/world_coordinates.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <utility>

namespace starbench::preprocessing {

void RunObserver::step_started(std::size_t /*step*/) {}
void RunObserver::progress(std::size_t /*step*/, double /*fraction*/) {}
void RunObserver::step_finished(std::size_t /*step*/, const StepReport& /*report*/) {}
void RunObserver::note(const std::string& /*line*/, NoteLevel /*level*/) {}

std::string_view step_state_identifier(StepState state) noexcept {
    switch (state) {
    case StepState::waiting:
        return "waiting";
    case StepState::running:
        return "running";
    case StepState::done:
        return "done";
    case StepState::done_with_failures:
        return "done_with_failures";
    case StepState::failed:
        return "failed";
    case StepState::not_run:
        return "not_run";
    case StepState::cancelled:
        break;
    }
    return "cancelled";
}

namespace {

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string name_of(const std::filesystem::path& path) { return path_text(path.filename()); }

std::string fixed(double value, int places) {
    if (!std::isfinite(value)) {
        return "?";
    }
    std::array<char, 64> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%.*f", places, value);
    return buffer.data();
}

std::string general(double value) {
    if (!std::isfinite(value)) {
        return "?";
    }
    std::array<char, 64> buffer{};
    std::snprintf(buffer.data(), buffer.size(), "%.4g", value);
    return buffer.data();
}

std::string values_text(const std::vector<double>& values) {
    std::string text;
    for (const double value : values) {
        text += (text.empty() ? "" : ", ") + general(value);
    }
    return text;
}

/// The sentence of a step's summary with the gain and read noise that sensor noise clipping used
/// (the options of the report of an integration); empty with another rejection.
std::string sensor_model_text(const IntegrationOptions& options) {
    if (options.rejection != IntegrationRejection::sensor_noise_clipping) {
        return {};
    }
    return " Sensor noise model: gain " + general(options.sensor_gain) + " e-/DN" +
           (options.sensor_gain_from_header ? " from the header (EGAIN)" : "") + ", read noise " +
           general(options.sensor_read_noise) + " e-.";
}

std::filesystem::path normal(const std::filesystem::path& path) { return path.lexically_normal(); }

/// What the registration measured of a registered light, for its Frame Review.
using Measured = FrameMeasures;

/// What the steps of a run hand on to the steps after them.
struct RunState {
    /// The files this run wrote, lexically normal.
    std::set<std::filesystem::path> written;
    /// The files the steps after can take: those written, those taken from an earlier run (Skip)
    /// and the lights that go on as they are.
    std::set<std::filesystem::path> available;
    /// The reference of each target, by its key.
    std::map<std::string, std::filesystem::path> references;
    /// The measures of each registered light, by its file.
    std::map<std::filesystem::path, Measured> measures;
    /// The registered lights each stack's Frame Review kept, by the stack's key.
    std::map<std::string, std::vector<std::filesystem::path>> kept;
    /// The current review's additional measurements for journal replay.
    std::map<std::filesystem::path, JournalMeasures> review_rows;
    /// The registration record of each target, gathered over its groups.
    std::map<std::string, RegistrationRecord> records;
    /// References that a removal left for the last registration of their target.
    std::set<std::filesystem::path> deferred;
    /// The registered lights each stack's integration included, by the stack's key.
    std::map<std::string, std::vector<std::filesystem::path>> integrated;
    /// The registered lights whose local normalisation data are of this run (written, or taken
    /// with the step), by the stack's key: the data of a light whose normalisation failed are
    /// those of an earlier run and are not used.
    std::map<std::string, std::set<std::filesystem::path>> normalised;
};

StepState state_of(std::size_t done, std::size_t all) {
    if (done == 0) {
        return StepState::failed;
    }
    return done == all ? StepState::done : StepState::done_with_failures;
}

/// The inputs of a step that this run wrote or took.
std::vector<std::filesystem::path> present(const Step& step, const RunState& state) {
    std::vector<std::filesystem::path> files;
    for (const std::filesystem::path& input : step.inputs) {
        if (state.available.count(normal(input)) > 0) {
            files.push_back(input);
        }
    }
    return files;
}

void exists_already(const std::filesystem::path& output, StepReport& report) {
    report.state = StepState::failed;
    report.reason = path_text(output) +
                    " exists already; choose Replace for existing results to make it again.";
}

bool there(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::exists(file, error);
}

/// Throws ProcessCancelled where the context's cancel flag is set.
void check_cancel(const ExecutionContext& context) {
    if (context.cancel != nullptr && context.cancel->load()) {
        throw ProcessCancelled();
    }
}

/// Tells the start of a step and stops it where the run is cancelled.
void begin(const ExecutionContext& context) {
    if (context.progress) {
        context.progress(0.0);
    }
    check_cancel(context);
}

class Runner {
  public:
    Runner(const Plan& plan, const ExecutionContext& context, RunObserver* observer,
           const StarCatalogue* catalogue, RunStop stop)
        : plan_(plan), context_(context), observer_(observer), catalogue_(catalogue), stop_(stop) {
        // The last registration of each target, after which its reference may go.
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            if (plan_.steps[i].kind == StepKind::registration) {
                last_registration_[plan_.steps[i].target] = i;
            }
        }
        reuse_ = plan_reuse(plan_, catalogue_, stop_);
        sources_ = detail::plan_sources(plan_);
        if (catalogue_ != nullptr) {
            catalogue_identity_ = catalogue_->identity();
        }
        // The journal this run writes: that of the earlier runs where it is trusted.
        if (reuse_.trust == JournalTrust::trusted) {
            journal_ = reuse_.journal;
        }
        pending_log_ = std::exchange(journal_.publishing, {});
        journal_.program_version = std::string(version());
    }

    RunReport run() {
        // Skip takes results only through a trusted journal: without one, results of the plan
        // that are there refuse the run before it reads or removes anything.
        if (!reuse_.unrecorded.empty()) {
            throw ProcessError(message_text(
                detail::unrecorded_results_form,
                {std::to_string(reuse_.unrecorded.size()), path_text(reuse_.unrecorded.front())}));
        }
        const auto run_start = std::chrono::steady_clock::now();
        RunReport result;
        result.steps.resize(plan_.steps.size());
        const std::set<std::size_t> for_review = steps_for_review();
        std::filesystem::path logs = plan_.output_folder / "logs";
        std::error_code error;
        std::filesystem::create_directories(plan_.output_folder, error);
        // The engine's temporary files (decoded frames, drizzle's first pass) go into a folder of
        // this run's own; without one, into the system's temporary folder.
        if (!plan_.output_folder.empty()) {
            temporary_ = detail::create_own_folder(plan_.output_folder, ".starbench-temporary-")
                             .value_or(std::filesystem::path());
        }
        // The lights that go on as they are (Calibration off) are there from the start: every
        // input that no step makes.
        std::set<std::filesystem::path> made;
        for (const Step& step : plan_.steps) {
            for (const std::filesystem::path& output : step.outputs) {
                made.insert(normal(output));
            }
        }
        for (const Step& step : plan_.steps) {
            for (const std::filesystem::path& input : step.inputs) {
                if (made.count(normal(input)) == 0 && there(input)) {
                    state_.available.insert(normal(input));
                }
            }
        }
        log_reuse();
        // What this start decides, which a run that goes on after a stop decides alike; a run
        // that goes on keeps what its start decided.
        if (!reuse_.by_journal()) {
            journal_.found = found_at_start();
            // The publications remain ours, but a fresh start ends every inherited attempt.
            for (auto& [key, entry] : journal_.steps) {
                if (entry.state == StepState::running) {
                    entry.state = StepState::cancelled;
                }
            }
        }
        // The run, with the arrangement that started it, before its first step.
        JournalRun latest;
        latest.identity = detail::own_name("");
        latest.started = detail::utc_time_now();
        latest.arrangement = arrangement_json(plan_.arrangement);
        latest.stops_for_review = stop_ != RunStop::never;
        latest.reviewed = stop_ == RunStop::continue_review && reuse_.by_journal() &&
                          journal_.run && continues_review(*journal_.run, plan_.arrangement);
        if (latest.reviewed) {
            const auto& previous = *journal_.run;
            if (previous.state != JournalRunState::unfinished) {
                latest.accepted = previous.accepted;
            }
            for (auto i : reuse_.reviewable) {
                const auto& key = plan_.steps[i].scope.key;
                if (std::find(previous.waiting.begin(), previous.waiting.end(), key) !=
                    previous.waiting.end()) {
                    latest.accepted.insert(review_identity(i, journal_));
                }
            }
        }
        journal_.run = std::move(latest);
        write_journal();
        bool cancelled = false;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const Step& step = plan_.steps[i];
            StepReport& report = result.steps[i];
            if (cancelled || (context_.cancel && context_.cancel->load())) {
                cancelled = true;
                report.state = StepState::cancelled;
                continue;
            }
            // Only what the step cannot do without: a group of the target that failed to register
            // keeps no other from registering, nor a failed alternative stack the colour image.
            const auto failed_need =
                std::find_if(step.needs.begin(), step.needs.end(), [&](std::size_t need) {
                    const StepState state = result.steps[need].state;
                    return state != StepState::done && state != StepState::done_with_failures &&
                           state != StepState::waiting;
                });
            if (failed_need != step.needs.end()) {
                report.state = StepState::not_run;
                report.reason = "Not run: " + plan_.steps[*failed_need].title + " did not succeed.";
                log(step.title + ": " + report.reason, NoteLevel::warning);
                if (observer_ != nullptr) {
                    observer_->step_finished(i, report);
                }
                continue;
            }
            // The review before integrating: the steps after the measures of a stack to review
            // wait, and so does every step that reads from one that waits, by choice or not.
            const auto& needs = sources_[i];
            const auto waiting_need =
                std::find_if(needs.begin(), needs.end(), [&](std::size_t need) {
                    return result.steps[need].state == StepState::waiting;
                });
            const bool review = for_review.contains(i) && !accepted(step.scope.key);
            if (review || waiting_need != needs.end()) {
                report.state = StepState::waiting;
                report.reason = review ? "Waits for the review of " + step.target_name + "."
                                       : "Waits for " + plan_.steps[*waiting_need].title +
                                             ", which waits for the review.";
                if (step.scope.kind == ScopeKind::stack &&
                    std::find(result.waiting.begin(), result.waiting.end(), step.scope.key) ==
                        result.waiting.end() &&
                    review) {
                    result.waiting.push_back(step.scope.key);
                }
                if (observer_ != nullptr) {
                    observer_->step_finished(i, report);
                }
                continue;
            }
            if (reuse_.steps[i] == StepReuse::take ||
                reuse_.steps[i] == StepReuse::take_without_files) {
                take_from_journal(i, report);
                finish_step(i, report);
                continue;
            }
            report.state = StepState::running;
            if (observer_ != nullptr) {
                observer_->step_started(i);
            }
            log(step.title + ": started");
            step_files_.clear();
            record_part_.reset();
            current_ = i;
            finished_.clear();
            if (reuse_.steps[i] == StepReuse::complete && i < reuse_.finished.size()) {
                finished_.insert(reuse_.finished[i].begin(), reuse_.finished[i].end());
            }
            // The files of earlier attempts go, and the journal says the step runs.
            const bool clear = prepare(i, report);
            // The outputs there before the step, with the registration record, which a
            // cancellation leaves.
            std::set<std::filesystem::path> before;
            for (const std::filesystem::path& output : step.outputs) {
                if (std::filesystem::exists(output, error)) {
                    before.insert(normal(output));
                }
            }
            if (!step.record.empty() && std::filesystem::exists(step.record, error)) {
                before.insert(normal(step.record));
            }
            const auto start = std::chrono::steady_clock::now();
            ExecutionContext inner = context_;
            inner.progress = [this, i](double fraction) {
                if (observer_ != nullptr) {
                    observer_->progress(i, std::clamp(fraction, 0.0, 1.0));
                }
            };
            try {
                if (clear) {
                    for (const auto& input : step.inputs) {
                        if (state_.written.contains(normal(input))) {
                            require_published(input);
                        }
                    }
                    run_step(with_temporary(step), inner, report);
                }
            } catch (const ProcessCancelled&) {
                report.state = StepState::cancelled;
                report.reason = "Cancelled.";
                cancelled = true;
            } catch (const std::exception& failure) {
                report.state = StepState::failed;
                report.reason = failure.what();
            }
            // Workers have joined. Only completed renames count, also for cancellation cleanup.
            if (publication_log_.is_open()) {
                pending_log_ = journal_.publishing;
                try {
                    publication_log_.close();
                } catch (const std::system_error& failure) {
                    report.state = StepState::failed;
                    report.reason = failure.what();
                }
            }
            detail::confirm_publications(journal_, pending_files_);
            for (const auto& [file, stamp] : pending_files_) {
                directories_.insert(file.parent_path());
            }
            pending_files_.clear();
            if (!cancelled && context_.cancel != nullptr && context_.cancel->load() &&
                report.state != StepState::cancelled) {
                // Cancelled as the step ended: it stays done, the steps left are cancelled.
                cancelled = true;
            }
            if (report.state == StepState::cancelled) {
                // The files the step wrote: they are no complete result of it.
                for (const std::filesystem::path& output : step.outputs) {
                    if (before.count(normal(output)) == 0 &&
                        detail::published_file(journal_, detail::journal_normal(output))) {
                        std::filesystem::remove(output, error);
                        state_.written.erase(normal(output));
                    }
                }
                if (!step.record.empty() && before.count(normal(step.record)) == 0 &&
                    detail::published_file(journal_, detail::journal_normal(step.record))) {
                    std::filesystem::remove(step.record, error);
                }
            }
            report.seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            seam(detail::RunPoint::ended, i);
            journal_finished(i, report);
            seam(detail::RunPoint::recorded, i);
            finish_step(i, report);
        }
        // The intermediate files of the steps that did not run, and the references kept for
        // them.
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const StepState state = result.steps[i].state;
            if (state == StepState::not_run || state == StepState::cancelled) {
                remove_files(plan_.steps[i].remove_after);
            }
        }
        if (cancelled) {
            // Only the complete results of the steps done stay: no intermediate file.
            for (const Step& step : plan_.steps) {
                remove_files(step.remove_after);
            }
            std::vector<std::string> targets;
            for (const auto& [target, reference] : state_.references) {
                targets.push_back(target);
            }
            for (const std::string& target : targets) {
                release_reference(target);
            }
        }
        for (const std::filesystem::path& reference : state_.deferred) {
            remove_published(reference);
        }
        remove_empty_folders();
        if (!temporary_.empty()) {
            std::filesystem::remove_all(temporary_, error);
        }
        result.cancelled = cancelled;
        if (cancelled) {
            // A run cancelled waits for nothing: what waited is cancelled as well.
            result.waiting.clear();
            for (StepReport& report : result.steps) {
                if (report.state == StepState::waiting) {
                    report.state = StepState::cancelled;
                    report.reason = "Cancelled.";
                }
            }
        }
        result.seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - run_start).count();
        if (journal_.run) {
            journal_.run->ended = detail::utc_time_now();
            journal_.run->seconds = result.seconds;
            journal_.run->waiting = result.waiting;
            const bool all_done =
                std::all_of(result.steps.begin(), result.steps.end(),
                            [](const StepReport& step) { return step.state == StepState::done; });
            journal_.run->state = cancelled                 ? JournalRunState::cancelled
                                  : !result.waiting.empty() ? JournalRunState::waiting
                                  : all_done                ? JournalRunState::done
                                                            : JournalRunState::unfinished;
            // Every step ended done: what the start decided holds in the steps' entries.
            if (journal_.run->state == JournalRunState::done) {
                journal_.found = JournalFound{};
            }
        }
        if (!write_journal()) {
            result.record_error = journal_failure_;
            result.waiting.clear();
            for (auto& step : result.steps) {
                if (step.state == StepState::waiting) {
                    step.state = StepState::not_run;
                    step.reason = "The review stop could not be saved.";
                }
            }
        } else if (!result.waiting.empty()) {
            log("Waiting for the review of " + std::to_string(result.waiting.size()) +
                " stack(s) after " + run_time_text(result.seconds) +
                ": look through their lights in Frame Review, then continue the run.");
        }
        result.log = log_;
        write_logs(logs, result);
        return result;
    }

  private:
    // A retry can deliver more lights even with unchanged inputs and settings.
    std::string review_identity(std::size_t i, const Journal& journal) const {
        const auto& digest = reuse_.digests[i];
        const auto& entry = journal.steps.at(digest.key);
        std::set<std::filesystem::path> lights(entry.kept.begin(), entry.kept.end());
        lights.insert(entry.left_out.begin(), entry.left_out.end());
        std::string id = digest.digest;
        for (const auto& file : plan_.steps[i].inputs) {
            id += lights.contains(detail::journal_normal(file)) ? '1' : '0';
        }
        return id;
    }

    bool accepted(const std::string& key) const {
        if (!journal_.run->reviewed) {
            return false;
        }
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const auto& step = plan_.steps[i];
            if (step.kind == StepKind::measures && step.scope.key == key) {
                return journal_.run->accepted.contains(review_identity(i, journal_));
            }
        }
        return false;
    }

    /// Unless RunStop::never, the steps after the measures of each stack whose review is on
    /// (its local normalisation, integration and drizzle integration), where any of them is to
    /// be made rather than taken: they wait for the review; with RunStop::continue_review only
    /// where it was not accepted yet.
    std::set<std::size_t> steps_for_review() const {
        std::set<std::size_t> waiting;
        if (stop_ == RunStop::never) {
            return waiting;
        }
        for (const Step& measures : plan_.steps) {
            if (measures.kind != StepKind::measures || !measures.review) {
                continue;
            }
            std::vector<std::size_t> after;
            bool to_make = false;
            for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
                const Step& step = plan_.steps[i];
                if (step.scope.kind != ScopeKind::stack || step.scope.key != measures.scope.key ||
                    (step.kind != StepKind::local_normalisation &&
                     step.kind != StepKind::integration && step.kind != StepKind::drizzle)) {
                    continue;
                }
                after.push_back(i);
                const StepReuse reuse = reuse_.steps[i];
                to_make =
                    to_make || (reuse != StepReuse::take && reuse != StepReuse::take_without_files);
            }
            if (to_make) {
                waiting.insert(after.begin(), after.end());
            }
        }
        return waiting;
    }

    void log(const std::string& line, NoteLevel level = NoteLevel::information) {
        log_.push_back(line);
        if (observer_ != nullptr) {
            observer_->note(line, level);
        }
    }

    /// After a step, run or taken: its intermediate files that are no longer needed go, the log
    /// and the observer hear of it.
    void finish_step(std::size_t i, const StepReport& report) {
        const Step& step = plan_.steps[i];
        std::error_code error;
        remove_files(step.remove_after);
        if (step.kind == StepKind::registration) {
            if (const auto last = last_registration_.find(step.target);
                last != last_registration_.end() && last->second == i) {
                release_reference(step.target);
            }
        }
        empty_temporary();
        log(step.title + ": " + std::string(step_state_identifier(report.state)) +
                (report.summary.empty() ? std::string() : ": " + report.summary) +
                (report.reason.empty() ? std::string() : " " + report.reason),
            report.state == StepState::failed               ? NoteLevel::error
            : report.state == StepState::done_with_failures ? NoteLevel::warning
                                                            : NoteLevel::information);
        if (observer_ != nullptr) {
            observer_->step_finished(i, report);
        }
    }

    /// Removes what is in the run's own temporary folder (create_own_folder): what the engine
    /// left there after a failure.
    void empty_temporary() {
        if (temporary_.empty()) {
            return;
        }
        std::error_code error;
        std::vector<std::filesystem::path> left;
        for (std::filesystem::directory_iterator entry(temporary_, error), end;
             !error && entry != end; entry.increment(error)) {
            left.push_back(entry->path());
        }
        for (const std::filesystem::path& file : left) {
            std::filesystem::remove_all(file, error);
        }
    }

    /// Records each file of the present step before it is renamed into place (BeforePublish).
    /// Once a record failed, the step publishes nothing more.
    BeforePublish publisher() {
        return [this](const auto& temporary, const auto& destination) {
            // Flush independent frame data in parallel before serialising the log append.
            starbench::detail::flush_to_disk(temporary);
            const std::lock_guard lock(publication_mutex_);
            if (publication_failed_) {
                throw ProcessError("The publication log cannot be written.");
            }
            try {
                const auto& entry = journal_.steps.at(reuse_.digests[current_].key);
                detail::record_publication(publication_log_, pending_files_, entry,
                                           plan_.output_folder, temporary, destination);
            } catch (...) {
                publication_failed_ = true;
                throw;
            }
        };
    }

    void save_complete(const Image& image, const std::filesystem::path& file, FileFormat format) {
        SaveOptions save;
        save.format = format;
        save.replace_existing = plan_.arrangement.run.existing == ExistingResults::replace ||
                                plan_.steps[current_].kind == StepKind::plate_solve;
        starbench::detail::save_frame(publisher(), image, file, save);
    }

    /// The step with the run's own temporary folder and publisher in the options of the engine
    /// that take them.
    Step with_temporary(const Step& step) {
        Step local = step;
        local.calibration_output.before_publish = publisher();
        local.debayer_output.before_publish = publisher();
        local.cosmetic_output.before_publish = publisher();
        local.registration_output.before_publish = publisher();
        local.normalisation.before_publish = publisher();
        local.combination.temporary_directory = temporary_;
        local.integration.temporary_directory = temporary_;
        local.normalisation.temporary_directory = temporary_;
        local.drizzle.integration.temporary_directory = temporary_;
        return local;
    }

    /// Says in the log what the run does with the results of earlier runs.
    void log_reuse() {
        if (!reuse_.skip) {
            return;
        }
        const std::string journal = path_text(journal_path(plan_.output_folder));
        switch (reuse_.trust) {
        case JournalTrust::absent:
            log("No record of an earlier run: every step is made.");
            return;
        case JournalTrust::trusted:
            log("The record of the earlier run, " + journal + ": " +
                std::to_string(reuse_.taken()) + " of " + std::to_string(plan_.steps.size()) +
                " steps are taken from it.");
            return;
        case JournalTrust::other_version:
        case JournalTrust::damaged:
            break;
        }
        log("The record of the earlier run, " + journal + ", is not trusted, as " + reuse_.reason +
                ": every step is made again.",
            NoteLevel::warning);
    }

    void written(const std::filesystem::path& file) {
        state_.written.insert(normal(file));
        state_.available.insert(normal(file));
        folders_.insert(normal(file.parent_path()));
        step_files_.push_back(file);
        seam(detail::RunPoint::published, current_);
    }

    /// The test's seam at a point of the run (detail::run_seam).
    static void seam(detail::RunPoint point, std::size_t step) {
        if (detail::run_seam) {
            detail::run_seam(point, step);
        }
    }

    void require_published(const std::filesystem::path& file) const {
        if (!detail::published_file(journal_, detail::journal_normal(file))) {
            throw ProcessError("The recorded result has changed or is missing: " + path_text(file));
        }
    }

    /// Takes a result of the running step that the journal says it made under its present
    /// digest (StepReuse::complete): the run's own, an intermediate one goes when the steps after
    /// it are done, as it would have.
    void take(const std::filesystem::path& file, StepReport& report) {
        require_published(file);
        state_.available.insert(normal(file));
        state_.written.insert(normal(file));
        folders_.insert(normal(file.parent_path()));
        report.taken.push_back(file);
        step_files_.push_back(file);
    }

    // --- The journal ---------------------------------------------------------------------------

    /// A step taken from an earlier run: its report and what the steps after it need of it, from
    /// the journal.
    void take_from_journal(std::size_t i, StepReport& report) {
        const Step& step = plan_.steps[i];
        const JournalStep& entry = journal_.steps.at(reuse_.digests[i].key);
        // A missing intermediate stays missing for this decision, even if something
        // now occupies its path. Recheck all the other outputs before adopting any of them.
        const auto& verified = reuse_.finished[i];
        try {
            for (const auto& output : verified) {
                require_published(output);
            }
        } catch (const ProcessError& error) {
            report.state = StepState::failed;
            report.reason = error.what();
            return;
        }
        report.state = entry.state;
        report.earlier = entry.time;
        report.summary = entry.summary;
        report.frames_done = entry.frames_done;
        report.frames_failed = entry.frames_failed;
        report.taken = verified;
        for (const auto& result : entry.results) {
            if (std::find(verified.begin(), verified.end(), result) != verified.end()) {
                report.results.push_back(result);
            }
        }
        report.reference = entry.reference;
        report.left_out = entry.left_out;
        if (reuse_.steps[i] == StepReuse::take_without_files) {
            report.details.push_back("Its intermediate files were removed after the earlier run; "
                                     "no step of this run needs them.");
        }
        for (const std::filesystem::path& file : report.taken) {
            // Files of the run: an intermediate one goes when the steps after it are done.
            state_.available.insert(normal(file));
            state_.written.insert(normal(file));
            folders_.insert(normal(file.parent_path()));
        }
        switch (step.kind) {
        case StepKind::reference:
            state_.references[step.target] = entry.reference;
            break;
        case StepKind::registration: {
            for (const auto& [file, measured] : entry.measures) {
                Measured measures;
                measures.stars = measured.stars;
                if (const auto count = reuse_.fitted_stars.find(file);
                    count != reuse_.fitted_stars.end()) {
                    measures.stars = static_cast<double>(count->second);
                }
                measures.fwhm = measured.fwhm;
                measures.eccentricity = measured.eccentricity;
                measures.background = measured.background;
                measures.noise = measured.noise;
                state_.measures[normal(file)] = measures;
            }
            if (!entry.record.empty()) {
                const RegistrationRecord part = parse_registration_record(entry.record);
                if (std::ranges::any_of(part.frames, [](const auto& frame) {
                        return frame.status == RegisteredFrame::Status::registered &&
                               !frame.candidates;
                    })) {
                    log("The earlier registration of " + step.title +
                        " lacks candidate counts. The run counts fitted stars in every light "
                        "of each affected stack.");
                }
                RegistrationRecord& record = state_.records[step.target];
                if (record.frames.empty()) {
                    record.reference = part.reference;
                    record.reference_width = part.reference_width;
                    record.reference_height = part.reference_height;
                }
                record.frames.insert(record.frames.end(), part.frames.begin(), part.frames.end());
            }
            break;
        }
        case StepKind::measures:
            state_.kept[step.scope.key] = entry.kept;
            break;
        case StepKind::integration:
            state_.integrated[step.scope.key] = entry.integrated;
            break;
        case StepKind::local_normalisation: {
            std::set<std::filesystem::path>& normalised = state_.normalised[step.scope.key];
            for (const std::filesystem::path& input : step.inputs) {
                const std::filesystem::path data =
                    local_normalisation_path(input, step.normalisation.output_directory);
                if (std::any_of(report.taken.begin(), report.taken.end(),
                                [&](const std::filesystem::path& file) {
                                    return normal(file) == normal(data);
                                })) {
                    normalised.insert(normal(input));
                }
            }
            break;
        }
        default:
            break;
        }
        log(step.title + ": taken from the run of " + entry.time);
    }

    /// What a start that does not go on from a trusted journal decides (JournalFound): it makes
    /// every step, and under Replace it replaces the results it finds in their way.
    JournalFound found_at_start() const {
        JournalFound found;
        if (plan_.output_folder.empty()) {
            return found;
        }
        const bool replaces = plan_.arrangement.run.existing == ExistingResults::replace;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const Step& step = plan_.steps[i];
            const StepDigest& digest = reuse_.digests[i];
            found.make.insert(digest.key);
            if (step.kind == StepKind::plate_solve || !replaces) {
                continue;
            }
            for (const std::filesystem::path& made : detail::made_files(step)) {
                const std::filesystem::path file = detail::journal_normal(made);
                if (is_input(step, file)) {
                    continue;
                }
                std::optional<JournalFile> stamp = detail::file_stamp(file);
                if (!stamp) {
                    continue;
                }
                stamp->step = digest.key;
                stamp->digest = digest.digest;
                found.replaced[file] = std::move(*stamp);
            }
        }
        // A file an earlier start replaces stays the run's own where this plan does not make it.
        for (const auto& [file, stamp] : journal_.found.replaced) {
            if (detail::file_stamp(file)) {
                found.replaced.emplace(file, stamp);
            }
        }
        return found;
    }

    static bool is_input(const Step& step, const std::filesystem::path& file) {
        return std::any_of(step.inputs.begin(), step.inputs.end(),
                           [&](const std::filesystem::path& each) {
                               return detail::journal_normal(each) == file;
                           });
    }

    /// Before a step runs, in the order of writing of preprocessing_journal.h: under Skip the
    /// files it makes that are in its way and that the journal knows go (those of earlier
    /// attempts and other digests), but those a step to complete made under its present digest;
    /// under Replace those there are replaced; then the journal says it runs, with the files it
    /// may write that are not there (writing) and those there that it may replace (replacing).
    /// Only files the step makes are removed. A result in its way that the journal does not know
    /// stops the step under Skip (a problem of the checks as well); what is no file (a folder)
    /// is left to the writer. Where the journal cannot be written, the step stops before it
    /// writes anything. True where the step can run.
    bool prepare(std::size_t i, StepReport& report) {
        const Step& step = plan_.steps[i];
        const ExistingResults existing = plan_.arrangement.run.existing;
        std::vector<std::filesystem::path> writing;
        std::vector<std::filesystem::path> replacing;
        bool clear = true;
        if (step.kind != StepKind::plate_solve && !plan_.output_folder.empty()) {
            std::set<std::filesystem::path> seen;
            std::error_code error;
            for (const std::filesystem::path& made : detail::made_files(step)) {
                const std::filesystem::path file = detail::journal_normal(made);
                if (!seen.insert(file).second || is_input(step, file)) {
                    continue;
                }
                // A file to take that went or changed since the record was read is made again.
                if (finished_.count(file) > 0 && !detail::published_file(journal_, file)) {
                    finished_.erase(file);
                }
                if (!detail::file_stamp(file)) {
                    if (!there(file)) {
                        writing.push_back(file);
                    }
                    continue;
                }
                if (finished_.count(file) > 0) {
                    continue;
                }
                if (existing == ExistingResults::skip) {
                    if (!detail::journal_knows(journal_, file)) {
                        report.state = StepState::failed;
                        report.reason = path_text(file) +
                                        " exists already, but the record of the earlier run does "
                                        "not know it; choose Replace for existing results to make "
                                        "it again.";
                        clear = false;
                        continue;
                    }
                    std::filesystem::remove(file, error);
                    journal_.files.erase(file);
                    if (!there(file)) {
                        writing.push_back(file);
                    }
                } else if (existing == ExistingResults::replace) {
                    replacing.push_back(file);
                }
            }
            seam(detail::RunPoint::cleared, i);
        }
        if (!journal_started(i, std::move(writing), std::move(replacing))) {
            report.state = StepState::failed;
            report.reason =
                "The record of the run cannot be written, so the step writes nothing: " +
                journal_failure_;
            clear = false;
        }
        seam(detail::RunPoint::started, i);
        return clear;
    }

    /// The generation of each step whose results step i reads, as the journal holds it now.
    std::map<std::string, std::string> source_generations(std::size_t i) const {
        std::map<std::string, std::string> generations;
        for (const std::size_t source : sources_[i]) {
            const std::string& key = reuse_.digests[source].key;
            const auto entry = journal_.steps.find(key);
            generations[key] = entry != journal_.steps.end() ? entry->second.generation : "";
        }
        return generations;
    }

    /// Snapshot the generation before any worker can publish.
    bool journal_started(std::size_t i, std::vector<std::filesystem::path> writing,
                         std::vector<std::filesystem::path> replacing) {
        const StepDigest& digest = reuse_.digests[i];
        JournalStep& entry = journal_.steps[digest.key];
        entry = JournalStep{};
        entry.key = digest.key;
        entry.title = plan_.steps[i].title;
        entry.inputs_digest = digest.inputs;
        entry.settings_digest = digest.settings;
        entry.digest = digest.digest;
        entry.state = StepState::running;
        entry.generation = detail::own_name("");
        journal_.publishing = entry.generation;
        publication_failed_ = false;
        // Transfer verified lights to this execution in the same atomic snapshot.
        for (const auto& file : finished_) {
            if (const auto known = journal_.files.find(file); known != journal_.files.end()) {
                known->second.generation = entry.generation;
            }
        }
        entry.writing = std::move(writing);
        entry.replacing = std::move(replacing);
        entry.sources = source_generations(i);
        return write_journal();
    }

    /// The journal's entry of a step that ended, with the files it wrote and what the steps after
    /// it take from it.
    void journal_finished(std::size_t i, const StepReport& report) {
        const Step& step = plan_.steps[i];
        const StepDigest& digest = reuse_.digests[i];
        JournalStep& entry = journal_.steps[digest.key];
        entry.state = report.state;
        entry.time = detail::utc_time_now();
        journal_.publishing.clear();
        // What the start decided of it is done where it ended done: it made the step and
        // replaced its files.
        if (report.state == StepState::done || report.state == StepState::done_with_failures) {
            journal_.found.make.erase(digest.key);
        }
        if (step.kind == StepKind::plate_solve) {
            entry.catalogue = catalogue_identity_;
        }
        entry.summary = report.summary;
        entry.frames_done = report.frames_done;
        entry.frames_failed = report.frames_failed;
        entry.results = report.results;
        entry.reference = report.reference;
        entry.left_out = report.left_out;
        std::set<std::filesystem::path> seen;
        for (const std::filesystem::path& file : step_files_) {
            const std::filesystem::path known = detail::journal_normal(file);
            if (!seen.insert(known).second) {
                continue;
            }
            const auto stamp = detail::file_stamp(known);
            if (!stamp) {
                continue;
            }
            entry.outputs.push_back(known);
        }
        entry.writing.clear();
        entry.replacing.clear();
        // A file the start found and replaces is replaced once the step wrote or took it, or
        // removed it.
        for (const std::filesystem::path& file : detail::made_files(step)) {
            const std::filesystem::path known = detail::journal_normal(file);
            if (!there(known) || seen.count(known) > 0) {
                journal_.found.replaced.erase(known);
            }
        }
        switch (step.kind) {
        case StepKind::registration:
            for (const std::filesystem::path& output : step.outputs) {
                if (const auto found = state_.measures.find(normal(output));
                    found != state_.measures.end()) {
                    JournalMeasures& measured = entry.measures[detail::journal_normal(output)];
                    measured.stars = found->second.stars;
                    measured.fwhm = found->second.fwhm;
                    measured.eccentricity = found->second.eccentricity;
                    measured.background = found->second.background;
                    measured.noise = found->second.noise;
                }
            }
            if (record_part_) {
                entry.record = registration_record_text(*record_part_);
            }
            break;
        case StepKind::measures:
            if (const auto kept = state_.kept.find(step.scope.key); kept != state_.kept.end()) {
                entry.kept = kept->second;
            }
            entry.measures = state_.review_rows;
            break;
        case StepKind::integration:
            if (const auto included = state_.integrated.find(step.scope.key);
                included != state_.integrated.end()) {
                entry.integrated = included->second;
            }
            break;
        default:
            break;
        }
        write_journal();
    }

    /// Writes the journal, with the files of the runs that are there; false where it cannot be
    /// written (journal_failure_ says why).
    bool write_journal() {
        if (plan_.output_folder.empty()) {
            return true;
        }
        for (auto file = journal_.files.begin(); file != journal_.files.end();) {
            file = there(file->first) ? std::next(file) : journal_.files.erase(file);
        }
        const std::filesystem::path path = journal_path(plan_.output_folder);
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        try {
            // Persist completed renames before replacing the snapshot and retiring its log.
            for (const auto& directory : directories_) {
                detail::sync_directory(directory);
            }
            detail::sync_directory(plan_.output_folder);
            detail::write_complete_file(path, journal_json(journal_, plan_.output_folder));
            directories_.clear();
            if (!pending_log_.empty()) {
                const auto log = detail::publication_log(plan_.output_folder, pending_log_);
                if (std::filesystem::is_regular_file(std::filesystem::symlink_status(log, error)) &&
                    std::filesystem::hard_link_count(log, error) == 1) {
                    std::filesystem::remove(log, error);
                }
                pending_log_.clear();
            }
        } catch (const std::runtime_error& failure) {
            journal_failure_ = failure.what();
            if (!journal_unwritable_) {
                journal_unwritable_ = true;
                log(std::string("The record of the run cannot be written: ") + failure.what(),
                    NoteLevel::warning);
            }
            return false;
        }
        return true;
    }

    /// The inputs of a step of one result per input whose results are to be made. The results
    /// the journal says the step made under its present digest (StepReuse::complete) are taken
    /// (counted in taken), also where their inputs went as intermediate files; with produced,
    /// the other inputs this run does not have are left out.
    std::vector<std::filesystem::path> to_make(const Step& step, StepReport& report, bool produced,
                                               std::size_t& taken) {
        std::vector<std::filesystem::path> inputs;
        taken = 0;
        for (std::size_t i = 0; i < step.inputs.size(); ++i) {
            const std::filesystem::path& input = step.inputs[i];
            const bool result_there = i < step.outputs.size() &&
                                      finished_.count(detail::journal_normal(step.outputs[i])) > 0;
            if (produced && state_.available.count(normal(input)) == 0 && !result_there) {
                continue;
            }
            if (result_there) {
                take(step.outputs[i], report);
                report.details.push_back(name_of(input) + ": took the existing " +
                                         name_of(step.outputs[i]));
                ++taken;
                continue;
            }
            inputs.push_back(input);
        }
        return inputs;
    }

    void remove_published(const std::filesystem::path& file) {
        std::error_code error;
        if (detail::published_file(journal_, detail::journal_normal(file))) {
            std::filesystem::remove(file, error);
        }
    }

    void remove_files(const std::vector<std::filesystem::path>& files) {
        for (const std::filesystem::path& file : files) {
            const auto found = state_.written.find(normal(file));
            if (found == state_.written.end()) {
                continue;
            }
            const bool reference =
                std::any_of(state_.references.begin(), state_.references.end(),
                            [&](const auto& entry) { return normal(entry.second) == *found; });
            if (reference) {
                state_.deferred.insert(*found);
                continue;
            }
            remove_published(*found);
            state_.written.erase(found);
        }
    }

    /// The target's reference is no longer needed: removed if a removal left it.
    void release_reference(const std::string& target) {
        const auto found = state_.references.find(target);
        if (found == state_.references.end()) {
            return;
        }
        const std::filesystem::path reference = normal(found->second);
        state_.references.erase(found);
        if (state_.deferred.erase(reference) > 0) {
            remove_files({reference});
        }
    }

    /// Removes the folders of intermediate files that are empty, up to the output folder.
    void remove_empty_folders() {
        const std::filesystem::path top = normal(plan_.output_folder);
        std::error_code error;
        // The deepest first, so that a parent emptied by its child goes too.
        std::vector<std::filesystem::path> folders(folders_.begin(), folders_.end());
        std::sort(folders.begin(), folders.end(), [](const auto& a, const auto& b) {
            return a.native().size() > b.native().size();
        });
        for (std::filesystem::path folder : folders) {
            while (folder != top && folder.native().size() > top.native().size()) {
                if (!std::filesystem::is_directory(folder, error) ||
                    !std::filesystem::is_empty(folder, error) || error) {
                    break;
                }
                std::filesystem::remove(folder, error);
                folder = folder.parent_path();
            }
        }
    }

    void write_logs(const std::filesystem::path& logs, const RunReport& result) {
        std::error_code error;
        std::filesystem::create_directories(logs, error);
        try {
            detail::write_complete_file(logs / "report.txt", run_report_text(plan_, result));
            detail::write_complete_file(logs / "report.json", run_report_json(plan_, result));
            std::string text;
            for (const std::string& line : result.log) {
                text += line + "\n";
            }
            detail::write_complete_file(logs / "run.log", text);
            detail::write_complete_file(logs / "arrangement.json",
                                        arrangement_json(plan_.arrangement));
        } catch (const std::runtime_error& failure) {
            if (observer_ != nullptr) {
                observer_->note(std::string("The logs cannot be written: ") + failure.what(),
                                NoteLevel::warning);
            }
        }
    }

    void run_step(const Step& step, const ExecutionContext& context, StepReport& report) {
        switch (step.kind) {
        case StepKind::master:
            make_master(step, context, report);
            return;
        case StepKind::calibration:
            calibrate(step, context, report);
            return;
        case StepKind::debayer:
            debayer(step, context, report);
            return;
        case StepKind::reference:
            choose_target_reference(step, context, report);
            return;
        case StepKind::registration:
            register_lights(step, context, report);
            return;
        case StepKind::measures:
            review_lights(step, context, report);
            return;
        case StepKind::integration:
            integrate(step, context, report);
            return;
        case StepKind::line_pattern:
            remove_line_pattern(step, context, report);
            return;
        case StepKind::local_normalisation:
            normalise(step, context, report);
            return;
        case StepKind::drizzle:
            drizzle(step, context, report);
            return;
        case StepKind::colour:
            make_colour_image(step, context, report);
            return;
        case StepKind::plate_solve:
            solve(step, context, report);
            return;
        }
    }

    void make_master(const Step& step, const ExecutionContext& context, StepReport& report) {
        std::error_code error;
        if (!step.replace && std::filesystem::exists(step.output, error)) {
            exists_already(step.output, report);
            return;
        }
        std::filesystem::create_directories(step.output.parent_path(), error);
        const FrameCombination combined = combine_frames(step.inputs, step.combination, context);
        save_complete(combined.image, step.output, step.format);
        written(step.output);
        const FrameCombinationReport& made = combined.report;
        report.state = StepState::done;
        report.results = {step.output};
        report.frames_done = made.frames.size();
        report.summary = "Made " + name_of(step.output) + " from " +
                         std::to_string(made.frames.size()) + " frame(s).";
        if (step.combination.subtract) {
            report.summary += " Subtracted " + name_of(*step.combination.subtract) + ".";
        }
        report.warnings = made.warnings;
        if (!made.device.empty()) {
            report.details.push_back("Combined on " + made.device + ".");
        }
        for (const CombinedFrame& frame : made.frames) {
            report.details.push_back(name_of(frame.path) + ": median " + values_text(frame.median) +
                                     ", noise " + values_text(frame.noise) + ", scale " +
                                     values_text(frame.scale));
        }
    }

    void calibrate(const Step& step, const ExecutionContext& context, StepReport& report) {
        std::error_code error;
        std::size_t taken = 0;
        const std::vector<std::filesystem::path> inputs = to_make(step, report, false, taken);
        if (inputs.empty()) {
            report.frames_done = taken;
            report.state = StepState::done;
            report.summary = "Took the " + std::to_string(taken) +
                             " existing calibrated light(s) in " + path_text(step.output) + ".";
            return;
        }
        std::filesystem::create_directories(step.output, error);
        // The lights of the whole step decide the scale of the dark, not only those still to be
        // made.
        CalibrationOptions options = step.calibration;
        options.scale_lights = step.inputs;
        const CalibrationReport done =
            calibrate_frames(inputs, options, step.calibration_output, context);
        report.frames_done = done.calibrated + taken;
        report.frames_failed = done.frames.size() - done.calibrated;
        report.state = state_of(done.calibrated + taken, done.frames.size() + taken);
        report.summary = "Calibrated " + std::to_string(done.calibrated) + " of " +
                         std::to_string(done.frames.size()) + " light(s) into " +
                         path_text(step.output) + ".";
        if (taken > 0) {
            report.summary += " Took " + std::to_string(taken) + " that existed.";
        }
        if (done.series) {
            report.summary += done.series->judged
                                  ? " Defects that recur: " + std::to_string(done.series->hot) +
                                        " hot and " + std::to_string(done.series->cold) +
                                        " cold pixels."
                                  : " Too few lights to look for defects that recur.";
        }
        report.warnings = done.warnings;
        for (const CalibratedFrame& frame : done.frames) {
            const std::string name = name_of(frame.input);
            if (frame.status == CalibratedFrame::Status::calibrated) {
                written(frame.output);
                const FrameCalibration& calibration = frame.calibration;
                std::string line = name + ": calibrated into " + name_of(frame.output);
                if (std::isfinite(calibration.measured_dark_scale)) {
                    line += "; the dark fits and is not scaled, its factor measures " +
                            fixed(calibration.measured_dark_scale, 3) + " +- " +
                            fixed(calibration.measured_dark_scale_error, 3);
                } else if (calibration.dark_scaling != DarkScaling::none &&
                           std::isfinite(calibration.dark_scale)) {
                    line += "; dark scaled by " + fixed(calibration.dark_scale, 3);
                }
                if (calibration.defects.replaced > 0) {
                    line += "; " + std::to_string(calibration.defects.replaced) +
                            " defective pixels replaced";
                }
                report.details.push_back(line);
                for (const std::string& warning : calibration.warnings) {
                    report.warnings.push_back(name + ": " + warning);
                }
            } else if (frame.status == CalibratedFrame::Status::not_started) {
                report.details.push_back(name + ": not started");
            } else {
                report.failures.push_back(name + ": " + frame.error);
            }
        }
    }

    void debayer(const Step& step, const ExecutionContext& context, StepReport& report) {
        if (present(step, state_).empty() && reuse_.steps[current_] != StepReuse::complete) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was calibrated in this run.";
            return;
        }
        std::size_t taken = 0;
        const std::vector<std::filesystem::path> inputs = to_make(step, report, true, taken);
        if (inputs.empty()) {
            report.frames_done = taken;
            report.state = StepState::done;
            report.summary = "Took the " + std::to_string(taken) +
                             " existing debayered light(s) in " + path_text(step.output) + ".";
            return;
        }
        std::error_code error;
        std::filesystem::create_directories(step.output, error);
        const DebayerReport done =
            debayer_frames(inputs, step.debayer, step.debayer_output, context);
        report.frames_done = done.debayered + taken;
        report.frames_failed = done.frames.size() - done.debayered;
        report.state = state_of(done.debayered + taken, done.frames.size() + taken);
        report.summary = "Debayered " + std::to_string(done.debayered) + " of " +
                         std::to_string(done.frames.size()) + " light(s) by " +
                         std::string(debayer_method_identifier(step.debayer.method)) + " into " +
                         path_text(step.output) + ".";
        if (taken > 0) {
            report.summary += " Took " + std::to_string(taken) + " that existed.";
        }
        for (const DebayeredFrame& frame : done.frames) {
            const std::string name = name_of(frame.input);
            if (frame.status == DebayeredFrame::Status::debayered) {
                for (const std::filesystem::path& output : frame.outputs) {
                    written(output);
                }
                report.details.push_back(name + ": debayered into " +
                                         name_of(frame.outputs.front()));
                for (const std::string& warning : frame.debayering.warnings) {
                    report.warnings.push_back(name + ": " + warning);
                }
            } else if (frame.status == DebayeredFrame::Status::failed) {
                report.failures.push_back(name + ": " + frame.error);
            }
        }
    }

    void choose_target_reference(const Step& step, const ExecutionContext& context,
                                 StepReport& report) {
        const std::vector<std::filesystem::path> inputs = present(step, state_);
        if (inputs.empty()) {
            report.state = StepState::failed;
            report.reason = "None of the target's lights was calibrated in this run.";
            return;
        }
        std::vector<ReferenceCandidate> candidates;
        std::vector<std::size_t> measured;
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            ExecutionContext inner = context;
            inner.progress = {};
            try {
                const StarMeasurement stars =
                    measure_stars(load_image(inputs[i]), step.registration.detection, inner);
                candidates.push_back(
                    {stars.stars.size(), stars.median_fwhm, stars.median_elongation});
                measured.push_back(i);
                report.details.push_back(name_of(inputs[i]) + ": " +
                                         std::to_string(stars.stars.size()) + " stars, FWHM " +
                                         fixed(stars.median_fwhm, 2) + " px");
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const std::exception& failure) {
                report.failures.push_back(name_of(inputs[i]) + ": " + failure.what());
            }
            if (context.progress) {
                context.progress(static_cast<double>(i + 1) / static_cast<double>(inputs.size()));
            }
        }
        const std::optional<std::size_t> chosen = choose_reference(candidates);
        if (!chosen) {
            report.state = StepState::failed;
            report.reason = "No light of the target has stars.";
            return;
        }
        const std::filesystem::path& reference = inputs[measured[*chosen]];
        state_.references[step.target] = reference;
        report.reference = reference;
        report.frames_done = measured.size();
        report.frames_failed = inputs.size() - measured.size();
        report.state = StepState::done;
        report.summary = "Chose " + name_of(reference) + " among " +
                         std::to_string(measured.size()) +
                         " light(s): " + std::to_string(candidates[*chosen].stars) +
                         " stars, FWHM " + fixed(candidates[*chosen].median_fwhm, 2) +
                         " px. Of the lights with at least three quarters of the most stars, it "
                         "has the smallest median FWHM, then elongation.";
    }

    void register_lights(const Step& step, const ExecutionContext& context, StepReport& report) {
        const std::vector<std::filesystem::path> inputs = present(step, state_);
        if (inputs.empty()) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was calibrated in this run.";
            return;
        }
        std::error_code error;
        if (plan_.arrangement.run.existing == ExistingResults::fail && !step.record.empty() &&
            std::filesystem::exists(step.record, error)) {
            // Under Fail: the record is a result as the registered lights are.
            exists_already(step.record, report);
            return;
        }
        const RegistrationOutput& output = step.registration_output;
        RegistrationOptions options = step.registration;
        if (options.reference) {
            if (!state_.available.contains(normal(*options.reference))) {
                report.state = StepState::failed;
                report.reason = "The chosen reference " + path_text(*options.reference) +
                                " was not produced or taken in this run.";
                return;
            }
            state_.references[step.target] = *options.reference;
        } else {
            const auto found = state_.references.find(step.target);
            if (found == state_.references.end()) {
                report.state = StepState::failed;
                report.reason = "The target has no reference.";
                return;
            }
            options.reference = found->second;
        }
        const RegistrationReport done = register_frames(inputs, options, output, context);
        report.frames_done = done.registered;
        report.frames_failed = done.frames.size() - done.registered;
        report.state = state_of(done.registered, done.frames.size());
        report.reference = done.reference;
        report.summary = "Registered " + std::to_string(done.registered) + " of " +
                         std::to_string(done.frames.size()) + " light(s) onto " +
                         name_of(done.reference) + " into " + path_text(step.output) + ".";
        report.warnings = done.warnings;
        if (!done.device.empty()) {
            report.details.push_back("Resampled on " + done.device + ".");
        }
        for (const RegisteredFrame& frame : done.frames) {
            const std::string name = name_of(frame.input);
            if (frame.status == RegisteredFrame::Status::registered) {
                written(frame.output);
                Measured measures;
                measures.stars = static_cast<double>(frame.stars.candidates);
                measures.fwhm = frame.stars.median_fwhm;
                measures.eccentricity = frame.stars.median_eccentricity;
                measures.background = frame.stars.background;
                measures.noise = frame.stars.noise;
                state_.measures[normal(frame.output)] = measures;
                std::string line = name + ": " + std::to_string(frame.star_count) +
                                   " stars, FWHM " + fixed(frame.stars.median_fwhm, 2) + " px";
                line += frame.is_reference ? std::string("; the reference")
                                           : "; " + std::to_string(frame.pairs) + " pairs, RMS " +
                                                 fixed(frame.rms_residual, 3) + " px";
                report.details.push_back(line);
            } else if (frame.status == RegisteredFrame::Status::not_started) {
                report.details.push_back(name + ": not started");
            } else {
                report.failures.push_back(name + ": " + frame.error);
            }
            for (const std::string& warning : frame.warnings) {
                report.warnings.push_back(name + ": " + warning);
            }
        }
        // The target's record, gathered over its groups.
        RegistrationRecord part = registration_record(done);
        record_part_ = part;
        RegistrationRecord& record = state_.records[step.target];
        if (record.frames.empty()) {
            record.reference = part.reference;
            record.reference_width = part.reference_width;
            record.reference_height = part.reference_height;
        }
        record.frames.insert(record.frames.end(), part.frames.begin(), part.frames.end());
        if (!step.record.empty()) {
            write_registration_record(record, step.record, publisher(),
                                      step.registration_output.overwrite);
            written(step.record);
            report.results.push_back(step.record);
        }
    }

    void review_lights(const Step& step, const ExecutionContext& context, StepReport& report) {
        state_.review_rows.clear();
        begin(context);
        std::vector<std::filesystem::path> inputs;
        std::vector<std::string> filters;
        for (std::size_t i = 0; i < step.inputs.size(); ++i) {
            if (state_.available.count(normal(step.inputs[i])) > 0) {
                inputs.push_back(step.inputs[i]);
                filters.push_back(i < step.filters.size() ? step.filters[i] : std::string());
            }
        }
        if (inputs.empty()) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was registered in this run.";
            return;
        }
        review::MeasureTable table;
        for (auto& column : table) {
            column.assign(inputs.size(), std::numeric_limits<double>::quiet_NaN());
        }
        std::optional<WeightFormula> formula;
        if (!step.review_formula.empty()) {
            formula.emplace(step.review_formula);
        }
        const auto put = [&](review::Measure measure, std::size_t i, double value) {
            table[static_cast<std::size_t>(measure)][i] = value;
        };
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            if (const auto found = state_.measures.find(normal(inputs[i]));
                found != state_.measures.end()) {
                put(review::Measure::stars, i, found->second.stars);
                put(review::Measure::fwhm, i, found->second.fwhm);
                put(review::Measure::eccentricity, i, found->second.eccentricity);
                put(review::Measure::background, i, found->second.background);
                put(review::Measure::noise, i, found->second.noise);
            }
            try {
                const ImageFileInfo info = inspect_image_header(inputs[i]);
                const review::HeaderMeasures header =
                    review::header_measures(info.metadata, info.channels);
                put(review::Measure::psf_weight, i, header.psf_weight);
                put(review::Measure::psf_snr, i, header.psf_snr);
                put(review::Measure::airmass, i, header.airmass);
                put(review::Measure::focus_temperature, i, header.focus_temperature);
                if (formula) {
                    const auto found = state_.measures.find(normal(inputs[i]));
                    auto values = found == state_.measures.end() ? FrameMeasures{} : found->second;
                    values.exposure = review::formula_exposure(info.metadata);
                    values.psf_signal = header.psf_weight;
                    values.snr = header.psf_snr;
                    const double weight = formula->evaluate(values);
                    if (std::isfinite(weight) && weight >= 0) {
                        put(review::Measure::weight, i, weight);
                    } else {
                        report.warnings.push_back(name_of(inputs[i]) +
                                                  ": the weight formula has no valid result");
                    }
                }
            } catch (const std::exception& failure) {
                report.warnings.push_back(name_of(inputs[i]) + ": " + failure.what());
            }
        }
        if (step.measure_weight) {
            if (formula) {
                auto& weights = table[static_cast<std::size_t>(review::Measure::weight)];
                double best = 0;
                for (const double value : weights) {
                    best = std::max(best, value);
                }
                if (!(best > 0)) {
                    throw ProcessError(
                        "Frame Review: the formula gives no positive weight in this stack");
                }
                for (double& value : weights) {
                    value /= best;
                }
            } else {
                measure_weights(step, inputs, context, table, report);
            }
        }
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            JournalMeasures row;
            if (step.measure_weight) {
                row.weight = table[static_cast<std::size_t>(review::Measure::weight)][i];
            }
            for (const auto& rule : step.rules) {
                if (rule.on && review::from_header(rule.measure)) {
                    row.header.emplace(rule.measure,
                                       table[static_cast<std::size_t>(rule.measure)][i]);
                }
            }
            if (!row.header.empty() || std::isfinite(row.weight)) {
                state_.review_rows.emplace(detail::journal_normal(inputs[i]), std::move(row));
            }
        }
        std::vector<std::filesystem::path> kept;
        if (step.rules.empty() || inputs.size() < step.least_lights) {
            kept = inputs;
            report.summary =
                step.rules.empty()
                    ? "No rules: all " + std::to_string(inputs.size()) + " light(s) are kept."
                    : "Fewer than " + std::to_string(step.least_lights) + " lights: all " +
                          std::to_string(inputs.size()) + " are kept.";
        } else {
            const review::Grouping grouping = review::group_frames(filters, step.per_filter);
            const review::RuleOutcome outcome = review::apply_rules(step.rules, table, grouping);
            for (std::size_t i = 0; i < inputs.size(); ++i) {
                if (outcome.rejecting[i] == 0) {
                    kept.push_back(inputs[i]);
                    continue;
                }
                report.left_out.push_back(inputs[i]);
                std::string rules;
                for (std::size_t k = 0; k < step.rules.size(); ++k) {
                    if ((outcome.rejecting[i] >> k & 1U) != 0) {
                        rules +=
                            (rules.empty() ? "" : ", ") + review::rule_identifier(step.rules[k]);
                    }
                }
                report.details.push_back(name_of(inputs[i]) + ": left out by " + rules);
            }
            report.summary = "Kept " + std::to_string(kept.size()) + " of " +
                             std::to_string(inputs.size()) + " light(s); " +
                             std::to_string(report.left_out.size()) + " left out by the rules.";
        }
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            report.details.push_back(
                name_of(inputs[i]) + ": FWHM " +
                fixed(table[static_cast<std::size_t>(review::Measure::fwhm)][i], 2) + " px, " +
                fixed(table[static_cast<std::size_t>(review::Measure::stars)][i], 0) +
                " stars, eccentricity " +
                fixed(table[static_cast<std::size_t>(review::Measure::eccentricity)][i], 2) +
                ", PSF signal weight " +
                general(table[static_cast<std::size_t>(review::Measure::psf_weight)][i]) +
                (step.measure_weight
                     ? ", weight " +
                           general(table[static_cast<std::size_t>(review::Measure::weight)][i])
                     : std::string()));
        }
        state_.kept[step.scope.key] = kept;
        report.frames_done = kept.size();
        report.state = kept.empty() ? StepState::failed : StepState::done;
        if (kept.empty()) {
            report.reason = "The rules left every light out.";
        }
    }

    /// The weight of each light (frame_star_weight of its stars) relative to the highest of the
    /// stack, as Frame Review measures it.
    void measure_weights(const Step& step, const std::vector<std::filesystem::path>& inputs,
                         const ExecutionContext& context, review::MeasureTable& table,
                         StepReport& report) {
        std::vector<double>& weights = table[static_cast<std::size_t>(review::Measure::weight)];
        double highest = 0.0;
        for (std::size_t i = 0; i < inputs.size(); ++i) {
            ExecutionContext inner = context;
            inner.progress = {};
            try {
                const StarMeasurement stars =
                    measure_stars(load_image(inputs[i]), step.detection, inner);
                weights[i] = frame_star_weight(stars, summarise_star_field(stars));
                if (std::isfinite(weights[i])) {
                    highest = std::max(highest, weights[i]);
                }
            } catch (const ProcessCancelled&) {
                throw;
            } catch (const std::exception& failure) {
                report.warnings.push_back(name_of(inputs[i]) + ": " + failure.what());
            }
            if (context.progress) {
                context.progress(static_cast<double>(i + 1) / static_cast<double>(inputs.size()));
            }
        }
        for (double& weight : weights) {
            weight = highest > 0.0 ? weight / highest : std::numeric_limits<double>::quiet_NaN();
        }
    }

    void export_weights(const Step& step, const IntegrationReport& made,
                        const ExecutionContext& context, StepReport& report) {
        if (step.weights_csv.empty() && step.weighted_copies.empty()) {
            return;
        }
        ExecutionContext reading = context;
        reading.progress = {};
        std::ostringstream csv;
        csv.imbue(std::locale::classic());
        csv << std::setprecision(std::numeric_limits<double>::max_digits10);
        csv << "file,included,channel,weight\r\n";
        for (const auto& frame : made.frames) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (!step.weights_csv.empty()) {
                std::string name;
                for (char ch : path_text(frame.path)) {
                    if (ch == '"') {
                        name += '"';
                    }
                    name += ch;
                }
                for (std::size_t c = 0; c < frame.weight.size(); ++c) {
                    csv << '"' << name << "\"," << frame.included << ',' << c << ','
                        << frame.weight[c] << "\r\n";
                }
            }
            if (frame.included && !step.weighted_copies.empty()) {
                const auto& file = step.weighted_copies.at(frame.path.lexically_normal());
                std::filesystem::create_directories(file.parent_path());
                Image copy = load_image(frame.path, {}, reading);
                set_image_weights(copy.metadata(), frame.weight);
                save_complete(copy, file, step.format);
                written(file);
                report.results.push_back(file);
            }
        }
        if (!step.weights_csv.empty()) {
            const std::string text = csv.str();
            starbench::detail::save_through_temporary_file(
                step.weights_csv,
                [&](const auto& partial) {
                    starbench::detail::OutputFile file(partial);
                    file.write(std::as_bytes(std::span(text)));
                    file.close();
                    publisher()(partial, step.weights_csv);
                },
                step.replace);
            written(step.weights_csv);
            report.results.push_back(step.weights_csv);
        }
    }

    void integrate(const Step& step, const ExecutionContext& context, StepReport& report) {
        const std::vector<std::filesystem::path> lights = stack_lights(step);
        std::vector<std::filesystem::path> inputs = without_hand(step, lights, report);
        if (lights.empty()) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was registered in this run.";
            return;
        }
        if (inputs.empty()) {
            report.state = StepState::failed;
            report.reason = "Every light of the stack is left out.";
            return;
        }
        begin(context);
        std::error_code error;
        for (const std::filesystem::path& output : step.outputs) {
            if (!step.replace && std::filesystem::exists(output, error)) {
                exists_already(output, report);
                return;
            }
        }
        IntegrationOptions options = step.integration;
        if (step.normalised) {
            // The data of the local normalisation of this run, written or taken by it; the
            // files of other lights, of an earlier run, are not opened. Lights without data are
            // left out, unless the integration falls back to the global normalisation.
            std::vector<std::shared_ptr<const LocalNormalisationData>> data(inputs.size());
            if (const auto normalised = state_.normalised.find(step.scope.key);
                normalised != state_.normalised.end()) {
                std::vector<std::filesystem::path> of_run;
                std::vector<std::size_t> at;
                for (std::size_t i = 0; i < inputs.size(); ++i) {
                    if (normalised->second.count(normal(inputs[i])) > 0) {
                        of_run.push_back(inputs[i]);
                        at.push_back(i);
                    }
                }
                const std::vector<std::shared_ptr<const LocalNormalisationData>> found =
                    find_local_normalisation(of_run, step.normalisation_folder);
                for (std::size_t k = 0; k < at.size(); ++k) {
                    data[at[k]] = found[k];
                }
            }
            if (!options.local_fallback) {
                std::vector<std::filesystem::path> with_data;
                std::vector<std::shared_ptr<const LocalNormalisationData>> found;
                for (std::size_t i = 0; i < inputs.size(); ++i) {
                    if (data[i]) {
                        with_data.push_back(inputs[i]);
                        found.push_back(data[i]);
                    } else {
                        report.warnings.push_back(name_of(inputs[i]) +
                                                  ": left out, it has no local normalisation "
                                                  "data.");
                    }
                }
                inputs = std::move(with_data);
                data = std::move(found);
            }
            if (inputs.empty()) {
                report.state = StepState::failed;
                report.reason = "No light has local normalisation data.";
                return;
            }
            options.local_normalisation = std::move(data);
        }
        // The reference: the target's, where it is among the lights.
        options.reference_frame = 0;
        for (const auto& [target, reference] : records_reference()) {
            if (target != step.target) {
                continue;
            }
            for (std::size_t i = 0; i < inputs.size(); ++i) {
                if (normal(inputs[i]) == normal(reference)) {
                    options.reference_frame = i;
                }
            }
        }
        // The rejection Automatic by count: of the lights that reach the integration, and again
        // where the integration leaves some out (by their weight or invalid normalisation data)
        // and fewer lights take another rejection.
        std::size_t counted = inputs.size();
        if (step.automatic_rejection) {
            options.rejection = automatic_integration_rejection(counted);
        }
        if (options.weighting == IntegrationWeighting::formula) {
            for (const auto& input : inputs) {
                if (const auto found = state_.measures.find(normal(input));
                    found != state_.measures.end()) {
                    options.measures.emplace(*found);
                }
            }
        }
        Integration done = integrate_frames(inputs, options, context);
        if (step.automatic_rejection &&
            automatic_integration_rejection(done.report.included) != options.rejection) {
            counted = done.report.included;
            options.rejection = automatic_integration_rejection(counted);
            done = integrate_frames(inputs, options, context);
        }
        std::filesystem::create_directories(step.output.parent_path(), error);
        if (step.colour_stack) {
            save_complete(done.image, step.output, step.format);
            written(step.output);
            report.results.push_back(step.output);
        }
        if (!step.channel_stacks.empty()) {
            const std::vector<Image> channels =
                split_channels(done.image, name_of(step.output), context);
            for (std::size_t c = 0; c < channels.size() && c < step.channel_stacks.size(); ++c) {
                save_complete(channels[c], step.channel_stacks[c], step.format);
                written(step.channel_stacks[c]);
                report.results.push_back(step.channel_stacks[c]);
            }
        }
        if (!step.low_rejection_map.empty() && done.low_rejection_map) {
            save_complete(*done.low_rejection_map, step.low_rejection_map, step.format);
            written(step.low_rejection_map);
            report.results.push_back(step.low_rejection_map);
        }
        if (!step.high_rejection_map.empty() && done.high_rejection_map) {
            save_complete(*done.high_rejection_map, step.high_rejection_map, step.format);
            written(step.high_rejection_map);
            report.results.push_back(step.high_rejection_map);
        }
        const IntegrationReport& made = done.report;
        export_weights(step, made, context, report);
        std::vector<std::filesystem::path>& included = state_.integrated[step.scope.key];
        included.clear();
        for (const IntegratedFrame& frame : made.frames) {
            if (frame.included) {
                included.push_back(frame.path);
            }
        }
        report.state = StepState::done;
        report.frames_done = made.included;
        report.frames_failed = inputs.size() - made.included;
        report.summary = "Integrated " + std::to_string(made.included) + " of " +
                         std::to_string(inputs.size()) + " light(s) into " +
                         name_of(report.results.front()) + " with " +
                         std::string(identifier(made.options.rejection)) +
                         (step.automatic_rejection
                              ? " (automatic by count: " + std::to_string(counted) + " lights)"
                              : std::string()) +
                         ", weights by " + std::string(identifier(made.options.weighting)) + ".";
        report.summary += sensor_model_text(made.options);
        if (made.local_rejection || made.local_output) {
            report.summary += " Normalised locally" +
                              std::string(made.local_rejection && made.local_output ? ""
                                          : made.local_rejection ? " for the rejection"
                                                                 : " for the result") +
                              ".";
        }
        if (!step.channel_stacks.empty()) {
            report.summary += " Written as its red, green and blue channels" +
                              std::string(step.colour_stack ? " as well." : ".");
        }
        if (!made.noise.empty()) {
            report.summary += " Noise " + values_text(made.noise) + ".";
        }
        report.warnings.insert(report.warnings.end(), made.warnings.begin(), made.warnings.end());
        if (!made.device.empty()) {
            report.details.push_back("Combined on " + made.device + ".");
        }
        for (const IntegratedFrame& frame : made.frames) {
            report.details.push_back(
                name_of(frame.path) + ": " +
                (frame.included ? "weight " + values_text(frame.weight) : std::string("left out")));
        }
    }

    /// The lights a step of a stack works on: those its Frame Review kept, else those there.
    std::vector<std::filesystem::path> stack_lights(const Step& step) const {
        if (const auto kept = state_.kept.find(step.scope.key); kept != state_.kept.end()) {
            return kept->second;
        }
        return present(step, state_);
    }

    /// The lights without those left out by hand at the review (Step::left_out_by_hand), each
    /// of which the report names.
    static std::vector<std::filesystem::path>
    without_hand(const Step& step, const std::vector<std::filesystem::path>& lights,
                 StepReport& report) {
        std::set<std::filesystem::path> by_hand;
        for (const std::filesystem::path& light : step.left_out_by_hand) {
            by_hand.insert(normal(light));
        }
        std::vector<std::filesystem::path> kept;
        for (const std::filesystem::path& light : lights) {
            if (by_hand.count(normal(light)) > 0) {
                report.details.push_back(name_of(light) + ": left out by hand at the review");
            } else {
                kept.push_back(light);
            }
        }
        return kept;
    }

    void remove_line_pattern(const Step& step, const ExecutionContext& context,
                             StepReport& report) {
        begin(context);
        if (present(step, state_).empty() && reuse_.steps[current_] != StepReuse::complete) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was calibrated in this run.";
            return;
        }
        std::size_t taken = 0;
        const std::vector<std::filesystem::path> inputs = to_make(step, report, true, taken);
        if (inputs.empty()) {
            report.frames_done = taken;
            report.state = StepState::done;
            report.summary = "Took the " + std::to_string(taken) +
                             " existing light(s) without the line pattern in " +
                             path_text(step.output) + ".";
            return;
        }
        const CosmeticReport done =
            cosmetic_correct_frames(inputs, step.cosmetic, step.cosmetic_output, context);
        report.frames_done = done.corrected + taken;
        report.frames_failed = done.frames.size() - done.corrected;
        report.state = state_of(done.corrected + taken, done.frames.size() + taken);
        report.summary = "Removed the line pattern from " + std::to_string(done.corrected) +
                         " of " + std::to_string(done.frames.size()) + " light(s) into " +
                         path_text(step.output) + ".";
        if (taken > 0) {
            report.summary += " Took " + std::to_string(taken) + " that existed.";
        }
        report.warnings.insert(report.warnings.end(), done.sources.warnings.begin(),
                               done.sources.warnings.end());
        for (const CosmeticFrame& frame : done.frames) {
            const std::string name = name_of(frame.input);
            if (frame.status == CosmeticFrame::Status::corrected) {
                written(frame.output);
                report.details.push_back(name + ": into " + name_of(frame.output));
            } else if (frame.status == CosmeticFrame::Status::not_started) {
                report.details.push_back(name + ": not started");
            } else {
                report.failures.push_back(name + ": " + frame.error);
            }
        }
    }

    void normalise(const Step& step, const ExecutionContext& context, StepReport& report) {
        const std::vector<std::filesystem::path> lights = stack_lights(step);
        const std::vector<std::filesystem::path> inputs = without_hand(step, lights, report);
        if (lights.empty()) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of its lights was registered in this run.";
            return;
        }
        if (inputs.empty()) {
            report.state = StepState::failed;
            report.reason = "Every light of the stack is left out.";
            return;
        }
        begin(context);
        const LocalNormalisationOptions& options = step.normalisation;
        std::set<std::filesystem::path>& normalised = state_.normalised[step.scope.key];
        normalised.clear();
        if (!options.output_directory.empty()) {
            std::error_code error;
            std::filesystem::create_directories(options.output_directory, error);
        }
        const LocalNormalisationReport done = compute_local_normalisation(inputs, options, context);
        // The files of the lights normalised in this run: a light whose normalisation failed
        // keeps the data of an earlier run, which are not this run's.
        if (!options.reference_output.empty() && !done.reference_file.empty() &&
            there(options.reference_output)) {
            written(options.reference_output);
        }
        for (const NormalisedFrame& frame : done.frames) {
            const std::string name = name_of(frame.path);
            if (frame.status == NormalisationStatus::failed) {
                report.failures.push_back(name + ": " + frame.message);
                continue;
            }
            normalised.insert(normal(frame.path));
            if (!frame.data_file.empty() && there(frame.data_file)) {
                written(frame.data_file);
            }
            if (!frame.normalised_file.empty() && there(frame.normalised_file)) {
                written(frame.normalised_file);
            }
            report.details.push_back(name + ": " +
                                     (frame.status == NormalisationStatus::invalid
                                          ? "marked invalid, " + frame.message
                                          : "brightness " + values_text(frame.brightness)));
        }
        report.frames_done = done.normalised + done.invalid;
        report.frames_failed = done.failed;
        report.state = state_of(done.normalised + done.invalid, done.frames.size());
        report.summary = "Normalised " + std::to_string(done.normalised) + " of " +
                         std::to_string(done.frames.size()) + " light(s) at the scale " +
                         std::to_string(done.scale) + " px to " + done.reference + ".";
        if (done.invalid > 0) {
            report.summary += " " + std::to_string(done.invalid) + " marked invalid.";
        }
        report.warnings = done.warnings;
        for (const NormalisedFrame& frame : done.frames) {
            for (const std::string& warning : frame.warnings) {
                report.warnings.push_back(name_of(frame.path) + ": " + warning);
            }
        }
        if (!done.reference_file.empty() && there(done.reference_file)) {
            report.results.push_back(done.reference_file);
        }
    }

    void drizzle(const Step& step, const ExecutionContext& context, StepReport& report) {
        begin(context);
        const auto included = state_.integrated.find(step.scope.key);
        const auto target = state_.records.find(step.target);
        if (included == state_.integrated.end() || target == state_.records.end()) {
            report.state = StepState::not_run;
            report.reason = "Not run: the stack was not integrated in this run.";
            return;
        }
        // The record of the lights the integration took, each read from the file it was
        // registered from, or for colour mosaics from its calibrated mosaic.
        std::map<std::filesystem::path, std::filesystem::path> source_of;
        for (std::size_t k = 0; k < step.registered.size() && k < step.inputs.size(); ++k) {
            source_of[normal(step.registered[k])] = step.inputs[k];
        }
        const std::set<std::filesystem::path> taken_lights = [&] {
            std::set<std::filesystem::path> lights;
            for (const std::filesystem::path& light : included->second) {
                lights.insert(normal(light));
            }
            return lights;
        }();
        RegistrationRecord record;
        record.reference = target->second.reference;
        record.reference_width = target->second.reference_width;
        record.reference_height = target->second.reference_height;
        for (const RecordedFrame& frame : target->second.frames) {
            const auto source = source_of.find(normal(frame.output));
            if (source == source_of.end() || taken_lights.count(normal(frame.output)) == 0) {
                continue;
            }
            RecordedFrame drizzled = frame;
            if (normal(record.reference) == normal(frame.input)) {
                record.reference = source->second;
            }
            drizzled.input = source->second;
            record.frames.push_back(std::move(drizzled));
        }
        if (record.frames.empty()) {
            report.state = StepState::not_run;
            report.reason = "Not run: none of the lights the integration took is in the "
                            "registration.";
            return;
        }
        const Drizzle done = drizzle_frames(record, plan_.output_folder, step.drizzle, context);
        std::error_code error;
        std::filesystem::create_directories(step.output.parent_path(), error);
        save_complete(done.image, step.output, step.format);
        written(step.output);
        report.results.push_back(step.output);
        if (!step.weight_map.empty() && done.weight_map) {
            save_complete(*done.weight_map, step.weight_map, step.format);
            written(step.weight_map);
            report.results.push_back(step.weight_map);
        }
        const DrizzleReport& made = done.report;
        report.state = StepState::done;
        report.frames_done = made.included;
        report.frames_failed = record.frames.size() - made.included;
        report.summary = "Drizzled " + std::to_string(made.included) + " of " +
                         std::to_string(record.frames.size()) + " light(s) into " +
                         name_of(step.output) + " at " + general(step.drizzle.scale) + " x, " +
                         std::to_string(made.width) + " x " + std::to_string(made.height) + " px" +
                         (made.colour_mosaic ? ", from the colour mosaics colour by colour." : ".");
        if (made.first_pass) {
            report.summary += sensor_model_text(made.options.integration);
        }
        report.warnings = made.warnings;
        for (const DrizzledFrame& frame : made.frames) {
            if (!frame.reason.empty()) {
                report.details.push_back(name_of(frame.recorded) + ": left out, " + frame.reason);
            }
        }
    }

    /// The exposure the integration of a stack file took in this run, in seconds (made or taken
    /// from an earlier run); none where it was not made in this run.
    std::optional<double> integrated_exposure(const std::filesystem::path& stack) const {
        for (const Step& each : plan_.steps) {
            if (each.kind != StepKind::integration ||
                std::none_of(each.outputs.begin(), each.outputs.end(),
                             [&](const std::filesystem::path& output) {
                                 return normal(output) == normal(stack);
                             })) {
                continue;
            }
            const auto included = state_.integrated.find(each.scope.key);
            if (included == state_.integrated.end() || state_.available.count(normal(stack)) == 0) {
                return std::nullopt;
            }
            double exposure = 0.0;
            for (const std::filesystem::path& light : included->second) {
                for (std::size_t i = 0; i < each.inputs.size(); ++i) {
                    if (normal(each.inputs[i]) == normal(light)) {
                        exposure += i < each.exposures.size() ? each.exposures[i] : 1.0;
                    }
                }
            }
            return exposure;
        }
        return std::nullopt;
    }

    /// The stacks a colour image is made of, in the order of its inputs: where a filter has
    /// several, the one whose integration took the most exposure (the planned one on a tie, or
    /// where the planned one was not made in this run).
    std::vector<std::filesystem::path> colour_sources(const Step& step, StepReport& report) {
        std::vector<std::filesystem::path> sources = step.inputs;
        for (std::size_t i = 0; i < sources.size() && i < step.colour_choices.size(); ++i) {
            const std::vector<std::filesystem::path>& choices = step.colour_choices[i];
            if (choices.size() < 2) {
                continue;
            }
            std::vector<std::optional<double>> exposures;
            for (const std::filesystem::path& choice : choices) {
                exposures.push_back(integrated_exposure(choice));
            }
            if (!exposures.front()) {
                continue;
            }
            std::size_t best = 0;
            for (std::size_t c = 1; c < choices.size(); ++c) {
                if (exposures[c] && *exposures[c] > *exposures[best]) {
                    best = c;
                }
            }
            sources[i] = choices[best];
            report.details.push_back(name_of(sources[i]) + ": its integration took " +
                                     general(*exposures[best]) + " s, the most of the " +
                                     std::to_string(choices.size()) + " stacks of its filter.");
        }
        return sources;
    }

    void make_colour_image(const Step& step, const ExecutionContext& context, StepReport& report) {
        begin(context);
        for (const std::filesystem::path& input : step.inputs) {
            if (state_.available.count(normal(input)) == 0) {
                report.state = StepState::not_run;
                report.reason = "Not run: " + name_of(input) + " was not made in this run.";
                return;
            }
        }
        const std::vector<std::filesystem::path> sources = colour_sources(step, report);
        const std::size_t count = step.colour_filters.size();
        std::vector<std::shared_ptr<const Image>> images;
        for (std::size_t s = 0; s < count; ++s) {
            images.push_back(std::make_shared<const Image>(load_image(sources[s])));
            check_cancel(context);
        }
        Image colour;
        if (step.luminance.empty()) {
            std::vector<ChannelSource> channels;
            for (std::size_t s = 0; s < count; ++s) {
                channels.push_back(ChannelSource{images[s].get(), name_of(sources[s]),
                                                 step.colour_filters[s], nullptr});
            }
            colour = combine_channels(channels, step.mix, context);
        } else {
            // Lightness from the luminance stack, colour from red, green and blue: LRGB
            // Combination's luminance ratio, for linear images.
            const Process* process = find_process(lrgb_process_identifier);
            ParameterSet parameters(process->declaration());
            std::map<std::string, std::shared_ptr<const Image>, std::less<>> named;
            named["L"] = std::make_shared<const Image>(load_image(sources.back()));
            const std::array<std::string, 3> names{"R", "G", "B"};
            const std::array<std::string_view, 3> sides{lrgb_red_parameter, lrgb_green_parameter,
                                                        lrgb_blue_parameter};
            for (std::size_t s = 0; s < count && s < names.size(); ++s) {
                named[names[s]] = images[s];
                parameters.set(sides[s], ParameterValue{names[s]});
            }
            parameters.set(lrgb_luminance_parameter, ParameterValue{std::string("L")});
            parameters.set_from_text("method", "luminance_ratio");
            ExecutionContext inner = context;
            inner.images = [&named](std::string_view name) -> std::shared_ptr<const Image> {
                const auto found = named.find(name);
                return found == named.end() ? nullptr : found->second;
            };
            colour = lrgb_combine(parameters, inner);
        }
        std::error_code error;
        std::filesystem::create_directories(step.output.parent_path(), error);
        save_complete(colour, step.output, step.format);
        written(step.output);
        report.results.push_back(step.output);
        report.state = StepState::done;
        report.frames_done = step.inputs.size();
        std::string from;
        for (std::size_t s = 0; s < count; ++s) {
            from += (from.empty() ? "" : ", ") + name_of(sources[s]);
        }
        if (!step.luminance.empty()) {
            from += ", " + name_of(sources.back());
        }
        report.summary =
            "Made " + name_of(step.output) + " from " + from +
            (step.luminance.empty() ? std::string(".")
                                    : ", the lightness from " + name_of(sources.back()) + ".");
    }

    void solve(const Step& step, const ExecutionContext& context, StepReport& report) {
        begin(context);
        if (catalogue_ == nullptr) {
            report.state = StepState::not_run;
            report.reason = "Not run: the run was given no star catalogue.";
            return;
        }
        if (state_.available.count(normal(step.output)) == 0) {
            report.state = StepState::not_run;
            report.reason = "Not run: " + name_of(step.output) + " was not made in this run.";
            return;
        }
        Image image = load_image(step.output);
        const WorldCoordinatesReading existing = read_world_coordinates(image.metadata());
        PlateSolveHint hint = hint_from_metadata(image.metadata());
        if (existing.solution) {
            hint.centre = existing.solution->field_centre(image.width(), image.height());
            if (step.solving.scale == PlateSolveSettings::Scale::image) {
                hint.pixel_scale = existing.solution->pixel_scale();
                hint.scale_factors.clear();
            }
        }
        if (step.solving.scale == PlateSolveSettings::Scale::given) {
            hint.pixel_scale = step.solving.pixel_scale;
            hint.scale_factors.clear();
        } else if (step.solving.scale == PlateSolveSettings::Scale::unknown) {
            hint.pixel_scale.reset();
            hint.scale_factors.clear();
        }
        PlateSolveLimits limits;
        limits.search_radius = step.solving.search_radius;
        limits.blind = step.solving.blind;
        limits.cancel = context.cancel;
        limits.thread_limit = context.thread_limit;
        const PlateSolveResult result =
            solve_plate(image, hint, *catalogue_, limits, step.solving.options);
        if (result.status == PlateSolveStatus::cancelled) {
            throw ProcessCancelled();
        }
        if (!result.solved()) {
            report.state = StepState::failed;
            report.reason = name_of(step.output) + " stays unsolved: " + result.message;
            return;
        }
        const PlateSolution& solution = *result.solution;
        apply_plate_solution(image.metadata(), solution);
        save_complete(image, step.output, step.format);
        written(step.output);
        report.results.push_back(step.output);
        report.state = StepState::done;
        report.frames_done = 1;
        report.summary = "Solved " + name_of(step.output) + ": centre RA " +
                         fixed(solution.centre.ra, 4) + " deg, Dec " +
                         fixed(solution.centre.dec, 4) + " deg, " + fixed(solution.pixel_scale, 3) +
                         " arcsec/px, rotation " + fixed(solution.rotation, 2) + " deg, RMS " +
                         fixed(solution.rms_arcsec, 2) + " arcsec from " +
                         std::to_string(solution.matches.size()) + " stars.";
    }

    /// The reference of each target as the records have it (also after it was released).
    std::vector<std::pair<std::string, std::filesystem::path>> records_reference() const {
        std::vector<std::pair<std::string, std::filesystem::path>> references;
        for (const auto& [target, record] : state_.records) {
            for (const RecordedFrame& frame : record.frames) {
                if (frame.is_reference && !frame.output.empty()) {
                    references.emplace_back(target, frame.output);
                }
            }
        }
        return references;
    }

    const Plan& plan_;
    const ExecutionContext& context_;
    RunObserver* observer_;
    /// The run's own folder of temporary files; empty for the system's.
    std::filesystem::path temporary_;
    const StarCatalogue* catalogue_;
    RunStop stop_;
    RunState state_;
    ReusePlan reuse_;
    Journal journal_;
    std::mutex publication_mutex_;
    detail::NewFile publication_log_;
    std::map<std::filesystem::path, JournalFile> pending_files_;
    bool publication_failed_ = false;
    std::string pending_log_;
    std::set<std::filesystem::path> directories_;
    bool journal_unwritable_ = false;
    /// Why the journal could not be written the last time.
    std::string journal_failure_;
    /// The steps whose results each step reads (detail::plan_sources).
    std::vector<std::vector<std::size_t>> sources_;
    /// The results the running step to complete made under its present digest
    /// (ReusePlan::finished).
    std::set<std::filesystem::path> finished_;
    /// The identity of the star catalogue (StarCatalogue::identity).
    std::string catalogue_identity_;
    std::size_t current_ = 0;
    /// The files the running step wrote or took, and its part of the registration record.
    std::vector<std::filesystem::path> step_files_;
    std::optional<RegistrationRecord> record_part_;
    std::map<std::string, std::size_t> last_registration_;
    std::set<std::filesystem::path> folders_;
    std::vector<std::string> log_;
};

} // namespace

RunReport run_plan(const Plan& plan, const ExecutionContext& context, RunObserver* observer,
                   const StarCatalogue* catalogue, RunStop stop) {
    if (!plan.runnable()) {
        throw ProcessError("the plan of preprocessing has problems; it cannot run");
    }
    // One run at a time into the output folder, from before its journal is read until it is
    // written for the last time.
    detail::FolderLock lock;
    if (!plan.output_folder.empty()) {
        std::error_code error;
        std::filesystem::create_directories(plan.output_folder, error);
        bool taken = false;
        try {
            taken = lock.take(plan.output_folder);
        } catch (const std::system_error&) {
            throw ProcessError(
                message_text("No file can be written in {1}.", {path_text(plan.output_folder)}));
        }
        if (!taken) {
            throw ProcessError(message_text("Another run of preprocessing writes into {1}: wait "
                                            "until it has ended, or choose another output folder.",
                                            {path_text(plan.output_folder)}));
        }
    }
    return Runner(plan, context, observer, catalogue, stop).run();
}

} // namespace starbench::preprocessing
