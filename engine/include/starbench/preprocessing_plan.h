// SPDX-License-Identifier: GPL-3.0-or-later

// The plan of a run of preprocessing: what make_plan makes of an arrangement
// (preprocessing_arrangement.h) and the facts of its frames (preprocessing_frames.h), a pure
// function, so that every program that runs an arrangement gets the same steps. run_plan
// (preprocessing_run.h) carries it out. See docs/procedures/preprocess.md for the
// rules.
//
// Steps, in order:
// 1. Masters: bias, darks (those subtracted from flats first), flats, each from one group of raw
//    frames (combine_frames with the settings of Masters), into masters/ of the output folder;
//    flats with their master subtracted (a dark of their exposure, else a bias).
// 2. Calibration of each group of lights (calibrate_frames with the settings of Calibration),
//    with Cosmetic Correction inside (the defects of the group's master dark, of each light and
//    those that recur), into calibrated/<group>/. The dark's optimisation is told whether the
//    dark fits the lights by the assignment of masters (DarkMatch). Where Cosmetic Correction
//    removes the line pattern, a step of its own follows (cosmetic_correct_frames with the line
//    pattern alone, the defects being replaced already), into the same folder with the suffix
//    _cc: the calibration cannot remove it within its run.
// 3. Debayering of the calibrated lights of each group of a colour camera into colour images
//    (debayer_frames), into debayered/<group>/. Where Debayer's output is Channels or Both, the
//    stacks of the group's lights are written as their three channels as well (Both) or instead
//    (Channels): the registration and integration work on the colour images, so that one
//    transformation holds for the three channels.
// 4. Per target: the reference (the user's choice, else the light of the sharpest stars among all
//    the target's lights, choose_reference), then the registration of each group's lights onto
//    it (register_frames) into registered/<target>/<group>/, and the target's registration
//    record registered/<target>/registration.json.
// 5. Per stack (the target's lights of one filter and exposure, find_stacks): the measures of
//    its registered lights and the rules of Frame Review, which leave lights out. The weight of
//    a light (frame_star_weight, relative to the highest of the stack) is measured where a rule
//    asks for it.
//    With Frame Review's "Review before integrating" on, the Preprocessing window's run stops
//    after the measures of every target (preprocessing_run.h, RunStop); the lights left out by
//    hand at that review (Arrangement::left_out) are left out of the steps after, which they are
//    an input of.
// 6. Per stack: Local Normalisation of the lights kept (compute_local_normalisation with a
//    reference of the stack's own), its data into normalised/<target>/<stack>/.
// 7. Per stack: the integration of the lights kept (integrate_frames with the settings of
//    Integration, with the local normalisation data where Local Normalisation is on) into
//    stacks/<target>_<filter>[_<exposure>s], with its rejection maps where asked for. The
//    rejection Automatic by count is chosen in the run from the number of lights integrated
//    (automatic_integration_rejection).
// 8. Per stack: Drizzle Integration (drizzle_frames) of the lights the integration took, from the
//    calibrated or debayered lights and their transformations of the target's registration;
//    lights of a colour camera from their calibrated mosaics, colour by colour (unless they were
//    debayered by superpixel, which halves them), into drizzled/<stack>_drizzle.
// 9. Per target: Combine Channels, the colour images its stacks make (combine_channels, and the
//    lightness of a luminance stack by LRGB Combination's luminance ratio), into
//    colour/<target>_<palette>. Where a filter has several stacks, the run takes the one whose
//    integration took the most exposure.
// 10. Per result (stack, drizzle, colour image) of a target: Plate Solve, from the hint of the
//    result's header (solve_plate with the run's star catalogue); the solution is written into
//    the result. A result that does not solve stays as it is.
// Logs go into logs/ (report.txt, report.json, run.log, arrangement.json), the engine's temporary
// files into a folder of the run's own in the output folder (preprocessing_run.h).
//
// Existing results. Fail: a result that exists is a problem of the checks (system_findings).
// Replace: every result is made again. Skip: the run takes the results that a trusted
// record of an earlier run knows as unchanged and makes the others (see preprocessing_run.h).
//
// Checks. make_plan gives findings: problems keep the plan from running (no output folder, an
// output folder that is a file, nothing to do, a group of lights without any master, a process
// on that needs one that is off, a setting that does not fit or that a run cannot carry out);
// warnings are doubts the run carries out anyway (frames that cannot be read or are of unknown
// kind, a master that fits with a doubt or one that is missing, a group of fewer than 3 lights, a
// group of fewer lights than the defects that recur need, a path longer than the system takes, a
// scale of Local Normalisation too large for the frames, a colour image that a palette asks for
// and the stacks do not give); notes say what may surprise (lights of several exposures in one
// stack, own settings of a group, target or stack that is not there, a reference that is not
// among the target's lights, the stack chosen where a filter has several, the frames a drizzle
// is made from). system_findings adds those that need the file system: the free room, whether
// the output folder can be written, results that exist under Fail.

#pragma once

#include <starbench/calibration.h>
#include <starbench/channels.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/drizzle.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_commands.h>
#include <starbench/frame_review_rules.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>
#include <starbench/plate_solver.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_masters.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/registration.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace starbench::preprocessing {

enum class Severity { problem, warning, note };

[[nodiscard]] std::string_view severity_identifier(Severity severity) noexcept;

/// Where a finding belongs.
enum class PlaceKind {
    /// The frames and their recognition.
    frames,
    /// The masters and their assignment.
    masters,
    /// The settings of a process (Place::process) for a scope.
    process,
    /// The run as a whole: the output folder, existing results, memory.
    run,
};

[[nodiscard]] std::string_view place_kind_identifier(PlaceKind kind) noexcept;

struct Place {
    PlaceKind kind = PlaceKind::run;
    std::optional<ProcessId> process;
    /// The group, target or stack concerned; ScopeKind::all for none.
    Scope scope;

    friend bool operator==(const Place&, const Place&) = default;
};

/// A finding of the checks: a message form of plan_message_forms (preprocessing_report.h), its
/// values for {1}, {2} ..., and its place.
struct Finding {
    Severity severity = Severity::note;
    Place place;
    std::string form;
    std::vector<std::string> values;

    /// The message with its values, in English.
    [[nodiscard]] std::string text() const;

    friend bool operator==(const Finding&, const Finding&) = default;
};

enum class StepKind {
    /// A master from a group of raw frames.
    master,
    /// The calibration of a group of lights, with the cosmetic correction.
    calibration,
    /// The debayering of a group's calibrated lights.
    debayer,
    /// The choice of a target's reference.
    reference,
    /// The registration of a group's lights of a target.
    registration,
    /// The measures and rules of a stack.
    measures,
    /// The integration of a stack.
    integration,
    /// The removal of the line pattern from a group's calibrated lights.
    line_pattern,
    /// The local normalisation of a stack's lights.
    local_normalisation,
    /// The drizzle integration of a stack.
    drizzle,
    /// A colour image of a target.
    colour,
    /// The plate solving of a result.
    plate_solve,
};

[[nodiscard]] std::string_view step_kind_identifier(StepKind kind) noexcept;

struct Step {
    StepKind kind = StepKind::master;
    ProcessId process = ProcessId::masters;
    /// The scope it works on: the group (masters, calibration, debayer, registration), the
    /// target (reference) or the stack (measures, integration).
    Scope scope;
    /// For the user, such as "Master dark: 60 s" or "Integration: M 31 · L".
    std::string title;
    /// The target's key and name (reference, registration, measures, integration).
    std::string target;
    std::string target_name;
    /// The raw frames (master, calibration), the files of the step before (debayer, reference,
    /// registration, measures, integration).
    std::vector<std::filesystem::path> inputs;
    /// The files the step writes: one per input, in their order, for calibration, debayer and
    /// registration; the master or the integration (with its rejection maps) otherwise; none for
    /// the reference and the measures.
    std::vector<std::filesystem::path> outputs;
    /// The folder of the results (calibration, debayer, registration) or the file made.
    std::filesystem::path output;
    /// The room each of the outputs takes on disk, about.
    std::uint64_t bytes_per_output = 0;
    /// The room its temporary files take while it runs, about: the frames a master decodes for
    /// reading by rows (those not of FITS), the first pass of a drizzle with rejection.
    std::uint64_t temporary_bytes = 0;
    /// Steps whose results this one reads.
    std::vector<std::size_t> needs;
    /// Files of the run that nothing reads after this step: removed after it, whatever its
    /// outcome, and at the end of a run that ended before it.
    std::vector<std::filesystem::path> remove_after;
    /// Remarks for the report, such as the doubts of a master.
    std::vector<std::string> notes;

    /// Master: the kind of the frames and how they are combined (with the master to subtract).
    FrameKind frames_kind = FrameKind::light;
    FrameCombinationOptions combination;
    /// The file format of a master or an integration.
    FileFormat format = FileFormat::fits;
    /// Whether a result that exists is replaced (else the step fails).
    bool replace = false;

    /// Calibration.
    CalibrationOptions calibration;
    CalibrationOutput calibration_output;

    /// Debayer.
    DebayerOptions debayer;
    DebayerOutput debayer_output;

    /// Reference and registration: how stars are found, matched and the lights resampled. A
    /// registration whose reference is empty takes the one its target's reference step chose.
    RegistrationOptions registration;
    RegistrationOutput registration_output;
    /// The last registration of a target: the file of the target's registration record.
    std::filesystem::path record;

    /// Measures: the rules, whether per filter, the fewest lights for them and the filter of
    /// each input; nothing is left out where rules is empty.
    std::vector<review::Rule> rules;
    bool per_filter = true;
    std::size_t least_lights = 3;
    std::vector<std::string> filters;
    /// Measures: whether the run of the Preprocessing window stops for a review of the stack
    /// after them (Frame Review's "Review before integrating"; RunStop::continue_review).
    bool review = false;
    /// Local Normalisation and Integration of a stack: its registered lights that are left out by
    /// hand (Arrangement::left_out), whatever the rules keep.
    std::vector<std::filesystem::path> left_out_by_hand;

    /// Integration: its options (the reference frame is set by the run) and its rejection maps
    /// (empty paths for none). With automatic_rejection the run chooses the rejection by the
    /// number of lights it integrates (automatic_integration_rejection).
    IntegrationOptions integration;
    bool automatic_rejection = false;
    std::filesystem::path low_rejection_map;
    std::filesystem::path high_rejection_map;
    std::filesystem::path weights_csv;
    std::map<std::filesystem::path, std::filesystem::path> weighted_copies;
    /// Integration with Debayer's Channels or Both: the files of the stack's red, green and blue
    /// channels (each a channel of the colour stack, bit for bit), and whether the colour stack
    /// (output) is kept beside them.
    std::vector<std::filesystem::path> channel_stacks;
    bool colour_stack = true;
    /// Integration after Local Normalisation (and the local normalisation step): the folder of
    /// the data; empty for the folder of each registered light. normalised says whether the
    /// stack is normalised locally.
    bool normalised = false;
    std::filesystem::path normalisation_folder;
    /// Integration: the exposure of each input in seconds (1 where a light records none), by
    /// which the run tells how much light the stack took.
    std::vector<double> exposures;

    /// Measures: the stars of the weight, where a rule on it is on (measure_weight).
    bool measure_weight = false;
    std::string review_formula;
    StarDetectionOptions detection;

    /// Line pattern: the options of the removal (only the line pattern) and how its results
    /// are written.
    CosmeticCorrectionOptions cosmetic;
    CosmeticOutput cosmetic_output;

    /// Local normalisation: its options, with the folder of the data.
    LocalNormalisationOptions normalisation;

    /// Drizzle: its options, the registered light (as the record names its output) of each of
    /// inputs, in their order, and the file that makes each frame of the record. mosaic says
    /// whether they are the colour mosaics of a colour camera. The output is the drizzled
    /// image, with its weight map where asked for.
    DrizzleOptions drizzle;
    std::vector<std::filesystem::path> registered;
    bool mosaic = false;
    std::filesystem::path weight_map;

    /// Colour: the sources (inputs) with the filter each stands for and the mix; the luminance
    /// stack whose lightness the image takes (luminance ratio), if any. The step's stacks are
    /// those of plan stacks (indices) in the order of the inputs.
    std::vector<ChannelFilter> colour_filters;
    ChannelMix mix;
    std::filesystem::path luminance;
    /// Colour, where the target has several stacks of a filter: for each input, the files of the
    /// stacks of its filter, the planned one (the input, of the most exposure planned) first;
    /// empty for an input that has no others. The run takes the stack whose integration took the
    /// most exposure, the planned one on a tie or where the planned one was not made in the run.
    std::vector<std::vector<std::filesystem::path>> colour_choices;

    /// Plate solve: the result solved (output, which the step writes again) and the settings.
    PlateSolveSettings solving;
};

/// A stack of the plan and its target.
struct PlannedStack {
    Stack stack;
    std::size_t target = 0;
    /// "M 31 · L" or "M 31 · L · 180 s" where the filter has several exposures.
    std::string title;
    /// The name of its files in stacks/ (and drizzled/), without the extension.
    std::string file;
};

struct Plan {
    /// The arrangement as planned, for logs/arrangement.json.
    Arrangement arrangement;
    std::filesystem::path output_folder;
    std::vector<Frame> frames;
    std::vector<Group> groups;
    std::vector<std::vector<Assignment>> assignments;
    std::vector<Target> targets;
    std::vector<PlannedStack> stacks;
    std::vector<Step> steps;
    std::vector<Finding> findings;
    /// The room the files of the run take on disk, about: at the most at any time (with the
    /// temporary files of the step running), and at the end.
    std::uint64_t peak_bytes = 0;
    std::uint64_t final_bytes = 0;

    /// Whether no finding is a problem.
    [[nodiscard]] bool runnable() const;
};

/// The plan of the arrangement with the facts of its frames (read_frames, in its order).
[[nodiscard]] Plan make_plan(const Arrangement& arrangement, const std::vector<Frame>& frames);

/// The room the run needs on disk at its peak, about, with the temporary files of its steps:
/// Plan::peak_bytes, but under Skip without the results it takes (those the journal of the output
/// folder says are taken; without a trusted journal none).
/// system_findings compares it with the free room.
[[nodiscard]] std::uint64_t room_needed(const Plan& plan);

/// The rules of the master assignment (preprocessing_masters.h) for a group, from the effective
/// settings of Calibration for it (its own settings over those of all groups): scaling by the
/// exposure time, the dark optimisation, and whether the dark contains the bias or that is decided
/// from the masters. Own settings that do not fit leave those of all groups.
[[nodiscard]] Rules assignment_rules(const Settings& settings, const Group& group);

/// The findings that need the file system: another run that writes into the output folder (a
/// problem; preprocessing_journal.h), more room needed than is free on the output folder's drive
/// (a problem) or less than a tenth more (a warning), an output folder that cannot be written (a
/// problem; tried with a file that is removed again), results the run would make that exist
/// already while Existing results is Fail (a problem each), and under Skip what the record of an
/// earlier run decides (preprocessing_journal.h).
[[nodiscard]] std::vector<Finding> system_findings(const Plan& plan);

/// The names of what the plan makes of each group of raw frames or lights, by the group's key:
/// "master_dark_60s", "L_180s_2026-11-13", with more of what tells them apart (binning, gain,
/// offset, readout mode, size, then a number) where that is not enough. Unique among the groups.
[[nodiscard]] std::map<std::string, std::string> output_names(const std::vector<Group>& groups);

} // namespace starbench::preprocessing
