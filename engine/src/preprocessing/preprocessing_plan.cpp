// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_plan.h>

#include <starbench/defects.h>
#include <starbench/frame_commands.h>
#include <starbench/preprocessing_journal.h>
#include <starbench/preprocessing_report.h>

#include "preprocessing_journal_detail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <system_error>
#include <utility>

namespace starbench::preprocessing {

namespace {

/// The longest path the system takes, in characters.
#ifdef _WIN32
constexpr std::size_t longest_path = 260;
#else
constexpr std::size_t longest_path = 4096;
#endif

/// The fewest lights of a group or stack below which the plan warns: no rejection works with
/// fewer.
constexpr std::size_t fewest_lights = 3;

std::string safe_name(std::string_view text) {
    std::string name;
    bool gap = false;
    for (const char c : text) {
        const bool kept = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-';
        if (kept) {
            if (gap && !name.empty()) {
                name += '_';
            }
            name += c;
            gap = false;
        } else {
            gap = true;
        }
    }
    return name;
}

std::string lower(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

/// Makes the name unique among used (letter case ignored) by adding a number.
std::string unique_name(const std::string& name, std::set<std::string>& used) {
    std::string unique = name;
    for (int n = 2; used.count(lower(unique)) > 0; ++n) {
        unique = name + "_" + std::to_string(n);
    }
    used.insert(lower(unique));
    return unique;
}

std::string kept_apart_parts(const std::map<std::string, std::string>& kept) {
    std::string parts;
    for (const auto& [keyword, value] : kept) {
        parts += "_" + safe_name(keyword) + "-" + safe_name(value);
    }
    return parts;
}

std::string colour_filters_part(const std::string& filters) {
    return filters.empty() ? std::string() : "_CFA-" + safe_name(filters);
}

/// The parts of a name that tell groups of a kind apart at first.
std::string base_name(const Group& group) {
    std::vector<std::string> parts;
    const FrameKind kind = group.kind.value_or(FrameKind::light);
    const FrameFacts& facts = group.facts;
    if (kind != FrameKind::light) {
        parts.push_back("master_" + std::string(frame_kind_identifier(kind)));
    }
    if (kind == FrameKind::flat || kind == FrameKind::light) {
        const std::string filter = facts.filter ? safe_name(*facts.filter) : std::string();
        parts.push_back(filter.empty() ? std::string("nofilter") : filter);
    }
    if (kind != FrameKind::bias && facts.exposure) {
        parts.push_back(number_text(*facts.exposure) + "s");
    }
    if ((kind == FrameKind::flat || kind == FrameKind::light) && facts.night) {
        parts.push_back(facts.night->text());
    }
    std::string name;
    for (const std::string& part : parts) {
        name += (name.empty() ? "" : "_") + part;
    }
    return name + kept_apart_parts(group.kept_apart) + colour_filters_part(group.colour_filters);
}

/// What else can tell groups apart: binning, gain, offset, readout mode and size.
std::array<std::string, 5> more_parts(const Group& group) {
    const FrameFacts& facts = group.facts;
    std::string binning;
    if (facts.x_binning && facts.y_binning) {
        binning = "bin" + number_text(*facts.x_binning) + "x" + number_text(*facts.y_binning);
    }
    return {binning, facts.gain ? "g" + number_text(*facts.gain) : std::string(),
            facts.offset ? "o" + number_text(*facts.offset) : std::string(),
            safe_name(facts.readout_mode),
            std::to_string(facts.width) + "x" + std::to_string(facts.height)};
}

const char* extension(FileFormat format) { return format == FileFormat::xisf ? ".xisf" : ".fits"; }

/// The format a result of the file takes where none is given: the file's own if it is FITS or
/// XISF, FITS otherwise.
FileFormat own_format(const std::filesystem::path& path) {
    const auto format = format_from_extension(path);
    return format && *format == FileFormat::xisf ? FileFormat::xisf : FileFormat::fits;
}

/// A result's path as the engine's functions name it: the input's stem, the suffix, the
/// extension of the format.
std::filesystem::path result_path(const std::filesystem::path& input,
                                  const std::filesystem::path& directory, std::string_view suffix,
                                  const std::optional<FileFormat>& format) {
    std::filesystem::path name = input.stem();
    name += std::filesystem::path(std::u8string(suffix.begin(), suffix.end()));
    name += extension(format.value_or(own_format(input)));
    return directory / name;
}

/// The room a frame of the facts takes as 32-bit floating point, with channels channels.
std::uint64_t frame_bytes(const FrameFacts& facts, std::size_t channels) {
    return static_cast<std::uint64_t>(facts.width) * facts.height *
           std::max<std::size_t>(1, channels) * sizeof(float);
}

/// The exposure of a light in seconds, 1 where it records none: what a stack's light is told by.
double exposure_of(const Frame& light) {
    return light.facts && light.facts->exposure ? *light.facts->exposure : 1.0;
}

std::string kind_word(FrameKind kind) {
    switch (kind) {
    case FrameKind::bias:
        return "bias";
    case FrameKind::dark:
        return "dark";
    case FrameKind::flat:
        return "flat";
    case FrameKind::light:
        break;
    }
    return "light";
}

std::string role_word(Role role) {
    switch (role) {
    case Role::subtract:
        return "master to subtract";
    case Role::dark:
        return "master dark";
    case Role::flat:
        return "master flat";
    case Role::bias:
        return "master bias";
    }
    return "master";
}

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

/// The room the files of the plan take on disk, about, at the most at any time (with the
/// temporary files of the step running) and at the end: the outputs the run writes (written says
/// which of a step; one that writes none has no temporary files), less those removed after the
/// steps that last read them.
std::pair<std::uint64_t, std::uint64_t>
room_of(const Plan& plan,
        const std::function<bool(std::size_t, const std::filesystem::path&)>& written) {
    std::map<std::filesystem::path, std::uint64_t> sizes;
    std::uint64_t alive = 0;
    std::uint64_t peak = 0;
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const Step& step = plan.steps[i];
        // A step that writes none of its outputs takes them and has no temporary files.
        bool writes = false;
        for (const std::filesystem::path& file : step.outputs) {
            const bool writing = written(i, file);
            writes = writes || writing;
            if (sizes.count(file) == 0) {
                const std::uint64_t bytes = writing ? step.bytes_per_output : 0;
                sizes[file] = bytes;
                alive += bytes;
            }
        }
        peak = std::max(peak, alive + (writes ? step.temporary_bytes : 0));
        for (const std::filesystem::path& file : step.remove_after) {
            if (const auto found = sizes.find(file); found != sizes.end()) {
                alive -= found->second;
                sizes.erase(found);
            }
        }
    }
    return {peak, alive};
}

/// The context of making a plan.
class Planner {
  public:
    Planner(const Arrangement& arrangement, const std::vector<Frame>& frames)
        : arrangement_(arrangement), settings_(arrangement.settings) {
        plan_.arrangement = arrangement;
        plan_.frames = frames;
        // Absolute, so that the files of the plan and those of the journal are of one form.
        plan_.output_folder = output_folder_path(arrangement.output_folder);
        output_ = plan_.output_folder;
    }

    Plan make() {
        check_output();
        if (arrangement_.run.memory_budget &&
            !memory_budget_fits(*arrangement_.run.memory_budget)) {
            problem({PlaceKind::run, std::nullopt, {}},
                    "The memory budget of {1} lies outside what a run takes ({2} to {3} MiB).",
                    {bytes_text(*arrangement_.run.memory_budget),
                     std::to_string(smallest_memory_mib), std::to_string(largest_memory_mib)});
        }
        plan_.groups = group_frames(plan_.frames, arrangement_.grouping);
        check_frames();
        std::vector<Rules> rules;
        for (const Group& group : plan_.groups) {
            rules.push_back(assignment_rules(settings_, group));
        }
        // A group of raw frames whose Masters is off gives no master to assign.
        std::vector<Group> offered = plan_.groups;
        for (std::size_t g = 0; g < offered.size(); ++g) {
            if (raw_master_group(offered[g]) && !masters_on(offered[g])) {
                offered[g].frames.clear();
            }
        }
        plan_.assignments =
            assign_masters_by_group(offered, plan_.frames, rules, arrangement_.choices);
        names_ = output_names(plan_.groups);
        assign_overscan();
        add_masters();
        add_calibration();
        add_alignment();
        check_review();
        check_own_settings();
        check_paths();
        plan_removal();
        estimate_room();
        if (plan_.steps.empty()) {
            problem({PlaceKind::frames, std::nullopt, {}}, "There is nothing to do: add frames.",
                    {});
        }
        return std::move(plan_);
    }

  private:
    void add(Severity severity, Place place, std::string form, std::vector<std::string> values) {
        Finding finding{severity, std::move(place), std::move(form), std::move(values)};
        if (std::find(plan_.findings.begin(), plan_.findings.end(), finding) ==
            plan_.findings.end()) {
            plan_.findings.push_back(std::move(finding));
        }
    }
    void problem(Place place, std::string form, std::vector<std::string> values) {
        add(Severity::problem, std::move(place), std::move(form), std::move(values));
    }
    void warning(Place place, std::string form, std::vector<std::string> values) {
        add(Severity::warning, std::move(place), std::move(form), std::move(values));
    }
    void note(Place place, std::string form, std::vector<std::string> values) {
        add(Severity::note, std::move(place), std::move(form), std::move(values));
    }

    static Place at(ProcessId process, Scope scope = {}) {
        return Place{PlaceKind::process, process, std::move(scope)};
    }

    /// The notes of the review before integrating: where it is on, which run stops for it, and
    /// the lights left out by hand that are in no stack.
    void check_review() {
        if (reviewed_stacks_ > 0) {
            note(at(ProcessId::frame_review),
                 "Review before integrating is on for {1} stack(s): the run of the Preprocessing "
                 "window stops for their review before local normalisation and integration; the "
                 "command line, Python and assistants do not stop and integrate the lights the "
                 "rules keep.",
                 {std::to_string(reviewed_stacks_)});
        }
        std::vector<std::string> unused;
        for (const std::string& light : arrangement_.left_out) {
            if (left_out_used_.count(light) == 0) {
                unused.push_back(light);
            }
        }
        if (!unused.empty()) {
            note({PlaceKind::frames, std::nullopt, {}},
                 "{1} light(s) left out by hand are in no stack of the plan, such as {2}; they "
                 "change nothing.",
                 {std::to_string(unused.size()), unused.front()});
        }
    }

    /// The effective settings, or none with a problem where an own setting does not fit.
    std::optional<ParameterSet> settings_for(ProcessId process, const std::vector<Scope>& scopes,
                                             const std::string& title) {
        try {
            auto parameters = effective(settings_.of(process), scopes);
            if ((process == ProcessId::frame_review &&
                 !parameters.text("weight_formula").empty()) ||
                ((process == ProcessId::integration || process == ProcessId::drizzle_integration) &&
                 parameters.choice("weights") == "formula")) {
                (void)WeightFormula(parameters.text("weight_formula"));
            }
            return parameters;
        } catch (const ParameterError& error) {
            problem(at(process, scopes.empty() ? Scope{} : scopes.back()),
                    "{1}: the setting {2} does not fit: {3}",
                    {title, error.parameter(), error.problem()});
            return std::nullopt;
        }
    }

    bool on(ProcessId process, const std::vector<Scope>& scopes) const {
        return effective_on(settings_.of(process), scopes);
    }

    /// A group of raw bias, dark or flat frames, of which Masters makes a master.
    static bool raw_master_group(const Group& group) {
        return group.readable && !group.master &&
               (group.kind == FrameKind::bias || group.kind == FrameKind::dark ||
                group.kind == FrameKind::flat);
    }

    bool masters_on(const Group& group) const {
        return on(ProcessId::masters,
                  {Scope{ScopeKind::kind, std::string(frame_kind_identifier(*group.kind))},
                   Scope{ScopeKind::group, group.key}});
    }

    /// The label of a process, as the findings name it.
    static std::string label_of(ProcessId process) {
        return std::string(process_declaration(process).label);
    }

    std::optional<FileFormat> format() const { return arrangement_.run.format; }
    bool replace() const { return arrangement_.run.existing == ExistingResults::replace; }

    void check_output() {
        if (arrangement_.output_folder.empty()) {
            problem({PlaceKind::run, std::nullopt, {}}, "Choose an output folder.", {});
        } else {
            std::error_code error;
            if (std::filesystem::exists(output_, error) &&
                !std::filesystem::is_directory(output_, error)) {
                problem({PlaceKind::run, std::nullopt, {}}, "The output folder {1} is a file.",
                        {arrangement_.output_folder});
            }
        }
    }

    void check_frames() {
        for (const Group& group : plan_.groups) {
            if (!group.readable) {
                warning({PlaceKind::frames, std::nullopt, {}},
                        "{1} file(s) cannot be read and are left out.",
                        {std::to_string(group.frames.size())});
            } else if (!group.kind) {
                warning({PlaceKind::frames, std::nullopt, {}},
                        "{1} file(s) are of unknown kind and are left out.",
                        {std::to_string(group.frames.size())});
            }
        }
        // Masters often hold their rejection maps as further images.
        const auto several =
            std::count_if(plan_.frames.begin(), plan_.frames.end(), [](const Frame& frame) {
                return frame.facts && frame.kind() && !frame.master() &&
                       frame.facts->image_count > 1;
            });
        if (several > 0) {
            warning({PlaceKind::frames, std::nullopt, {}},
                    "{1} file(s) hold several images; only the first image of each is used.",
                    {std::to_string(several)});
        }
    }

    std::string title_of(const Group& group) const { return group_title(group, plan_.frames); }

    /// The master a step of the plan makes or the file the user gave, for an assignment's
    /// master; adds the step that makes it to needs.
    std::optional<std::filesystem::path> master_path(const std::string& id,
                                                     std::vector<std::size_t>& needs) const {
        if (id.rfind("file:", 0) == 0) {
            const std::string path = id.substr(5);
            return std::filesystem::path(std::u8string(path.begin(), path.end()));
        }
        if (const auto made = made_.find(id); made != made_.end()) {
            if (std::find(needs.begin(), needs.end(), made->second) == needs.end()) {
                needs.push_back(made->second);
            }
            return plan_.steps[made->second].output;
        }
        return std::nullopt;
    }

    // A flat may itself consume a bias or flat-dark. Pass the light group's settings
    // through both assignments. A shared master must have one unambiguous correction.
    void assign_overscan() {
        for (const auto kind : {FrameKind::light, FrameKind::flat}) {
            for (std::size_t i = 0; i < plan_.assignments.size(); ++i) {
                const auto& group = plan_.groups[i];
                if (group.kind != kind || group.master || !group.readable) {
                    continue;
                }
                const Scope scope{ScopeKind::group, group.key};
                if (kind == FrameKind::light && !on(ProcessId::calibration, {scope})) {
                    continue;
                }
                const auto inherited = kind == FrameKind::flat
                                           ? corrections_.find(master_id(group, plan_.frames))
                                           : corrections_.end();
                const std::string text =
                    inherited != corrections_.end() ? inherited->second : correction_for(scope);
                for (const auto& match : plan_.assignments[i]) {
                    if (match.master.empty() || match.fit == Fit::unused ||
                        match.fit == Fit::missing) {
                        continue;
                    }
                    const auto [it, inserted] = corrections_.emplace(match.master, text);
                    if (!inserted && it->second != text) {
                        problem(at(ProcessId::calibration, scope),
                                "Groups sharing a master need the same overscan regions.", {});
                    }
                }
            }
        }
    }

    std::string correction_for(const Scope& scope) {
        try {
            return overscan_text(parse_overscan(
                effective(settings_.of(ProcessId::calibration), {scope}).text("overscan")));
        } catch (const ParameterError& error) {
            problem(at(ProcessId::calibration, scope), "{1}: the setting {2} does not fit: {3}",
                    {"Calibration", error.parameter(), error.problem()});
            return {};
        }
    }

    std::map<std::string, std::string> corrections_;

    void add_master(std::size_t index) {
        const Group& group = plan_.groups[index];
        const FrameKind kind = *group.kind;
        const std::string title = "Master " + kind_word(kind) + ": " + title_of(group);
        const std::vector<Scope> scopes{
            Scope{ScopeKind::kind, std::string(frame_kind_identifier(kind))},
            Scope{ScopeKind::group, group.key}};
        const auto parameters = settings_for(ProcessId::masters, scopes, title);
        if (!parameters) {
            return;
        }
        Step step;
        step.kind = StepKind::master;
        step.process = ProcessId::masters;
        step.scope = scopes.back();
        step.title = title;
        step.frames_kind = kind;
        for (const std::size_t frame : group.frames) {
            const std::string& path = plan_.frames[frame].path;
            step.inputs.emplace_back(std::u8string(path.begin(), path.end()));
        }
        const FileFormat own =
            group.facts.format == FileFormat::xisf ? FileFormat::xisf : FileFormat::fits;
        step.format = format().value_or(own);
        step.replace = replace();
        step.output = output_ / "masters" / (names_.at(group.key) + extension(step.format));
        step.outputs = {step.output};
        step.bytes_per_output = frame_bytes(group.facts, group.facts.channels);
        // Frames that are not FITS may not be read by rows: decoded, each as 32-bit samples.
        for (const std::size_t frame : group.frames) {
            const auto& facts = plan_.frames[frame].facts;
            if (facts && facts->format != FileFormat::fits) {
                step.temporary_bytes += frame_bytes(*facts, facts->channels);
            }
        }
        step.combination = masters_options(*parameters);
        const auto correction = corrections_.find(master_id(group, plan_.frames));
        step.combination.overscan =
            correction != corrections_.end() ? correction->second : correction_for(step.scope);
        if (const auto scan = parse_overscan(step.combination.overscan)) {
            if (!overscan_corrected_size(*scan, group.facts.width, group.facts.height,
                                         group.facts.format == FileFormat::raw)) {
                problem(at(ProcessId::masters, step.scope), "{1}: overscan lies outside the frame.",
                        {title});
            }
            step.temporary_bytes = step.bytes_per_output * step.inputs.size();
        }
        step.combination.normalisation =
            kind == FrameKind::flat ? FrameNormalisation::multiplicative : FrameNormalisation::none;
        step.combination.memory_budget = arrangement_.run.memory();
        if (kind == FrameKind::flat && index < plan_.assignments.size()) {
            for (const Assignment& assignment : plan_.assignments[index]) {
                for (const Remark& remark : assignment.remarks) {
                    step.notes.push_back(role_word(assignment.role) + ": " +
                                         remark_text(remark, plan_.groups, plan_.frames));
                }
                if (assignment.role == Role::subtract && !assignment.master.empty() &&
                    assignment.fit != Fit::unused) {
                    step.combination.subtract = master_path(assignment.master, step.needs);
                }
            }
        }
        made_.emplace(master_id(group, plan_.frames), plan_.steps.size());
        plan_.steps.push_back(std::move(step));
    }

    void add_masters() {
        // The darks subtracted from flats first, then the others: the order of the steps.
        std::set<std::string> flat_darks;
        for (std::size_t g = 0; g < plan_.groups.size() && g < plan_.assignments.size(); ++g) {
            for (const Assignment& assignment : plan_.assignments[g]) {
                if (assignment.role == Role::subtract && !assignment.master.empty()) {
                    flat_darks.insert(assignment.master);
                }
            }
        }
        const auto raw = [&](const Group& group, FrameKind kind) {
            if (!raw_master_group(group) || group.kind != kind) {
                return false;
            }
            if (!masters_on(group)) {
                note(at(ProcessId::masters, Scope{ScopeKind::group, group.key}),
                     "{1} is not made: Masters is off for these frames.",
                     {"Master " + kind_word(kind) + ": " + title_of(group)});
                return false;
            }
            return true;
        };
        for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
            if (raw(plan_.groups[g], FrameKind::bias)) {
                add_master(g);
            }
        }
        for (const bool of_flats : {true, false}) {
            for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
                const Group& group = plan_.groups[g];
                if (raw(group, FrameKind::dark) &&
                    (flat_darks.count(master_id(group, plan_.frames)) > 0) == of_flats) {
                    add_master(g);
                }
            }
        }
        for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
            if (raw(plan_.groups[g], FrameKind::flat)) {
                add_master(g);
            }
        }
    }

    /// The calibration options of a group: those of Calibration with the masters, and Cosmetic
    /// Correction inside where it is on.
    std::optional<CalibrationOptions>
    calibration_of(const Group& group, std::size_t index, Step& step,
                   std::optional<LinePatternOptions>& line_pattern,
                   CosmeticOutput& line_pattern_output) {
        const std::string title = "Lights " + title_of(group);
        const std::vector<Scope> scopes{Scope{ScopeKind::group, group.key}};
        const auto parameters = settings_for(ProcessId::calibration, scopes, title);
        if (!parameters) {
            return std::nullopt;
        }
        CalibrationFiles files;
        std::optional<bool> dark_fits;
        if (index < plan_.assignments.size()) {
            for (const Assignment& assignment : plan_.assignments[index]) {
                const std::string role = role_word(assignment.role);
                std::string remarks;
                for (const Remark& remark : assignment.remarks) {
                    const std::string text = remark_text(remark, plan_.groups, plan_.frames);
                    step.notes.push_back(role + ": " + text);
                    remarks += (remarks.empty() ? "" : "; ") + text;
                }
                if (assignment.fit == Fit::doubtful) {
                    warning({PlaceKind::masters, std::nullopt, scopes.back()},
                            "{1}: the {2} fits with a doubt: {3}.", {title, role, remarks});
                } else if (assignment.fit == Fit::missing) {
                    warning({PlaceKind::masters, std::nullopt, scopes.back()},
                            "{1}: no {2} fits: {3}.", {title, role, remarks});
                }
                if (assignment.master.empty() || assignment.fit == Fit::unused ||
                    assignment.fit == Fit::missing) {
                    continue;
                }
                const auto path = master_path(assignment.master, step.needs);
                if (assignment.role == Role::dark) {
                    files.master_dark = path;
                    if (assignment.dark) {
                        dark_fits = assignment.dark->fits();
                    }
                } else if (assignment.role == Role::flat) {
                    files.master_flat = path;
                } else if (assignment.role == Role::bias) {
                    files.master_bias = path;
                }
            }
        }
        if (!files.master_dark && !files.master_flat && !files.master_bias) {
            problem({PlaceKind::masters, std::nullopt, scopes.back()},
                    "{1}: no master to calibrate them with.", {title});
            return std::nullopt;
        }
        CalibrationOptions options;
        try {
            options = calibration_options(*parameters, files);
        } catch (const ParameterError& error) {
            problem(at(ProcessId::calibration, scopes.back()),
                    "{1}: the setting {2} does not fit: {3}",
                    {title, error.parameter(), error.problem()});
            return std::nullopt;
        }
        options.dark_fits = dark_fits;
        if (on(ProcessId::cosmetic_correction, scopes)) {
            const auto cosmetic = settings_for(ProcessId::cosmetic_correction, scopes, title);
            if (!cosmetic) {
                return std::nullopt;
            }
            CosmeticCorrectionOptions correction = cosmetic_correction_options(*cosmetic);
            correction.master_dark = options.master_dark;
            if (correction.line_pattern) {
                // Removed by a step of its own after the calibration (see the top of the
                // header): the calibration refuses it within its run.
                line_pattern = *correction.line_pattern;
                line_pattern_output = cosmetic_correction_output(*cosmetic);
                correction.line_pattern.reset();
            }
            if (correction.series && group.frames.size() < fewest_series_frames) {
                warning(at(ProcessId::cosmetic_correction, scopes.back()),
                        "{1}: {2} lights are fewer than the {3} that the defects that recur "
                        "need; none are looked for.",
                        {title, std::to_string(group.frames.size()),
                         std::to_string(fewest_series_frames)});
            }
            options.cosmetic_correction = std::move(correction);
            options.defect_map.reset();
            options.detect_defects = false;
            options.series_defects = false;
        }
        check_settings_in_run(ProcessId::calibration, scopes.back(), title, *parameters);
        return options;
    }

    /// Warns of settings of a group's step that are not at their defaults and have no effect in a
    /// run (settings_in_run): at the group for its own settings, else once for all groups.
    void check_settings_in_run(ProcessId process, const Scope& scope, const std::string& title,
                               const ParameterSet& parameters) {
        const OwnSettings* own = settings_.of(process).find_own(scope);
        for (const SettingInRun& setting : settings_in_run(process)) {
            const std::string identifier(setting.parameter);
            const ParameterDeclaration* declared =
                parameters.declaration().find_parameter(identifier);
            if (setting.warning.empty() || declared == nullptr ||
                parameters.value(identifier) == declared->default_value() ||
                (setting.with_cosmetic_correction &&
                 !on(ProcessId::cosmetic_correction, {scope}))) {
                continue;
            }
            if (own != nullptr && own->values.contains(identifier)) {
                warning(at(process, scope), std::string(setting.warning), {title, identifier});
            } else {
                warning(at(process), std::string(setting.warning), {label_of(process), identifier});
            }
        }
    }

    void add_calibration() {
        for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
            const Group& group = plan_.groups[g];
            if (!group.readable || group.kind != FrameKind::light) {
                continue;
            }
            const std::vector<Scope> group_scope{Scope{ScopeKind::group, group.key}};
            if (!on(ProcessId::calibration, group_scope)) {
                add_uncalibrated(g);
                continue;
            }
            Step step;
            step.kind = StepKind::calibration;
            step.process = ProcessId::calibration;
            step.scope = Scope{ScopeKind::group, group.key};
            step.title = "Calibration: " + title_of(group);
            std::optional<LinePatternOptions> line_pattern;
            CosmeticOutput line_pattern_output;
            const auto options = calibration_of(group, g, step, line_pattern, line_pattern_output);
            if (!options) {
                continue;
            }
            if (group.frames.size() < fewest_lights) {
                warning(at(ProcessId::calibration, step.scope),
                        "Lights {1}: only {2} light(s); rejection needs at least {3}.",
                        {title_of(group), std::to_string(group.frames.size()),
                         std::to_string(fewest_lights)});
            }
            step.calibration = *options;
            step.output = output_ / "calibrated" / names_.at(group.key);
            step.calibration_output.directory = step.output;
            step.calibration_output.format = format();
            step.calibration_output.existing =
                replace() ? ExistingResults::replace : ExistingResults::fail;
            step.calibration_output.memory_budget = arrangement_.run.memory();
            step.bytes_per_output = frame_bytes(group.facts, group.facts.channels);
            std::sort(step.needs.begin(), step.needs.end());
            for (const std::size_t frame : group.frames) {
                const std::string& path = plan_.frames[frame].path;
                const std::filesystem::path input(std::u8string(path.begin(), path.end()));
                step.inputs.push_back(input);
                step.outputs.push_back(calibration_result_path(input, step.calibration_output));
                lights_[frame] = step.outputs.back();
                made_by_[frame] = plan_.steps.size();
            }
            calibrated_groups_.push_back(g);
            plan_.steps.push_back(std::move(step));
            if (line_pattern) {
                add_line_pattern(g, *line_pattern, line_pattern_output);
            }
            for (const std::size_t frame : group.frames) {
                mosaics_[frame] = lights_.at(frame);
            }
            add_debayer(g);
        }
    }

    /// A group of lights whose Calibration is off: its lights go on as they are, registered (and
    /// debayered) from their own files. Cosmetic Correction works within the calibration and
    /// cannot be on without it.
    void add_uncalibrated(std::size_t index) {
        const Group& group = plan_.groups[index];
        const std::vector<Scope> scopes{Scope{ScopeKind::group, group.key}};
        if (on(ProcessId::cosmetic_correction, scopes)) {
            needs_off(ProcessId::cosmetic_correction, ProcessId::calibration, scopes.back(),
                      "Lights " + title_of(group));
            return;
        }
        note(at(ProcessId::calibration, scopes.back()),
             "The lights {1} are not calibrated: Calibration is off for them.", {title_of(group)});
        for (const std::size_t frame : group.frames) {
            const std::string& path = plan_.frames[frame].path;
            lights_[frame] = std::filesystem::path(std::u8string(path.begin(), path.end()));
            mosaics_[frame] = lights_.at(frame);
        }
        calibrated_groups_.push_back(index);
        add_debayer(index);
    }

    /// A process that is on for a scope needs another that is off for it: a problem. Where the
    /// other is off for all and has no own switch of the scope, the problem is the one of all.
    void needs_off(ProcessId process, ProcessId needed, const Scope& scope,
                   const std::string& title) {
        const ProcessSettings& other = settings_.of(needed);
        const bool own = std::any_of(other.own.begin(), other.own.end(), [&](const OwnSettings& o) {
            return o.on.has_value() && o.scope == scope;
        });
        if (!other.on && !own && needed == ProcessId::integration) {
            problem(at(process), "{1} needs Integration, which is off.", {label_of(process)});
            return;
        }
        if (!other.on && !own && needed == ProcessId::star_alignment &&
            process == ProcessId::integration) {
            problem(at(ProcessId::integration), "Integration needs Star Alignment, which is off.",
                    {});
            return;
        }
        problem(at(process, scope), "{1} needs {2}, which is off for {3}.",
                {label_of(process), label_of(needed), title});
    }

    /// The step that writes the current file of a light (calibration, line pattern or debayer);
    /// none for a light that goes on as it is.
    std::optional<std::size_t> producer_of(std::size_t frame) const {
        const auto found = made_by_.find(frame);
        return found == made_by_.end() ? std::nullopt : std::optional<std::size_t>(found->second);
    }

    /// Adds the step that writes the light's current file to needs, once.
    void need_producer(std::size_t frame, std::vector<std::size_t>& needs) const {
        if (const auto producer = producer_of(frame);
            producer && std::find(needs.begin(), needs.end(), *producer) == needs.end()) {
            needs.push_back(*producer);
        }
    }

    /// The removal of the line pattern from the group's calibrated lights, into their folder
    /// with the suffix _cc.
    void add_line_pattern(std::size_t index, const LinePatternOptions& options,
                          const CosmeticOutput& output) {
        const Group& group = plan_.groups[index];
        const std::size_t calibration = plan_.steps.size() - 1;
        Step step;
        step.kind = StepKind::line_pattern;
        step.process = ProcessId::cosmetic_correction;
        step.scope = Scope{ScopeKind::group, group.key};
        step.title = "Line Pattern: " + title_of(group);
        step.cosmetic.detect = false;
        step.cosmetic.series = false;
        step.cosmetic.line_pattern = options;
        step.cosmetic_output = output;
        step.output = plan_.steps[calibration].output;
        step.cosmetic_output.directory = step.output;
        step.cosmetic_output.suffix = "_cc";
        step.cosmetic_output.format = format();
        step.cosmetic_output.overwrite = replace();
        step.cosmetic_output.stop_on_error = false;
        step.cosmetic_output.memory_budget = arrangement_.run.memory();
        step.bytes_per_output = frame_bytes(group.facts, group.facts.channels);
        step.needs.push_back(calibration);
        for (const std::size_t frame : group.frames) {
            const std::filesystem::path& calibrated = lights_.at(frame);
            step.inputs.push_back(calibrated);
            step.outputs.push_back(cosmetic_output_path(calibrated, step.cosmetic_output));
            lights_[frame] = step.outputs.back();
            made_by_[frame] = plan_.steps.size();
        }
        plan_.steps.push_back(std::move(step));
    }

    void add_debayer(std::size_t index) {
        const Group& group = plan_.groups[index];
        const bool unknown = !group.facts.unknown_cfa_pattern.empty();
        const bool colour =
            (!group.facts.cfa_pattern.empty() || unknown) && group.facts.channels <= 1;
        if (!colour) {
            return;
        }
        const std::vector<Scope> scopes{Scope{ScopeKind::group, group.key}};
        const std::string title = "Debayer: " + title_of(group);
        if (!on(ProcessId::debayer, scopes)) {
            warning(at(ProcessId::debayer, scopes.back()),
                    "The lights {1} are of a colour camera and are not debayered: registration "
                    "mixes the colours of their filters, and their integration is grey.",
                    {title_of(group)});
            return;
        }
        if (unknown) {
            problem(at(ProcessId::debayer, scopes.back()),
                    "The lights {1} have a pattern of colour filters that Debayer does not know, "
                    "such as X-Trans ({2}). With Debayer off for them, they give a grey image "
                    "without their colours.",
                    {title_of(group), group.facts.unknown_cfa_pattern});
            return;
        }
        const auto parameters = settings_for(ProcessId::debayer, scopes, title);
        if (!parameters) {
            return;
        }
        check_settings_in_run(ProcessId::debayer, scopes.back(), title, *parameters);
        Step step;
        step.kind = StepKind::debayer;
        step.process = ProcessId::debayer;
        step.scope = scopes.back();
        step.title = title;
        step.debayer = debayer_options(*parameters);
        step.debayer_output = debayer_output(*parameters);
        // The registration needs the colour images; Channels and Both make the stacks' channels
        // (see the top of the header).
        channel_output_[index] = step.debayer_output.kind;
        superpixel_[index] = step.debayer.method == DebayerMethod::superpixel;
        step.debayer_output.kind = DebayerOutputKind::colour;
        step.output = output_ / "debayered" / names_.at(group.key);
        step.debayer_output.directory = step.output;
        step.debayer_output.format = format();
        step.debayer_output.overwrite = replace();
        step.debayer_output.stop_on_error = false;
        step.debayer_output.memory_budget = arrangement_.run.memory();
        step.bytes_per_output = frame_bytes(group.facts, 3);
        for (const std::size_t frame : group.frames) {
            need_producer(frame, step.needs);
        }
        std::sort(step.needs.begin(), step.needs.end());
        for (const std::size_t frame : group.frames) {
            const std::filesystem::path& calibrated = lights_.at(frame);
            step.inputs.push_back(calibrated);
            step.outputs.push_back(debayer_output_paths(calibrated, step.debayer_output).front());
            lights_[frame] = step.outputs.back();
            made_by_[frame] = plan_.steps.size();
        }
        plan_.steps.push_back(std::move(step));
    }

    void add_alignment() {
        if (calibrated_groups_.empty()) {
            return;
        }
        plan_.targets =
            find_targets(plan_.groups, plan_.frames, arrangement_.targets, calibrated_groups_);
        std::set<std::string> target_files;
        std::set<std::string> stack_files;
        for (std::size_t t = 0; t < plan_.targets.size(); ++t) {
            const Target& target = plan_.targets[t];
            const std::string name = target.name.empty() ? std::string("unnamed") : target.name;
            const std::string part = unique_name(
                safe_name(name).empty() ? std::string("unnamed") : safe_name(name), target_files);
            const Scope scope{ScopeKind::target, target.key};
            const std::size_t first = plan_.stacks.size();
            if (!on(ProcessId::star_alignment, {scope})) {
                // Not registered: nothing of the target after its calibration is made, and
                // what is on for it needs Star Alignment or Integration.
                add_stacks(t, name, part, stack_files, false);
                check_target_needs(t, name, first);
                continue;
            }
            if (!add_registration(t, name, part)) {
                continue;
            }
            add_stacks(t, name, part, stack_files, true);
            add_colour_images(t, name, part, first);
            add_plate_solving(t, name, first);
            check_target_needs(t, name, first);
        }
    }

    /// Combine Channels and Plate Solve on for a target whose Integration is off for every stack:
    /// a problem each.
    void check_target_needs(std::size_t index, const std::string& name, std::size_t first) {
        for (std::size_t s = first; s < plan_.stacks.size(); ++s) {
            if (on(ProcessId::integration, {Scope{ScopeKind::stack, plan_.stacks[s].stack.key}})) {
                // Integrated, or kept from it by a problem of its own.
                return;
            }
        }
        const Scope scope{ScopeKind::target, plan_.targets[index].key};
        for (const ProcessId process : {ProcessId::combine_channels, ProcessId::plate_solve}) {
            if (on(process, {scope})) {
                needs_off(process, ProcessId::integration, scope, name);
            }
        }
    }

    /// The reference and registration steps of a target; false where none could be made.
    bool add_registration(std::size_t index, const std::string& name, const std::string& part) {
        const Target& target = plan_.targets[index];
        const std::vector<Scope> scopes{Scope{ScopeKind::target, target.key}};
        const auto parameters =
            settings_for(ProcessId::star_alignment, scopes, "Star Alignment of " + name);
        if (!parameters) {
            return false;
        }
        RegistrationOptions options = star_alignment_options(*parameters);
        options.reference.reset();
        detection_[target.key] = options.detection;
        RegistrationOutput output = star_alignment_output(*parameters);
        output.format = format();
        output.overwrite = replace();
        output.stop_on_error = false;
        output.memory_budget = arrangement_.run.memory();
        output.write_images = true;
        const bool keeps_record = !output.record.empty();
        output.record.clear();
        std::filesystem::path fixed;
        std::optional<std::size_t> fixed_by;
        if (const auto choice = arrangement_.references.find(target.key);
            choice != arrangement_.references.end()) {
            const auto found =
                std::find_if(target.frames.begin(), target.frames.end(), [&](std::size_t frame) {
                    return plan_.frames[frame].path == choice->second;
                });
            if (found != target.frames.end() && lights_.count(*found) > 0) {
                fixed = lights_.at(*found);
                fixed_by = producer_of(*found);
            } else {
                note(at(ProcessId::star_alignment, scopes.back()),
                     "The reference chosen for {1}, {2}, is not among its lights; the light of the "
                     "sharpest stars is chosen in the run.",
                     {name, choice->second});
            }
        }
        std::vector<std::filesystem::path> inputs;
        std::vector<std::size_t> producers;
        for (const std::size_t frame : target.frames) {
            if (lights_.count(frame) == 0) {
                continue;
            }
            inputs.push_back(lights_.at(frame));
            need_producer(frame, producers);
        }
        if (inputs.empty()) {
            return false;
        }
        std::sort(producers.begin(), producers.end());
        std::optional<std::size_t> reference_step;
        if (fixed.empty()) {
            Step step;
            step.kind = StepKind::reference;
            step.process = ProcessId::star_alignment;
            step.scope = scopes.back();
            step.title = "Reference of " + name;
            step.target = target.key;
            step.target_name = name;
            step.inputs = inputs;
            step.needs = producers;
            step.registration = options;
            step.registration_output = output;
            reference_step = plan_.steps.size();
            plan_.steps.push_back(std::move(step));
        }
        std::optional<std::size_t> last;
        for (const std::size_t g : target.groups) {
            const Group& group = plan_.groups[g];
            Step step;
            step.kind = StepKind::registration;
            step.process = ProcessId::star_alignment;
            step.scope = Scope{ScopeKind::group, group.key};
            step.title = "Star Alignment: " + name + " · " + title_of(group);
            step.target = target.key;
            step.target_name = name;
            step.registration = options;
            step.registration.reference =
                fixed.empty() ? std::nullopt : std::optional<std::filesystem::path>(fixed);
            step.registration_output = output;
            step.output = output_ / "registered" / part / names_.at(group.key);
            step.registration_output.directory = step.output;
            if (reference_step || fixed_by) {
                step.needs.push_back(reference_step ? *reference_step : *fixed_by);
            }
            const bool colour = !group.facts.cfa_pattern.empty() && group.facts.channels <= 1 &&
                                on(ProcessId::debayer, {Scope{ScopeKind::group, group.key}});
            step.bytes_per_output = frame_bytes(group.facts, colour ? 3 : group.facts.channels);
            for (const std::size_t frame : target.frames) {
                if (std::find(group.frames.begin(), group.frames.end(), frame) ==
                        group.frames.end() ||
                    lights_.count(frame) == 0) {
                    continue;
                }
                const std::filesystem::path& input = lights_.at(frame);
                step.inputs.push_back(input);
                registration_input_[frame] = input;
                step.outputs.push_back(
                    result_path(input, step.output, output.suffix, output.format));
                registered_[frame] = step.outputs.back();
                registered_by_[frame] = plan_.steps.size();
                need_producer(frame, step.needs);
            }
            if (step.inputs.empty()) {
                continue;
            }
            std::sort(step.needs.begin(), step.needs.end());
            last = plan_.steps.size();
            plan_.steps.push_back(std::move(step));
        }
        if (last && keeps_record) {
            plan_.steps[*last].record = output_ / "registered" / part / star_alignment_record_file;
        }
        return last.has_value();
    }

    /// The stacks of a target; with aligned, their steps.
    void add_stacks(std::size_t index, const std::string& name, const std::string& part,
                    std::set<std::string>& stack_files, bool aligned) {
        const Target& target = plan_.targets[index];
        const std::vector<Stack> stacks = find_stacks(target, plan_.frames, arrangement_.grouping);
        for (const Stack& stack : stacks) {
            const bool several =
                std::count_if(stacks.begin(), stacks.end(), [&](const Stack& other) {
                    return lower(other.filter) == lower(stack.filter);
                }) > 1;
            std::string what = stack.filter.empty() ? std::string("no filter") : stack.filter;
            std::string file =
                part + "_" +
                (stack.filter.empty() ? std::string("nofilter") : safe_name(stack.filter));
            if (several) {
                what += " · " + (stack.exposure ? number_text(*stack.exposure) + " s"
                                                : std::string("no exposure"));
                file += "_" + (stack.exposure ? number_text(*stack.exposure) + "s"
                                              : std::string("noexposure"));
            }
            for (const auto& [keyword, value] : stack.kept_apart) {
                what += " · " + keyword + " " + value;
            }
            file += kept_apart_parts(stack.kept_apart) + colour_filters_part(stack.colour_filters);
            if (!stack.colour_filters.empty()) {
                what += " · CFA " + stack.colour_filters;
            }
            const std::string title = name + " · " + what;
            plan_.stacks.push_back(
                PlannedStack{stack, index, title, unique_name(file, stack_files)});
            const Scope scope{ScopeKind::stack, stack.key};
            if (aligned) {
                add_stack(plan_.stacks.size() - 1, part);
            } else if (on(ProcessId::integration, {scope})) {
                needs_off(ProcessId::integration, ProcessId::star_alignment,
                          Scope{ScopeKind::target, target.key}, name);
            } else {
                check_stack_needs(plan_.stacks.back());
            }
        }
    }

    /// The group of a stack's first light.
    const Group* group_of(const Stack& stack) const {
        for (std::size_t g = 0; g < plan_.groups.size(); ++g) {
            const Group& each = plan_.groups[g];
            if (std::find(each.frames.begin(), each.frames.end(), stack.frames.front()) !=
                each.frames.end()) {
                return &each;
            }
        }
        return nullptr;
    }

    std::size_t group_index(const Group* group) const {
        return static_cast<std::size_t>(group - plan_.groups.data());
    }

    bool debayered(const Group& group) const {
        return !group.facts.cfa_pattern.empty() && group.facts.channels <= 1 &&
               on(ProcessId::debayer, {Scope{ScopeKind::group, group.key}});
    }

    /// The width and height of the registered lights of a target, at the least: those of its
    /// smallest group (halved where superpixel debayering halves them).
    std::pair<std::size_t, std::size_t> registered_size(const Target& target) const {
        std::size_t width = 0;
        std::size_t height = 0;
        for (const std::size_t g : target.groups) {
            const Group& group = plan_.groups[g];
            std::size_t w = group.facts.width;
            std::size_t h = group.facts.height;
            if (debayered(group) && superpixel_.count(g) > 0 && superpixel_.at(g)) {
                w /= 2;
                h /= 2;
            }
            width = width == 0 ? w : std::min(width, w);
            height = height == 0 ? h : std::min(height, h);
        }
        return {width, height};
    }

    /// The local normalisation of a stack; the index of its step, or none where the stack is
    /// not normalised (off, or the lights too small, said by a warning).
    std::optional<std::size_t> add_normalisation(const PlannedStack& planned,
                                                 const std::string& part,
                                                 const std::vector<std::filesystem::path>& inputs,
                                                 const std::vector<std::size_t>& needs,
                                                 bool& failed) {
        const Stack& stack = planned.stack;
        const Target& target = plan_.targets[planned.target];
        const std::vector<Scope> scopes{Scope{ScopeKind::stack, stack.key}};
        if (!on(ProcessId::local_normalisation, scopes)) {
            return std::nullopt;
        }
        const std::string title = "Local Normalisation of " + planned.title;
        const auto parameters = settings_for(ProcessId::local_normalisation, scopes, title);
        if (!parameters) {
            failed = true;
            return std::nullopt;
        }
        if (parameters->choice("reference") == "file") {
            problem(at(ProcessId::local_normalisation, scopes.back()),
                    "{1} takes its reference from a file, which an arrangement does not name: "
                    "choose the best frames or the best frame.",
                    {title});
            failed = true;
            return std::nullopt;
        }
        std::filesystem::path folder = output_ / "normalised" / part / planned.file;
        LocalNormalisationOptions options = local_normalisation_options(*parameters, folder);
        // Lights of the same name from different groups would have one data file: their data
        // go beside the registered lights then.
        std::set<std::string> names;
        for (const std::filesystem::path& input : inputs) {
            if (!names.insert(lower(path_text(input.stem()))).second) {
                note(at(ProcessId::local_normalisation, scopes.back()),
                     "Lights of {1} have names in common: the data of its local normalisation are "
                     "written beside the registered lights.",
                     {planned.title});
                options.output_directory.clear();
                break;
            }
        }
        const auto [width, height] = registered_size(target);
        const std::size_t smallest = std::min(width, height);
        const std::size_t scale = snapped_local_normalisation_scale(options.scale);
        if (smallest > 0 && 2 * scale > smallest) {
            std::size_t fitting = 0;
            for (const std::size_t offered : local_normalisation_scales()) {
                if (2 * offered <= smallest) {
                    fitting = offered;
                }
            }
            if (fitting == 0) {
                warning(at(ProcessId::local_normalisation, scopes.back()),
                        "{1}: the lights of {2} x {3} px are smaller than twice the least scale "
                        "of Local Normalisation; the stack is integrated without it.",
                        {planned.title, std::to_string(width), std::to_string(height)});
                return std::nullopt;
            }
            warning(at(ProcessId::local_normalisation, scopes.back()),
                    "{1}: the scale of {2} px needs lights of twice its size; {3} px is used, the "
                    "largest that fits {4} x {5} px.",
                    {title, std::to_string(scale), std::to_string(fitting), std::to_string(width),
                     std::to_string(height)});
            options.scale = static_cast<double>(fitting);
        }
        options.overwrite = replace();
        options.memory_budget = arrangement_.run.memory();
        Step step;
        step.kind = StepKind::local_normalisation;
        step.process = ProcessId::local_normalisation;
        step.scope = scopes.back();
        step.title = "Local Normalisation: " + planned.title;
        step.target = target.key;
        step.target_name = planned.title;
        step.inputs = inputs;
        step.needs = needs;
        step.output = options.output_directory;
        step.bytes_per_output = options.write_normalised_frames ? frame_bytes_of(stack) : 65536;
        for (const std::filesystem::path& input : inputs) {
            step.outputs.push_back(local_normalisation_path(input, options.output_directory));
            if (options.write_normalised_frames) {
                step.outputs.push_back(normalised_path(input, options));
            }
        }
        if (!options.reference_output.empty()) {
            if (options.output_directory.empty()) {
                options.reference_output = folder / local_normalisation_reference_file;
            }
            step.outputs.push_back(options.reference_output);
        }
        step.normalisation = std::move(options);
        plan_.steps.push_back(std::move(step));
        return plan_.steps.size() - 1;
    }

    /// The room an integrated frame of the stack takes.
    std::uint64_t frame_bytes_of(const Stack& stack) const {
        if (const Group* group = group_of(stack)) {
            return frame_bytes(group->facts, debayered(*group) ? 3 : group->facts.channels);
        }
        const Frame& first = plan_.frames[stack.frames.front()];
        return first.facts ? frame_bytes(*first.facts, first.facts->channels) : 0;
    }

    /// Frame Review, Local Normalisation and Drizzle Integration on for a stack that is not
    /// integrated: a problem each.
    void check_stack_needs(const PlannedStack& planned) {
        const Scope scope{ScopeKind::stack, planned.stack.key};
        for (const ProcessId process : {ProcessId::frame_review, ProcessId::local_normalisation,
                                        ProcessId::drizzle_integration}) {
            if (on(process, {scope})) {
                needs_off(process, ProcessId::integration, scope, planned.title);
            }
        }
    }

    void add_stack(std::size_t index, const std::string& part) {
        const PlannedStack& planned = plan_.stacks[index];
        const Stack& stack = planned.stack;
        const std::string& file = planned.file;
        const Target& target = plan_.targets[planned.target];
        const std::vector<Scope> scopes{Scope{ScopeKind::stack, stack.key}};
        std::vector<std::filesystem::path> inputs;
        std::vector<std::string> filters;
        std::vector<std::size_t> needs;
        std::set<double> exposures;
        std::vector<double> exposures_of;
        for (const std::size_t frame : stack.frames) {
            if (registered_.count(frame) == 0) {
                continue;
            }
            inputs.push_back(registered_.at(frame));
            const Frame& light = plan_.frames[frame];
            filters.push_back(light.facts && light.facts->filter ? *light.facts->filter
                                                                 : std::string());
            if (light.facts && light.facts->exposure) {
                exposures.insert(*light.facts->exposure);
            }
            exposures_of.push_back(exposure_of(light));
            if (std::find(needs.begin(), needs.end(), registered_by_.at(frame)) == needs.end()) {
                needs.push_back(registered_by_.at(frame));
            }
        }
        if (inputs.empty()) {
            return;
        }
        if (!on(ProcessId::integration, scopes)) {
            check_stack_needs(planned);
            return;
        }
        std::sort(needs.begin(), needs.end());
        // The lights left out by hand at a review, which the steps after the measures leave out.
        std::vector<std::filesystem::path> by_hand;
        for (const std::size_t frame : stack.frames) {
            if (registered_.count(frame) > 0 &&
                arrangement_.left_out.count(plan_.frames[frame].path) > 0) {
                by_hand.push_back(registered_.at(frame));
                left_out_used_.insert(plan_.frames[frame].path);
            }
        }
        if (!by_hand.empty()) {
            note(at(ProcessId::frame_review, scopes.back()),
                 "{1}: {2} light(s) are left out by hand at its review.",
                 {planned.title, std::to_string(by_hand.size())});
        }
        if (exposures.size() > 1) {
            std::string list;
            for (const double exposure : exposures) {
                list += (list.empty() ? "" : ", ") + number_text(exposure) + " s";
            }
            note(at(ProcessId::integration, scopes.back()),
                 "{1} integrates lights of {2} exposures together: {3}.",
                 {planned.title, std::to_string(exposures.size()), list});
        }
        if (inputs.size() < fewest_lights) {
            warning(at(ProcessId::integration, scopes.back()),
                    "{1}: only {2} light(s); rejection needs at least {3}.",
                    {planned.title, std::to_string(inputs.size()), std::to_string(fewest_lights)});
        }
        std::optional<std::size_t> measures;
        if (on(ProcessId::frame_review, scopes)) {
            const auto review =
                settings_for(ProcessId::frame_review, scopes, "Frame Review of " + planned.title);
            if (!review) {
                return;
            }
            Step step;
            step.kind = StepKind::measures;
            step.process = ProcessId::frame_review;
            step.scope = scopes.back();
            step.title = "Frame Review: " + planned.title;
            step.target = target.key;
            step.target_name = planned.title;
            step.inputs = inputs;
            step.filters = filters;
            step.needs = needs;
            const std::string& text = review->text("rules");
            step.rules = review::rules_of_text(text);
            std::size_t parts = 0;
            for (std::size_t start = 0; start <= text.size();) {
                const std::size_t end = std::min(text.find(';', start), text.size());
                if (text.find_first_not_of(" \t", start) < end) {
                    ++parts;
                }
                start = end + 1;
            }
            if (parts > step.rules.size()) {
                warning(at(ProcessId::frame_review, scopes.back()),
                        "Frame Review of {1}: {2} of its rules cannot be read and are left out.",
                        {planned.title, std::to_string(parts - step.rules.size())});
            }
            step.review_formula = review->text("weight_formula");
            step.measure_weight =
                !step.review_formula.empty() ||
                std::any_of(step.rules.begin(), step.rules.end(), [](const review::Rule& rule) {
                    return rule.on && rule.measure == review::Measure::weight;
                });
            if (const auto found = detection_.find(target.key); found != detection_.end()) {
                step.detection = found->second;
            }
            step.per_filter = review->boolean("per_filter");
            step.least_lights = static_cast<std::size_t>(review->integer("least_lights"));
            step.review = review->boolean("review");
            if (step.review) {
                ++reviewed_stacks_;
            }
            measures = plan_.steps.size();
            plan_.steps.push_back(std::move(step));
        }
        const std::string title = "Integration of " + planned.title;
        const auto parameters = settings_for(ProcessId::integration, scopes, title);
        if (!parameters) {
            return;
        }
        IntegrationOptions integration;
        try {
            integration = integration_options(*parameters);
        } catch (const ParameterError& error) {
            problem(at(ProcessId::integration, scopes.back()),
                    "{1}: the setting {2} does not fit: {3}",
                    {title, error.parameter(), error.problem()});
            return;
        }
        if (integration.weighting == IntegrationWeighting::keyword) {
            problem(at(ProcessId::integration, scopes.back()),
                    "{1} weighs by a header keyword, which an arrangement does not name: choose "
                    "the weights by noise, by PSF signal or by exposure time instead.",
                    {title});
            return;
        }
        std::vector<std::size_t> integration_needs = needs;
        if (measures) {
            integration_needs.push_back(*measures);
        }
        bool failed = false;
        const std::optional<std::size_t> normalisation =
            add_normalisation(planned, part, inputs, integration_needs, failed);
        if (failed) {
            return;
        }
        if (normalisation) {
            plan_.steps[*normalisation].left_out_by_hand = by_hand;
        }
        const bool wants_local =
            parameters->choice("local_normalisation") != "none" ||
            integration.output_normalisation == IntegrationNormalisation::local ||
            integration.rejection_normalisation == IntegrationNormalisation::local;
        if (wants_local && !normalisation) {
            problem(at(ProcessId::integration, scopes.back()),
                    "{1} takes local normalisation data, but the stack is not normalised locally: "
                    "switch Local Normalisation on or choose another normalisation.",
                    {title});
            return;
        }
        Step step;
        step.kind = StepKind::integration;
        step.process = ProcessId::integration;
        step.scope = scopes.back();
        step.title = "Integration: " + planned.title;
        step.target = target.key;
        step.target_name = planned.title;
        step.inputs = inputs;
        step.exposures = exposures_of;
        step.left_out_by_hand = std::move(by_hand);
        step.needs = integration_needs;
        step.integration = integration;
        step.automatic_rejection = parameters->choice("rejection") == "automatic";
        if (normalisation) {
            step.needs.push_back(*normalisation);
            step.normalised = true;
            step.normalisation_folder = plan_.steps[*normalisation].normalisation.output_directory;
        }
        step.integration.memory_budget = arrangement_.run.memory();
        step.format = format().value_or(own_format(inputs.front()));
        step.replace = replace();
        step.output = output_ / "stacks" / (file + extension(step.format));
        const Group* group = group_of(stack);
        const DebayerOutputKind channels =
            group != nullptr && debayered(*group) && channel_output_.count(group_index(group)) > 0
                ? channel_output_.at(group_index(group))
                : DebayerOutputKind::colour;
        step.colour_stack = channels != DebayerOutputKind::channels;
        if (step.colour_stack) {
            step.outputs = {step.output};
        }
        if (channels != DebayerOutputKind::colour) {
            for (std::size_t c = 0; c < colour_channel_count; ++c) {
                step.channel_stacks.push_back(
                    output_ / "stacks" /
                    (file + "_" + std::string(colour_channel_suffix(c)) + extension(step.format)));
                step.outputs.push_back(step.channel_stacks.back());
            }
        }
        if (step.integration.rejection_maps) {
            step.low_rejection_map =
                output_ / "stacks" / (file + "_low_rejection" + extension(step.format));
            step.high_rejection_map =
                output_ / "stacks" / (file + "_high_rejection" + extension(step.format));
            step.outputs.push_back(step.low_rejection_map);
            step.outputs.push_back(step.high_rejection_map);
        }
        if (parameters->boolean("weights_csv")) {
            step.weights_csv = output_ / "stacks" / (file + "_weights.csv");
            step.outputs.push_back(step.weights_csv);
        }
        if (parameters->boolean("weighted_copies")) {
            for (std::size_t n = 0; n < inputs.size(); ++n) {
                const auto copy = output_ / "weighted" / file /
                                  (std::to_string(n + 1) + "_" + path_text(inputs[n].stem()) +
                                   extension(step.format));
                step.weighted_copies.emplace(inputs[n].lexically_normal(), copy);
                step.outputs.push_back(copy);
            }
        }
        step.bytes_per_output = frame_bytes_of(stack);
        integrated_[index] = plan_.steps.size();
        plan_.steps.push_back(std::move(step));
        add_drizzle(index, inputs, needs);
    }

    /// The drizzle integration of a stack, after its integration.
    void add_drizzle(std::size_t index, const std::vector<std::filesystem::path>& registered,
                     const std::vector<std::size_t>& registration_needs) {
        const PlannedStack& planned = plan_.stacks[index];
        const Stack& stack = planned.stack;
        const Target& target = plan_.targets[planned.target];
        const std::vector<Scope> scopes{Scope{ScopeKind::stack, stack.key}};
        if (!on(ProcessId::drizzle_integration, scopes)) {
            return;
        }
        const std::string title = "Drizzle Integration of " + planned.title;
        const auto parameters = settings_for(ProcessId::drizzle_integration, scopes, title);
        if (!parameters) {
            return;
        }
        DrizzleOptions options;
        try {
            options = drizzle_integration_options(*parameters);
        } catch (const ParameterError& error) {
            problem(at(ProcessId::drizzle_integration, scopes.back()),
                    "{1}: the setting {2} does not fit: {3}",
                    {title, error.parameter(), error.problem()});
            return;
        }
        if (options.integration.weighting == IntegrationWeighting::keyword) {
            problem(at(ProcessId::drizzle_integration, scopes.back()),
                    "{1} weighs by a header keyword, which an arrangement does not name: choose "
                    "the weights by noise, by PSF signal or by exposure time instead.",
                    {title});
            return;
        }
        options.integration.memory_budget = arrangement_.run.memory();
        const Group* group = group_of(stack);
        const bool colour = group != nullptr && debayered(*group);
        const bool halved = colour && superpixel_.count(group_index(group)) > 0 &&
                            superpixel_.at(group_index(group));
        Step step;
        step.kind = StepKind::drizzle;
        step.process = ProcessId::drizzle_integration;
        step.scope = scopes.back();
        step.title = "Drizzle Integration: " + planned.title;
        step.target = target.key;
        step.target_name = planned.title;
        step.drizzle = options;
        const bool psf_weights =
            options.integration.weighting == IntegrationWeighting::psf_signal ||
            options.integration.weighting == IntegrationWeighting::psf_snr ||
            (options.integration.weighting == IntegrationWeighting::formula &&
             WeightFormula(options.integration.weight_formula).needs_psf());
        step.mosaic = colour && !halved && !psf_weights;
        step.needs = registration_needs;
        step.needs.push_back(integrated_.at(index));
        for (const std::size_t frame : stack.frames) {
            if (registered_.count(frame) == 0 || registration_input_.count(frame) == 0) {
                continue;
            }
            const std::filesystem::path& source = step.mosaic && mosaics_.count(frame) > 0
                                                      ? mosaics_.at(frame)
                                                      : registration_input_.at(frame);
            step.inputs.push_back(source);
            step.registered.push_back(registered_.at(frame));
            const std::optional<std::size_t> producer =
                step.mosaic ? mosaic_made_by(frame) : producer_of(frame);
            if (producer &&
                std::find(step.needs.begin(), step.needs.end(), *producer) == step.needs.end()) {
                step.needs.push_back(*producer);
            }
        }
        if (step.inputs.empty() || registered.empty()) {
            return;
        }
        std::sort(step.needs.begin(), step.needs.end());
        if (step.mosaic) {
            step.notes.push_back("Drizzled from the calibrated colour mosaics, colour by colour.");
        } else if (halved) {
            step.notes.push_back("Drizzled from the debayered lights: superpixel debayering "
                                 "halves them, so their mosaics do not fit the registration.");
        } else if (colour) {
            step.notes.push_back("Drizzled from the debayered lights: the weights by PSF signal "
                                 "need them; other weights drizzle the colour mosaics.");
        }
        step.format = format().value_or(own_format(registered.front()));
        step.replace = replace();
        step.output = output_ / "drizzled" / (planned.file + "_drizzle" + extension(step.format));
        step.outputs = {step.output};
        if (options.weight_map) {
            step.weight_map =
                output_ / "drizzled" / (planned.file + "_drizzle_weights" + extension(step.format));
            step.outputs.push_back(step.weight_map);
        }
        const double area = options.scale * options.scale;
        step.bytes_per_output =
            static_cast<std::uint64_t>(static_cast<double>(frame_bytes_of(stack)) * area);
        // The first pass of the rejection: every light registered, at the frames' size.
        if (options.integration.rejection != IntegrationRejection::none) {
            step.temporary_bytes = frame_bytes_of(stack) * step.inputs.size();
        }
        // Camera raw files drizzled as they are have decoded copies.
        for (const std::size_t frame : stack.frames) {
            const auto& facts = plan_.frames[frame].facts;
            const std::string& path = plan_.frames[frame].path;
            const std::filesystem::path own(std::u8string(path.begin(), path.end()));
            if (facts && facts->format == FileFormat::raw &&
                std::find(step.inputs.begin(), step.inputs.end(), own) != step.inputs.end()) {
                step.temporary_bytes += frame_bytes(*facts, facts->channels);
            }
        }
        note_different_weights(plan_.steps[integrated_.at(index)], step);
        drizzled_[index] = plan_.steps.size();
        plan_.steps.push_back(std::move(step));
    }

    /// Notes that a stack and its drizzled stack weigh their lights by different measures: at the
    /// stack where one of the two processes has settings of its own for it, else once for all.
    void note_different_weights(const Step& integration, const Step& drizzle) {
        const IntegrationOptions& stacked = integration.integration;
        const IntegrationOptions& drizzled = drizzle.drizzle.integration;
        const bool formulas = stacked.weighting == IntegrationWeighting::formula &&
                              drizzled.weighting == IntegrationWeighting::formula;
        if (stacked.combination != IntegrationCombination::average ||
            (formulas ? stacked.weight_formula == drizzled.weight_formula
                      : stacked.weighting == drizzled.weighting)) {
            return;
        }
        const auto weights = [&](const IntegrationOptions& options) {
            return formulas ? options.weight_formula
                            : std::string(starbench::identifier(options.weighting));
        };
        const bool own =
            settings_.of(ProcessId::integration).find_own(drizzle.scope) != nullptr ||
            settings_.of(ProcessId::drizzle_integration).find_own(drizzle.scope) != nullptr;
        const std::string of_stack = own ? " of " + drizzle.target_name : std::string();
        note(own ? at(ProcessId::drizzle_integration, drizzle.scope)
                 : at(ProcessId::drizzle_integration),
             "{1} weights the lights by {2}, {3} by {4}: a stack and its drizzled stack are "
             "weighted differently.",
             {label_of(ProcessId::integration) + of_stack, weights(stacked),
              label_of(ProcessId::drizzle_integration) + of_stack, weights(drizzled)});
    }

    /// The step that wrote the calibrated mosaic of a light: its line pattern or calibration;
    /// none for a light that is not calibrated.
    std::optional<std::size_t> mosaic_made_by(std::size_t frame) const {
        const std::filesystem::path& mosaic = mosaics_.at(frame);
        for (std::size_t i = plan_.steps.size(); i-- > 0;) {
            const Step& step = plan_.steps[i];
            if ((step.kind == StepKind::calibration || step.kind == StepKind::line_pattern) &&
                std::find(step.outputs.begin(), step.outputs.end(), mosaic) != step.outputs.end()) {
                return i;
            }
        }
        return std::nullopt;
    }

    /// A source of a colour image: a stack's file and the filter it stands for.
    struct ColourSource {
        ChannelFilter filter = ChannelFilter::other;
        std::filesystem::path file;
        std::size_t stack = 0;
        std::size_t step = 0;
        /// The light it holds, for the choice among several of one filter.
        double exposure = 0.0;
    };

    /// The colour images of the target's stacks (from first on in plan_.stacks).
    void add_colour_images(std::size_t index, const std::string& name, const std::string& part,
                           std::size_t first) {
        const Target& target = plan_.targets[index];
        const std::vector<Scope> scopes{Scope{ScopeKind::target, target.key}};
        if (!on(ProcessId::combine_channels, scopes)) {
            return;
        }
        const auto parameters =
            settings_for(ProcessId::combine_channels, scopes, "Combine Channels of " + name);
        if (!parameters) {
            return;
        }
        ColourImageSettings colour;
        try {
            colour = colour_image_settings(*parameters);
        } catch (const ParameterError& error) {
            problem(at(ProcessId::combine_channels, scopes.back()),
                    "{1}: the setting {2} does not fit: {3}",
                    {"Combine Channels of " + name, error.parameter(), error.problem()});
            return;
        }
        // The sources, by the values kept apart in stacks.
        std::map<std::map<std::string, std::string>, std::vector<ColourSource>> sets;
        for (std::size_t s = first; s < plan_.stacks.size(); ++s) {
            if (integrated_.count(s) == 0) {
                continue;
            }
            const PlannedStack& planned = plan_.stacks[s];
            const Step& integration = plan_.steps[integrated_.at(s)];
            double exposure = 0.0;
            for (const std::size_t frame : planned.stack.frames) {
                exposure += exposure_of(plan_.frames[frame]);
            }
            auto& sources = sets[planned.stack.kept_apart];
            if (!integration.channel_stacks.empty()) {
                const std::array<ChannelFilter, 3> rgb{ChannelFilter::red, ChannelFilter::green,
                                                       ChannelFilter::blue};
                for (std::size_t c = 0; c < rgb.size(); ++c) {
                    sources.push_back(
                        {rgb[c], integration.channel_stacks[c], s, integrated_.at(s), exposure});
                }
            } else if (const Group* group = group_of(planned.stack);
                       group != nullptr && !debayered(*group) && group->facts.channels <= 1) {
                sources.push_back({colour_filter_of(colour, planned.stack.filter),
                                   integration.output, s, integrated_.at(s), exposure});
            }
        }
        if (sets.empty()) {
            sets[{}];
        }
        std::set<std::string> files;
        for (auto& [kept, sources] : sets) {
            std::string what = name;
            for (const auto& [keyword, value] : kept) {
                what += " · " + keyword + " " + value;
            }
            // One source per filter: by the plan the one of the most light; the run takes the
            // one whose integration took the most (Step::colour_choices).
            std::map<ChannelFilter, ColourSource> chosen;
            std::map<ChannelFilter, std::vector<ColourSource>> of_filter;
            for (const ColourSource& source : sources) {
                if (source.filter == ChannelFilter::other) {
                    continue;
                }
                of_filter[source.filter].push_back(source);
                const auto found = chosen.find(source.filter);
                if (found == chosen.end()) {
                    chosen[source.filter] = source;
                    continue;
                }
                const ColourSource better =
                    source.exposure > found->second.exposure ? source : found->second;
                note(at(ProcessId::combine_channels, scopes.back()),
                     "{1} has several stacks of {2}; the colour images take the one whose "
                     "integration holds the most exposure, by the plan {3}.",
                     {what, std::string(channel_filter_info(source.filter).label),
                      plan_.stacks[better.stack].title});
                found->second = better;
            }
            // The stacks of each filter, the chosen one first, where there are several.
            std::map<ChannelFilter, std::vector<std::filesystem::path>> choices;
            for (const auto& [filter, all] : of_filter) {
                if (all.size() < 2) {
                    continue;
                }
                std::vector<std::filesystem::path>& stacks = choices[filter];
                stacks.push_back(chosen.at(filter).file);
                for (const ColourSource& source : all) {
                    if (source.file != chosen.at(filter).file) {
                        stacks.push_back(source.file);
                    }
                }
            }
            const auto has = [&](std::initializer_list<ChannelFilter> filters) {
                return std::all_of(filters.begin(), filters.end(),
                                   [&](ChannelFilter filter) { return chosen.count(filter) > 0; });
            };
            using F = ChannelFilter;
            std::vector<const ChannelPreset*> palettes;
            if (!colour.palette.empty()) {
                const ChannelPreset* preset = find_channel_preset(colour.palette);
                std::string missing;
                for (const ChannelFilter filter : preset->filters()) {
                    if (chosen.count(filter) == 0) {
                        missing += (missing.empty() ? "" : ", ") +
                                   std::string(channel_filter_info(filter).label);
                    }
                }
                if (!missing.empty()) {
                    warning(at(ProcessId::combine_channels, scopes.back()),
                            "{1}: no colour image of the palette {2} is made: no stack of {3}.",
                            {what, std::string(preset->label), missing});
                    continue;
                }
                palettes.push_back(preset);
            } else {
                if (has({F::red, F::green, F::blue})) {
                    palettes.push_back(find_channel_preset("rgb"));
                }
                if (has({F::s_ii, F::h_alpha, F::o_iii})) {
                    palettes.push_back(find_channel_preset("sho"));
                } else if (has({F::h_alpha, F::o_iii})) {
                    palettes.push_back(find_channel_preset("hoo"));
                }
                if (palettes.empty()) {
                    note(at(ProcessId::combine_channels, scopes.back()),
                         "{1}: its stacks make no colour image: there are no stacks of red, "
                         "green and blue, nor of H-alpha and O III.",
                         {what});
                    continue;
                }
            }
            for (const ChannelPreset* preset : palettes) {
                std::vector<ColourSource> used;
                for (const ChannelFilter filter : preset->filters()) {
                    used.push_back(chosen.at(filter));
                }
                const bool lrgb = std::string_view(preset->identifier) == "rgb" &&
                                  colour.lightness && chosen.count(F::luminance) > 0;
                add_colour_image(index, what, part, kept, *preset, used, std::nullopt, choices,
                                 files);
                if (lrgb) {
                    add_colour_image(index, what, part, kept, *preset, used,
                                     chosen.at(F::luminance), choices, files);
                }
            }
        }
    }

    void
    add_colour_image(std::size_t index, const std::string& what, const std::string& part,
                     const std::map<std::string, std::string>& kept, const ChannelPreset& preset,
                     const std::vector<ColourSource>& sources,
                     const std::optional<ColourSource>& luminance,
                     const std::map<ChannelFilter, std::vector<std::filesystem::path>>& choices,
                     std::set<std::string>& files) {
        const Target& target = plan_.targets[index];
        Step step;
        step.kind = StepKind::colour;
        step.process = ProcessId::combine_channels;
        step.scope = Scope{ScopeKind::target, target.key};
        step.target = target.key;
        for (const ColourSource& source : sources) {
            step.inputs.push_back(source.file);
            step.colour_filters.push_back(source.filter);
            step.needs.push_back(source.step);
        }
        step.mix = preset_channel_mix(preset, step.colour_filters);
        std::string letters = channel_mix_letters(step.colour_filters, step.mix);
        if (luminance) {
            letters = "L" + letters;
            step.luminance = luminance->file;
            step.inputs.push_back(luminance->file);
            step.needs.push_back(luminance->step);
        }
        std::sort(step.needs.begin(), step.needs.end());
        step.needs.erase(std::unique(step.needs.begin(), step.needs.end()), step.needs.end());
        bool chosen = false;
        for (std::size_t i = 0; i < step.inputs.size(); ++i) {
            const ChannelFilter filter =
                i < step.colour_filters.size() ? step.colour_filters[i] : luminance->filter;
            const auto found = choices.find(filter);
            step.colour_choices.push_back(
                found == choices.end() ? std::vector<std::filesystem::path>() : found->second);
            chosen = chosen || found != choices.end();
        }
        if (!chosen) {
            step.colour_choices.clear();
        }
        step.title = "Combine Channels: " + what + " · " + letters;
        step.target_name = what;
        for (const std::size_t need : step.needs) {
            if (plan_.steps[need].integration.crop_to_common_area) {
                warning(at(ProcessId::combine_channels, step.scope),
                        "{1}: its stacks are cropped each to the area its own lights cover; the "
                        "colour image {2} needs stacks of one size.",
                        {what, letters});
                break;
            }
        }
        step.format = format().value_or(own_format(step.inputs.front()));
        step.replace = replace();
        step.output =
            output_ / "colour" /
            (unique_name(part + kept_apart_parts(kept) + "_" + safe_name(letters), files) +
             extension(step.format));
        step.outputs = {step.output};
        const Stack& stack = plan_.stacks[sources.front().stack].stack;
        if (const Group* group = group_of(stack)) {
            step.bytes_per_output = frame_bytes(group->facts, 3);
        }
        coloured_.push_back(plan_.steps.size());
        plan_.steps.push_back(std::move(step));
    }

    /// The plate solving of the target's results: its stacks (from first on in plan_.stacks),
    /// drizzles and colour images.
    void add_plate_solving(std::size_t index, const std::string& name, std::size_t first) {
        const Target& target = plan_.targets[index];
        const std::vector<Scope> scopes{Scope{ScopeKind::target, target.key}};
        if (!on(ProcessId::plate_solve, scopes)) {
            return;
        }
        const auto parameters =
            settings_for(ProcessId::plate_solve, scopes, "Plate Solve of " + name);
        if (!parameters) {
            return;
        }
        const PlateSolveSettings solving = plate_solve_settings(*parameters);
        const auto add = [&](std::size_t producer, const std::filesystem::path& result) {
            Step step;
            step.kind = StepKind::plate_solve;
            step.process = ProcessId::plate_solve;
            step.scope = scopes.back();
            step.title = "Plate Solve: " + path_text(result.filename());
            step.target = target.key;
            step.target_name = name;
            step.inputs = {result};
            step.output = result;
            step.needs = {producer};
            step.solving = solving;
            step.format = own_format(result);
            plan_.steps.push_back(std::move(step));
        };
        std::vector<std::pair<std::size_t, std::filesystem::path>> results;
        for (std::size_t s = first; s < plan_.stacks.size(); ++s) {
            if (const auto found = integrated_.find(s); found != integrated_.end()) {
                const Step& integration = plan_.steps[found->second];
                if (integration.colour_stack) {
                    results.emplace_back(found->second, integration.output);
                }
                for (const std::filesystem::path& channel : integration.channel_stacks) {
                    results.emplace_back(found->second, channel);
                }
            }
            if (const auto found = drizzled_.find(s); found != drizzled_.end()) {
                results.emplace_back(found->second, plan_.steps[found->second].output);
            }
        }
        for (const std::size_t step : coloured_) {
            if (plan_.steps[step].target == target.key) {
                results.emplace_back(step, plan_.steps[step].output);
            }
        }
        for (const auto& [producer, result] : results) {
            add(producer, result);
        }
    }

    /// Own settings of scopes that are not there, or of a kind of scope the process does not
    /// take: a note each, naming the scope by its title where the plan has one.
    void check_own_settings() {
        std::map<std::string, std::string> groups;
        for (const Group& group : plan_.groups) {
            groups[group.key] = title_of(group);
        }
        std::map<std::string, std::string> targets;
        for (const Target& target : plan_.targets) {
            targets[target.key] = target.name.empty() ? std::string("unnamed") : target.name;
        }
        std::map<std::string, std::string> stacks;
        for (const PlannedStack& stack : plan_.stacks) {
            stacks[stack.stack.key] = stack.title;
        }
        for (const ProcessSettings& process : settings_.processes) {
            const std::vector<ScopeKind> taken = scope_kinds_of(process.process);
            for (const OwnSettings& own : process.own) {
                std::optional<std::string> title;
                const auto look = [&](const std::map<std::string, std::string>& titles) {
                    if (const auto found = titles.find(own.scope.key); found != titles.end()) {
                        title = found->second;
                    }
                };
                switch (own.scope.kind) {
                case ScopeKind::all:
                    title = "all";
                    break;
                case ScopeKind::kind:
                    if (const auto kind = frame_kind_from_identifier(own.scope.key)) {
                        title = kind_word(*kind) + " frames";
                    }
                    break;
                case ScopeKind::group:
                    look(groups);
                    break;
                case ScopeKind::target:
                    look(targets);
                    break;
                case ScopeKind::stack:
                    look(stacks);
                    break;
                }
                if (own.scope.kind != ScopeKind::all &&
                    std::find(taken.begin(), taken.end(), own.scope.kind) == taken.end()) {
                    note(at(process.process, own.scope),
                         "{1} takes no own settings of a {3}: those of {2} are not used.",
                         {label_of(process.process), title.value_or(own.scope.key),
                          std::string(scope_kind_identifier(own.scope.kind))});
                } else if (!title) {
                    note(at(process.process, own.scope),
                         "{1} has own settings of {2}, which is not among the frames of the "
                         "plan; they are not used.",
                         {label_of(process.process), own.scope.key});
                }
            }
        }
    }

    /// The first path too long, once: the others are of the same output folder.
    void check_paths() {
        for (const Step& step : plan_.steps) {
            for (const std::filesystem::path& output : step.outputs) {
                if (path_text(output).size() > longest_path) {
                    warning({PlaceKind::run, std::nullopt, {}},
                            "The path {1} is longer than the system takes ({2} characters).",
                            {path_text(output), std::to_string(longest_path)});
                    return;
                }
            }
        }
    }

    /// Lists each calibrated, debayered or registered light that a following step reads for
    /// removal after the last step that reads it, as the run's Intermediate files say.
    void plan_removal() {
        const Intermediates intermediates = arrangement_.run.intermediates;
        if (intermediates == Intermediates::keep_all) {
            return;
        }
        std::map<std::filesystem::path, StepKind> made;
        for (const Step& step : plan_.steps) {
            if (step.kind == StepKind::calibration || step.kind == StepKind::line_pattern ||
                step.kind == StepKind::debayer || step.kind == StepKind::registration) {
                for (const std::filesystem::path& output : step.outputs) {
                    made[output] = step.kind;
                }
            }
        }
        std::map<std::filesystem::path, std::size_t> last_reader;
        for (std::size_t i = 0; i < plan_.steps.size(); ++i) {
            const Step& step = plan_.steps[i];
            if (step.kind == StepKind::master || step.kind == StepKind::calibration) {
                continue;
            }
            for (const std::filesystem::path& input : step.inputs) {
                last_reader[input] = i;
            }
            if (step.kind == StepKind::registration && step.registration.reference) {
                last_reader[*step.registration.reference] = i;
            }
        }
        for (const auto& [file, step] : last_reader) {
            const auto found = made.find(file);
            if (found == made.end()) {
                continue;
            }
            const bool calibrated = found->second != StepKind::registration;
            if (calibrated && intermediates == Intermediates::keep_calibrated) {
                continue;
            }
            plan_.steps[step].remove_after.push_back(file);
        }
    }

    void estimate_room() {
        const auto [peak, last] =
            room_of(plan_, [](std::size_t, const std::filesystem::path&) { return true; });
        plan_.peak_bytes = peak;
        plan_.final_bytes = last;
    }

    const Arrangement& arrangement_;
    const Settings& settings_;
    Plan plan_;
    std::filesystem::path output_;
    std::map<std::string, std::string> names_;
    /// The step that makes each master, by its identifier.
    std::map<std::string, std::size_t> made_;
    /// The latest file of each light (calibrated or debayered) and the step that writes it.
    std::map<std::size_t, std::filesystem::path> lights_;
    std::map<std::size_t, std::size_t> made_by_;
    std::vector<std::size_t> calibrated_groups_;
    /// The registered file of each light and the step that writes it.
    std::map<std::size_t, std::filesystem::path> registered_;
    std::map<std::size_t, std::size_t> registered_by_;
    /// The file each light was registered from (calibrated or debayered), and the calibrated
    /// file (its mosaic, for a colour camera) after the calibration and line pattern.
    std::map<std::size_t, std::filesystem::path> registration_input_;
    std::map<std::size_t, std::filesystem::path> mosaics_;
    /// Debayer's output and whether it is superpixel, by the index of the group.
    std::map<std::size_t, DebayerOutputKind> channel_output_;
    std::map<std::size_t, bool> superpixel_;
    /// How the stars of each target are found, by its key.
    std::map<std::string, StarDetectionOptions> detection_;
    /// The integration and drizzle step of each stack (by its index in plan_.stacks), and the
    /// colour image steps.
    std::map<std::size_t, std::size_t> integrated_;
    std::map<std::size_t, std::size_t> drizzled_;
    std::vector<std::size_t> coloured_;
    /// The stacks whose run of the window stops for their review, and the lights left out by
    /// hand that are in a stack (as added).
    std::size_t reviewed_stacks_ = 0;
    std::set<std::string> left_out_used_;
};

} // namespace

std::string_view severity_identifier(Severity severity) noexcept {
    switch (severity) {
    case Severity::problem:
        return "problem";
    case Severity::warning:
        return "warning";
    case Severity::note:
        break;
    }
    return "note";
}

std::string_view place_kind_identifier(PlaceKind kind) noexcept {
    switch (kind) {
    case PlaceKind::frames:
        return "frames";
    case PlaceKind::masters:
        return "masters";
    case PlaceKind::process:
        return "process";
    case PlaceKind::run:
        break;
    }
    return "run";
}

std::string_view step_kind_identifier(StepKind kind) noexcept {
    switch (kind) {
    case StepKind::master:
        return "master";
    case StepKind::calibration:
        return "calibration";
    case StepKind::debayer:
        return "debayer";
    case StepKind::reference:
        return "reference";
    case StepKind::registration:
        return "registration";
    case StepKind::measures:
        return "measures";
    case StepKind::integration:
        return "integration";
    case StepKind::line_pattern:
        return "line_pattern";
    case StepKind::local_normalisation:
        return "local_normalisation";
    case StepKind::drizzle:
        return "drizzle";
    case StepKind::colour:
        return "colour";
    case StepKind::plate_solve:
        break;
    }
    return "plate_solve";
}

std::string Finding::text() const { return message_text(form, values); }

bool Plan::runnable() const {
    return std::none_of(findings.begin(), findings.end(), [](const Finding& finding) {
        return finding.severity == Severity::problem;
    });
}

std::map<std::string, std::string> output_names(const std::vector<Group>& groups) {
    std::map<std::string, std::string> names;
    std::map<std::string, std::vector<std::size_t>> by_name;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const Group& group = groups[i];
        if (!group.readable || group.master || !group.kind) {
            continue;
        }
        by_name[base_name(group)].push_back(i);
    }
    // Where several groups would have one name, the parts in which they differ are added.
    std::map<std::string, std::vector<std::size_t>> refined;
    for (const auto& [name, members] : by_name) {
        if (members.size() == 1) {
            refined[name].push_back(members.front());
            continue;
        }
        std::vector<std::array<std::string, 5>> parts;
        for (const std::size_t i : members) {
            parts.push_back(more_parts(groups[i]));
        }
        for (std::size_t m = 0; m < members.size(); ++m) {
            std::string longer = name;
            for (std::size_t p = 0; p < parts[m].size(); ++p) {
                const bool differs =
                    std::any_of(parts.begin(), parts.end(),
                                [&](const auto& other) { return other[p] != parts[m][p]; });
                if (differs && !parts[m][p].empty()) {
                    longer += "_" + parts[m][p];
                }
            }
            refined[longer].push_back(members[m]);
        }
    }
    std::set<std::string> used;
    for (const auto& [name, members] : refined) {
        for (const std::size_t member : members) {
            names[groups[member].key] = unique_name(name, used);
        }
    }
    return names;
}

Rules assignment_rules(const Settings& settings, const Group& group) {
    const ProcessSettings& calibration = settings.of(ProcessId::calibration);
    ParameterSet parameters = calibration.all;
    try {
        parameters = effective(calibration, {Scope{ScopeKind::group, group.key}});
    } catch (const ParameterError&) {
        // The plan names the setting that does not fit; the assignment takes those of all.
    }
    Rules rules;
    try {
        if (auto scan = parse_overscan(parameters.text("overscan"))) {
            if (const auto size =
                    overscan_corrected_size(*scan, group.facts.width, group.facts.height,
                                            group.facts.format == FileFormat::raw)) {
                rules.cropped_width = (*size)[0];
                rules.cropped_height = (*size)[1];
            }
        }
    } catch (const ParameterError&) {
        // The plan reports a malformed overscan.
    }
    const std::string& optimisation = parameters.choice("dark_optimisation");
    rules.scale_dark = optimisation == "never" && parameters.boolean("scale_dark");
    rules.dark_optimisation = optimisation == "always"  ? DarkOptimisation::always
                              : optimisation == "never" ? DarkOptimisation::never
                                                        : DarkOptimisation::automatic;
    const std::string& includes = parameters.choice("dark_includes_bias");
    rules.dark_includes_bias = includes != "no";
    rules.detect_dark_bias = includes == "automatic";
    return rules;
}

Plan make_plan(const Arrangement& arrangement, const std::vector<Frame>& frames) {
    return Planner(arrangement, frames).make();
}

namespace {

std::uint64_t room_with_reuse(const Plan& plan, const ReusePlan& reuse) {
    if (!reuse.by_journal()) {
        // Every step is made (or the run is refused).
        return plan.peak_bytes;
    }
    // What the journal decides: a step taken writes nothing, a step made writes every file, a
    // step completed every file but those it made under its present digest.
    const auto written = [&](std::size_t i, const std::filesystem::path& file) {
        if (i >= reuse.steps.size()) {
            return true;
        }
        switch (reuse.steps[i]) {
        case StepReuse::take:
        case StepReuse::take_without_files:
            return false;
        case StepReuse::make:
            return true;
        case StepReuse::complete:
            break;
        }
        const std::vector<std::filesystem::path>& finished = reuse.finished[i];
        return std::find(finished.begin(), finished.end(), detail::journal_normal(file)) ==
               finished.end();
    };
    return room_of(plan, written).first;
}

} // namespace

std::uint64_t room_needed(const Plan& plan) {
    if (plan.arrangement.run.existing != ExistingResults::skip || plan.output_folder.empty()) {
        return plan.peak_bytes;
    }
    return room_with_reuse(plan, plan_reuse(plan));
}

std::vector<Finding> system_findings(const Plan& plan) {
    std::vector<Finding> findings;
    const Place run{PlaceKind::run, std::nullopt, {}};
    if (plan.output_folder.empty()) {
        return findings;
    }
    // One run at a time into an output folder.
    if (output_folder_in_use(plan.output_folder)) {
        findings.push_back({Severity::problem,
                            run,
                            "Another run of preprocessing writes into {1}: wait until it has "
                            "ended, or choose another output folder.",
                            {path_text(plan.output_folder)}});
    }
    // Use the same inspection for the free-space estimate and the record findings.
    const bool skipping =
        plan.arrangement.run.existing == ExistingResults::skip && !plan.steps.empty();
    const auto reuse = skipping ? plan_reuse(plan) : ReusePlan{};
    // The nearest folder that exists: the output folder or one it will be made in.
    std::filesystem::path existing = plan.output_folder;
    std::error_code error;
    while (!existing.empty() && !std::filesystem::exists(existing, error)) {
        if (existing == existing.parent_path()) {
            break;
        }
        existing = existing.parent_path();
    }
    if (!existing.empty() && std::filesystem::is_directory(existing, error)) {
        const std::filesystem::space_info space = std::filesystem::space(existing, error);
        if (!error) {
            const std::uint64_t free = space.available;
            const std::uint64_t needed = skipping ? room_with_reuse(plan, reuse) : plan.peak_bytes;
            if (needed > free) {
                findings.push_back({Severity::problem,
                                    run,
                                    "The run needs {1} at its peak, but {2} are free on the drive "
                                    "of the output folder.",
                                    {bytes_text(needed), bytes_text(free)}});
            } else if (needed + needed / 10 > free) {
                findings.push_back({Severity::warning,
                                    run,
                                    "The run needs {1} at its peak, and only {2} are free on the "
                                    "drive of the output folder.",
                                    {bytes_text(needed), bytes_text(free)}});
            }
        }
        // Whether a file can be written there: a file of a name of its own, made new, and removed
        // again; nothing that is there is touched.
        try {
            for (int attempt = 0; attempt < 8; ++attempt) {
                const std::filesystem::path trial =
                    existing / detail::own_name(".starbench-write-test-");
                if (detail::create_new_file(trial)) {
                    std::filesystem::remove(trial, error);
                    break;
                }
            }
        } catch (const std::system_error&) {
            findings.push_back(
                {Severity::problem, run, "No file can be written in {1}.", {path_text(existing)}});
        }
    }
    if (plan.arrangement.run.existing == ExistingResults::fail) {
        for (const Step& step : plan.steps) {
            // The registration record is a result as the registered lights are.
            std::vector<std::filesystem::path> results = step.outputs;
            if (!step.record.empty()) {
                results.push_back(step.record);
            }
            for (const std::filesystem::path& output : results) {
                if (std::filesystem::exists(output, error)) {
                    findings.push_back({Severity::problem,
                                        Place{PlaceKind::process, step.process, step.scope},
                                        "{1} exists already; choose Replace for existing results "
                                        "or another output folder.",
                                        {path_text(output)}});
                }
            }
        }
    }
    if (skipping) {
        const std::string journal = path_text(journal_path(plan.output_folder));
        switch (reuse.trust) {
        case JournalTrust::trusted:
            for (const ReusePlan::Unknown& unknown : reuse.unknown) {
                const Step& step = plan.steps[unknown.step];
                findings.push_back({Severity::problem,
                                    Place{PlaceKind::process, step.process, step.scope},
                                    "{1} exists already, but the record of the earlier run does "
                                    "not know it; choose Replace for existing results or another "
                                    "output folder.",
                                    {path_text(unknown.file)}});
            }
            if (reuse.taken() > 0) {
                findings.push_back(
                    {Severity::note,
                     run,
                     plan.arrangement.run.compare_content
                         ? "{1} of {2} steps are taken from an earlier run: their settings are "
                           "unchanged, and their frames by their content."
                         : "{1} of {2} steps are taken from an earlier run: their settings are "
                           "unchanged, and their frames by path, size and time of change.",
                     {std::to_string(reuse.taken()), std::to_string(plan.steps.size())}});
            }
            break;
        case JournalTrust::other_version:
        case JournalTrust::damaged:
            findings.push_back({Severity::warning,
                                run,
                                "The record of the earlier run in {1} is not trusted, as {2}: no "
                                "result is taken from it.",
                                {journal, reuse.reason}});
            break;
        case JournalTrust::absent:
            break;
        }
        // Without a trusted record no result is taken: results there refuse the run.
        if (!reuse.unrecorded.empty()) {
            findings.push_back(
                {Severity::problem,
                 run,
                 std::string(detail::unrecorded_results_form),
                 {std::to_string(reuse.unrecorded.size()), path_text(reuse.unrecorded.front())}});
        }
    }
    return findings;
}

} // namespace starbench::preprocessing
