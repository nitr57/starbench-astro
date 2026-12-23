// SPDX-License-Identifier: GPL-3.0-or-later

// Preprocessing journal, format 4. logs/journal.json is the snapshot. It records the latest
// run and its starting decisions, each step's inputs and settings, its state and results, and
// the last publication at each output path. Raw files are identified by path, size and time of
// change, optionally also by content. The step digest covers these, the program version and the
// digests of all producers. One ordered graph includes every candidate for a colour channel
// and every registration contributing to a combined record. Both the producer set and each
// execution generation must agree before a result can be taken. Finished entries must describe
// lights of this plan that their producers actually delivered.
//
// An execution gets a fresh generation before any writer runs. Its running snapshot includes
// the generations read and any already verified individual lights carried into this attempt.
// A list of intended outputs proves neither ownership nor completion. After closing a temporary
// file, before publishing it by rename, the writer appends a complete line to a log specific to
// this generation. The line binds the destination and the temporary file's size and modification
// time to the step, digest and execution. Concurrent writers serialise these appends. A failed
// append prevents publication. After the workers finish, merge only notes whose final files
// match their stamps. A fresh start cancels inherited attempts but retains file ownership.
//
// Waiting reviews verify measures and registered lights before retry decisions are coupled.
// Continue covers only the same measures digest and successful input positions.
//
// After interruption, replay only the running generation's complete lines. Before rename the
// destination is absent or has the previous stamp. After rename the new stamp identifies the
// publication, even before the next snapshot. An incomplete tail is ignored. As for raw files,
// replacement preserving both size and time is indistinguishable by stamp. Only verified
// per-light results may survive an unfinished execution for reuse. Other steps run again.
// Skip leaves unclaimed files alone and refuses conflicting results without a trusted record.
// Replace and Fail retain their initial decisions across stops. An operating system lock on
// logs/run.lock covers the entire run, including recovery and the final snapshot.

#pragma once

#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_run.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::preprocessing {

inline constexpr std::string_view journal_format = "starbench-preprocessing-journal";
inline constexpr int journal_version = 4;

/// The file of the journal in an output folder: logs/journal.json.
[[nodiscard]] std::filesystem::path journal_path(const std::filesystem::path& output_folder);

/// A file of the run as the journal knows it.
struct JournalFile {
    std::uint64_t size = 0;
    /// The time of its last change, as the file system counts it (a whole number as text).
    std::string time;
    /// The key of the step that wrote it last.
    std::string step;
    /// The digest that step had when it wrote it (StepDigest::digest).
    std::string digest;

    /// Execution that published or adopted the verified result.
    std::string generation;

    friend bool operator==(const JournalFile&, const JournalFile&) = default;
};

/// What the registration measured of a registered light, which its Frame Review takes; and the
/// weight a measures step measured where a rule asks for it (relative to the highest of the
/// stack), which a review of the stack shows.
struct JournalMeasures {
    double stars = std::numeric_limits<double>::quiet_NaN();
    double fwhm = std::numeric_limits<double>::quiet_NaN();
    double eccentricity = std::numeric_limits<double>::quiet_NaN();
    double background = std::numeric_limits<double>::quiet_NaN();
    double noise = std::numeric_limits<double>::quiet_NaN();
    double weight = std::numeric_limits<double>::quiet_NaN();
    /// Active header rules only. NaN records an unavailable value, distinct from a missing key.
    std::map<review::Measure, double> header;
};

/// A step as the journal knows it. Paths are absolute.
struct JournalStep {
    std::string key;
    std::string title;
    std::string inputs_digest;
    std::string settings_digest;
    std::string digest;
    StepState state = StepState::waiting;
    /// When it ended (UTC, "2026-12-15T21:04:11Z"); empty while it runs.
    std::string time;
    std::string summary;
    std::size_t frames_done = 0;
    std::size_t frames_failed = 0;
    /// The files it wrote or took.
    std::vector<std::filesystem::path> outputs;
    /// Those that can be opened (StepReport::results).
    std::vector<std::filesystem::path> results;
    /// A reference step: the light chosen. A registration: the registered reference.
    std::filesystem::path reference;
    /// A measures step: the lights kept and left out.
    std::vector<std::filesystem::path> kept;
    std::vector<std::filesystem::path> left_out;
    /// An integration: the lights it took.
    std::vector<std::filesystem::path> integrated;
    /// A registration: the measures of each registered light, and its part of the target's
    /// registration record (registration_record_text). A measures step: the header values
    /// used by active rules and any measured weights.
    std::map<std::filesystem::path, JournalMeasures> measures;
    std::string record;
    /// A plate solving: the identity of the star catalogue it solved against
    /// (StarCatalogue::identity).
    std::string catalogue;
    /// While it runs (state running): the files it may write that were not there when it started
    /// (after the run removed its files of earlier attempts), and those that were there and that
    /// it may replace (Replace). Diagnostic only, never evidence of ownership or completion.
    std::vector<std::filesystem::path> writing;
    std::vector<std::filesystem::path> replacing;
    /// The identity of the execution from its start: a random number of 16 hexadecimal
    /// digits, drawn anew for each.
    std::string generation;
    /// The steps whose results it reads (detail::plan_sources), by their keys, with the
    /// generation of each it read.
    std::map<std::string, std::string> sources;
};

/// What a run decided at its start when it did not go on from a trusted journal (Replace, Fail,
/// or Skip without a trusted journal), kept in the journal so that a run that goes on after a
/// stop decides as it did; cleared when a run ends done.
struct JournalFound {
    /// The steps it makes whatever an earlier journal holds, by their keys; each goes when it
    /// ends done.
    std::set<std::string> make;
    /// The files Replace found in the way of the steps, which it replaces: each with its size and
    /// time of change, the key of the step and the digest it had then (JournalFile::digest); each
    /// goes when its step wrote or removed it. A file a step was replacing when its entry went to
    /// another digest is kept here as well.
    std::map<std::filesystem::path, JournalFile> replaced;
};

/// The state of the latest run into the output folder.
enum class JournalRunState {
    /// Under way, or stopped without ending (a crash, the computer off).
    running,
    /// Ended with every step done.
    done,
    /// Ended with a step that failed, was not run or was done with failures.
    unfinished,
    cancelled,
    /// Stopped for the review of its stacks before integrating them (RunStop::for_review), with
    /// every step before done or taken: a run that goes on (Skip) takes them and makes the rest.
    waiting,
};

[[nodiscard]] std::string_view journal_run_state_identifier(JournalRunState state) noexcept;

/// The latest run into the output folder, written before its first step.
struct JournalRun {
    /// An identity of its own: a random number of 16 hexadecimal digits.
    std::string identity;
    /// When it started and ended (UTC, "2026-12-15T21:04:11Z"); ended is empty while it runs.
    std::string started;
    std::string ended;
    JournalRunState state = JournalRunState::running;
    /// The arrangement that started it (arrangement_json).
    std::string arrangement;
    /// Whether it checks for stack reviews, including new lights during Continue.
    bool stops_for_review = false;
    /// This run continued a saved review, including a resumption of such a continuation.
    bool reviewed = false;
    /// Measures digests and successful input positions accepted before an interruption.
    std::set<std::string> accepted;
    /// A run waiting for the review: the keys of the stacks it waits for, in the order of the
    /// plan.
    std::vector<std::string> waiting;
    /// How long it ran, in seconds, once it ended (its own time, without that of earlier runs).
    double seconds = 0.0;
};

struct Journal {
    /// The version of the program that wrote it.
    std::string program_version;
    std::map<std::string, JournalStep> steps;
    /// The one execution whose publication log is newer than this snapshot.
    std::string publishing;
    /// The files of the runs that are there, by their absolute, lexically normal path.
    std::map<std::filesystem::path, JournalFile> files;
    /// The latest run; none in a journal that names none.
    std::optional<JournalRun> run;
    /// What the run that started decided about the results it found.
    JournalFound found;
};

/// Whether Skip continues a review of this set of frames across a stop.
[[nodiscard]] bool continues_review(const JournalRun& latest, const Arrangement& arrangement);

/// Whether a journal can be trusted.
enum class JournalTrust {
    /// The output folder has none.
    absent,
    trusted,
    /// Of another format version or written by another version of the program.
    other_version,
    /// It cannot be read.
    damaged,
};

[[nodiscard]] std::string_view journal_trust_identifier(JournalTrust trust) noexcept;

struct JournalReading {
    JournalTrust trust = JournalTrust::absent;
    /// Why it is not trusted, in a sentence part: "it was written by version 0.1.14".
    std::string reason;
    /// The reason as a form of journal_reason_forms and its values, for a translation.
    std::string reason_form;
    std::vector<std::string> reason_values;
    /// The journal where it is trusted; empty otherwise.
    Journal journal;
    /// The latest run as the journal names it, also where it is not trusted, if that part can be
    /// read.
    std::optional<JournalRun> run;
};

/// The forms of JournalReading::reason_form, in English; {1} stands for its value.
[[nodiscard]] std::span<const std::string_view> journal_reason_forms();

/// Reads the journal of an output folder.
[[nodiscard]] JournalReading read_journal(const std::filesystem::path& output_folder);

/// The journal as the text of its file (JSON, UTF-8), with the paths below the output folder
/// relative to it; only the files that are there are written.
[[nodiscard]] std::string journal_json(const Journal& journal,
                                       const std::filesystem::path& output_folder);

/// Opaque identity for cached headers, using the same change check as the content cache.
[[nodiscard]] std::optional<std::string> frame_identity(const std::filesystem::path& file);

/// Same file ID, size and last write time, ignoring changes to attributes such as permissions.
/// A match still requires a content check before reusing data or authorising replacement.
[[nodiscard]] bool same_frame_revision(std::string_view first, std::string_view second);

/// Read the full file without using the cache. Run on a worker for large files.
[[nodiscard]] std::optional<std::string> frame_digest(const std::filesystem::path& file);

/// The identity and digests of a step of a plan.
struct StepDigest {
    /// Its key: kind, scope and its result or folder relative to the output folder.
    std::string key;
    std::string inputs;
    std::string settings;
    std::string digest;
};

/// The key and digests of each step of the plan, in its order. Reads the size and time of change
/// of the raw frames and, with RunSettings::compare_content, their content (in parallel, within
/// the run's memory budget; a frame's digest is kept for as long as the program runs and the file
/// is not changed). catalogue is the identity of the star catalogue of Plate Solve
/// (StarCatalogue::identity), none for an empty one.
[[nodiscard]] std::vector<StepDigest> step_digests(const Plan& plan,
                                                   std::string_view catalogue = {});

/// What a run does with a step under Skip.
enum class StepReuse {
    /// Made, whole.
    make,
    /// Taken from an earlier run, its files there.
    take,
    /// Taken from an earlier run; its intermediate files were removed, and nothing that runs reads
    /// them.
    take_without_files,
    /// Its results that are there are taken, the others made: a calibration, debayering or line
    /// pattern.
    complete,
};

[[nodiscard]] std::string_view step_reuse_identifier(StepReuse reuse) noexcept;

/// What a run of the plan does with each step, by the journal of its output folder.
struct ReusePlan {
    JournalTrust trust = JournalTrust::absent;
    /// Why the journal is not trusted (JournalReading::reason), and as its form and values.
    std::string reason;
    std::string reason_form;
    std::vector<std::string> reason_values;
    /// Whether Existing results is Skip.
    bool skip = false;
    /// Per step of the plan; every step is made unless Skip with a trusted journal.
    std::vector<StepReuse> steps;
    /// Measures steps whose registered lights still match their recorded executions.
    std::set<std::size_t> reviewable;
    /// Counts to use when taking registrations of a stack with older records. The journal
    /// keeps each registration's original measurements for checking and for other plans.
    std::map<std::filesystem::path, std::size_t> fitted_stars;
    /// Per step taken: the time of the earlier run (JournalStep::time).
    std::vector<std::string> earlier;
    /// Verified outputs present at planning, excluding removed intermediates. For a step to
    /// complete these are the individual lights that can be taken instead of made again.
    std::vector<std::vector<std::filesystem::path>> finished;
    std::vector<StepDigest> digests;
    /// A file in the way of a step to be made that the journal does not know (Skip with a trusted
    /// journal): a problem of the checks.
    struct Unknown {
        std::size_t step = 0;
        std::filesystem::path file;
    };
    std::vector<Unknown> unknown;
    /// Under Skip without a trusted journal: the results of the plan that are there (files only),
    /// which no trusted journal says the run made. The run is refused while there are any.
    std::vector<std::filesystem::path> unrecorded;
    /// The journal read (empty unless trusted).
    Journal journal;

    /// How many steps are taken, with or without their files.
    [[nodiscard]] std::size_t taken() const;
    /// Whether the journal decides: Skip with a trusted journal.
    [[nodiscard]] bool by_journal() const { return skip && trust == JournalTrust::trusted; }
};

/// What a run of the plan would do with each step now, by the journal of its output folder and
/// the files there. catalogue is the star catalogue the run is given for Plate Solve: its identity
/// enters the digests of the plate solvings; without one (a check before the catalogue is opened)
/// each plate solving takes the identity its entry holds, as if the catalogue were unchanged.
[[nodiscard]] ReusePlan plan_reuse(const Plan& plan, const StarCatalogue* catalogue = nullptr,
                                   RunStop stop = RunStop::never);

/// With RunSettings::compare_content, the raw frames and given masters of the plan whose content
/// this program has not read since they last changed (none without it). step_digests,
/// plan_reuse, system_findings and run_plan read them where they need them; a program that must
/// not wait reads them before with read_contents, in the background.
[[nodiscard]] std::vector<std::filesystem::path> unread_contents(const Plan& plan);

/// Reads the digests of the content of the files, in parallel with as many buffers of a few MiB
/// as the memory budget holds, and keeps them in this program while the files are unchanged (a
/// file that cannot be read as well, as unreadable).
void read_contents(const std::vector<std::filesystem::path>& files, std::size_t memory_budget);

/// The lock file of an output folder: logs/run.lock.
[[nodiscard]] std::filesystem::path run_lock_path(const std::filesystem::path& output_folder);

/// Whether a run of preprocessing holds the lock of the output folder now, in this program or
/// another.
[[nodiscard]] bool output_folder_in_use(const std::filesystem::path& output_folder);

} // namespace starbench::preprocessing
