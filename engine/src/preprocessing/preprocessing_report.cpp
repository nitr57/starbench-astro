// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/preprocessing_report.h>

#include "preprocessing_json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace starbench::preprocessing {

namespace {

constexpr auto message_forms = std::to_array<std::string_view>({
    // The output folder and the run.
    "Choose an output folder.",
    "The output folder {1} is a file.",
    "There is nothing to do: add frames.",
    "The path {1} is longer than the system takes ({2} characters).",
    "The run needs {1} at its peak, but {2} are free on the drive of the output folder.",
    "The run needs {1} at its peak, and only {2} are free on the drive of the output folder.",
    "No file can be written in {1}.",
    "{1} exists already; choose Replace for existing results or another output folder.",
    // The run's record of an earlier run (the journal).
    "Another run of preprocessing writes into {1}: wait until it has ended, or choose another "
    "output folder.",
    "{1} of {2} steps are taken from an earlier run: their settings are unchanged, and their "
    "frames by path, size and time of change.",
    "{1} of {2} steps are taken from an earlier run: their settings are unchanged, and their "
    "frames by their content.",
    "The record of the earlier run in {1} is not trusted, as {2}: no result is taken from it.",
    "{1} exists already, but the record of the earlier run does not know it; choose Replace for "
    "existing results or another output folder.",
    "The output folder holds {1} result(s) of the plan, such as {2}, but no trusted record of the "
    "run that made them: Skip takes results only through that record. Choose Replace for "
    "existing results to make them again, or another output folder.",
    // Frames and masters.
    "{1} file(s) cannot be read and are left out.",
    "{1} file(s) are of unknown kind and are left out.",
    "{1}: the {2} fits with a doubt: {3}.",
    "{1}: no {2} fits: {3}.",
    "{1}: no master to calibrate them with.",
    "Groups sharing a master need the same overscan regions.",
    "{1}: overscan lies outside the frame.",
    "{1} is not made: Masters is off for these frames.",
    "The lights {1} are not calibrated: Calibration is off for them.",
    // Settings of the processes.
    "{1}: the setting {2} does not fit: {3}",
    "{1}: the setting {2} has no effect in Preprocessing; the file format of the run decides.",
    "{1}: the setting {2} has no effect in Preprocessing; the run's choice for existing results "
    "decides.",
    "{1}: the setting {2} has no effect in Preprocessing; a frame that fails never stops the "
    "others.",
    "{1}: the setting {2} has no effect in Preprocessing; calibrated lights are always 32-bit "
    "floating point.",
    "{1}: the setting {2} has no effect while Cosmetic Correction is on, whose settings decide.",
    "{1} has own settings of {2}, which is not among the frames of the plan; they are not used.",
    "{1} takes no own settings of a {3}: those of {2} are not used.",
    "Lights {1}: only {2} light(s); rejection needs at least {3}.",
    "{1}: only {2} light(s); rejection needs at least {3}.",
    "{1}: {2} lights are fewer than the {3} that the defects that recur need; none are looked "
    "for.",
    "The lights {1} are of a colour camera and are not debayered: registration mixes the colours "
    "of their filters, and their integration is grey.",
    "The lights {1} have a pattern of colour filters that Debayer does not know, such as X-Trans "
    "({2}). With Debayer off for them, they give a grey image without their colours.",
    "{1} file(s) hold several images; only the first image of each is used.",
    "The reference chosen for {1}, {2}, is not among its lights; the light of the sharpest stars "
    "is chosen in the run.",
    "Integration needs Star Alignment, which is off.",
    "{1} needs Integration, which is off.",
    "{1} needs {2}, which is off for {3}.",
    "The memory budget of {1} lies outside what a run takes ({2} to {3} MiB).",
    "Frame Review of {1}: {2} of its rules cannot be read and are left out.",
    // The review before integrating.
    "Review before integrating is on for {1} stack(s): the run of the Preprocessing window stops "
    "for their review before local normalisation and integration; the command line, Python and "
    "assistants do not stop and integrate the lights the rules keep.",
    "{1}: {2} light(s) are left out by hand at its review.",
    "{1} light(s) left out by hand are in no stack of the plan, such as {2}; they change nothing.",
    "{1} integrates lights of {2} exposures together: {3}.",
    "{1} weighs by a header keyword, which an arrangement does not name: choose the weights by "
    "noise, by PSF signal or by exposure time instead.",
    // Local normalisation.
    "{1} takes its reference from a file, which an arrangement does not name: choose the best "
    "frames or the best frame.",
    "{1} takes local normalisation data, but the stack is not normalised locally: switch Local "
    "Normalisation on or choose another normalisation.",
    "Lights of {1} have names in common: the data of its local normalisation are written beside "
    "the registered lights.",
    "{1}: the scale of {2} px needs lights of twice its size; {3} px is used, the largest that "
    "fits {4} x {5} px.",
    "{1}: the lights of {2} x {3} px are smaller than twice the least scale of Local "
    "Normalisation; the stack is integrated without it.",
    // Drizzled stacks.
    "{1} weights the lights by {2}, {3} by {4}: a stack and its drizzled stack are weighted "
    "differently.",
    // Colour images.
    "{1} has several stacks of {2}; the colour images take the one whose integration holds the "
    "most exposure, by the plan {3}.",
    "{1}: no colour image of the palette {2} is made: no stack of {3}.",
    "{1}: its stacks make no colour image: there are no stacks of red, green and blue, nor of "
    "H-alpha and O III.",
    "{1}: its stacks are cropped each to the area its own lights cover; the colour image {2} "
    "needs stacks of one size.",
});

std::string path_text(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string place_text(const Place& place) {
    std::string text;
    switch (place.kind) {
    case PlaceKind::frames:
        text = "Frames";
        break;
    case PlaceKind::masters:
        text = "Masters";
        break;
    case PlaceKind::run:
        text = "Run";
        break;
    case PlaceKind::process:
        text = place.process ? process_declaration(*place.process).label : std::string("Process");
        break;
    }
    return text;
}

std::string severity_heading(Severity severity) {
    switch (severity) {
    case Severity::problem:
        return "Problems";
    case Severity::warning:
        return "Warnings";
    case Severity::note:
        break;
    }
    return "Notes";
}

std::string state_text(StepState state) {
    switch (state) {
    case StepState::waiting:
        return "waiting";
    case StepState::running:
        return "running";
    case StepState::done:
        return "done";
    case StepState::done_with_failures:
        return "done with failures";
    case StepState::failed:
        return "failed";
    case StepState::not_run:
        return "not run";
    case StepState::cancelled:
        break;
    }
    return "cancelled";
}

void write_lines(detail::JsonWriter& json, std::string_view name,
                 const std::vector<std::string>& lines) {
    json.key(name);
    json.begin_array();
    for (const std::string& line : lines) {
        json.value(line);
    }
    json.end_array();
}

void write_paths(detail::JsonWriter& json, std::string_view name,
                 const std::vector<std::filesystem::path>& paths) {
    json.key(name);
    json.begin_array();
    for (const std::filesystem::path& path : paths) {
        json.value(path_text(path));
    }
    json.end_array();
}

std::size_t count_of(const Plan& plan, Severity severity) {
    return static_cast<std::size_t>(
        std::count_if(plan.findings.begin(), plan.findings.end(),
                      [&](const Finding& finding) { return finding.severity == severity; }));
}

/// The members of the plan's place and findings that a report and the findings alone share.
void write_findings(detail::JsonWriter& json, const Plan& plan) {
    json.member("output_folder", path_text(plan.output_folder));
    json.member("peak_bytes", plan.peak_bytes);
    json.member("final_bytes", plan.final_bytes);
    json.member("runnable", plan.runnable());
    json.key("findings");
    json.begin_array();
    for (const Finding& finding : plan.findings) {
        json.begin_object();
        json.member("severity", severity_identifier(finding.severity));
        json.member("place", place_kind_identifier(finding.place.kind));
        if (finding.place.process) {
            json.member("process", process_identifier(*finding.place.process));
        }
        if (finding.place.scope.kind != ScopeKind::all) {
            json.member(scope_kind_identifier(finding.place.scope.kind), finding.place.scope.key);
        }
        json.member("form", finding.form);
        write_lines(json, "values", finding.values);
        json.member("text", finding.text());
        json.end_object();
    }
    json.end_array();
}

void write_steps(detail::JsonWriter& json, const Plan& plan,
                 const std::vector<StepReport>& reports) {
    json.key("steps");
    json.begin_array();
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const Step& step = plan.steps[i];
        const StepReport waiting;
        const StepReport& report = i < reports.size() ? reports[i] : waiting;
        json.begin_object();
        json.member("kind", step_kind_identifier(step.kind));
        json.member("process", process_identifier(step.process));
        if (step.scope.kind != ScopeKind::all) {
            json.member(scope_kind_identifier(step.scope.kind), step.scope.key);
        }
        json.member("title", step.title);
        json.member("state", step_state_identifier(report.state));
        json.member("summary", report.summary);
        json.member("reason", report.reason);
        write_lines(json, "notes", step.notes);
        write_lines(json, "warnings", report.warnings);
        write_lines(json, "failures", report.failures);
        write_lines(json, "details", report.details);
        write_paths(json, "results", report.results);
        json.member("reference", path_text(report.reference));
        write_paths(json, "left_out", report.left_out);
        write_paths(json, "taken", report.taken);
        json.member("earlier", report.earlier);
        json.member("frames_done", static_cast<std::uint64_t>(report.frames_done));
        json.member("frames_failed", static_cast<std::uint64_t>(report.frames_failed));
        json.member("seconds", report.seconds);
        write_paths(json, "inputs", step.inputs);
        write_paths(json, "outputs", step.outputs);
        json.end_object();
    }
    json.end_array();
}

} // namespace

std::string message_text(std::string_view form, const std::vector<std::string>& values) {
    std::string text;
    for (std::size_t i = 0; i < form.size(); ++i) {
        if (form[i] == '{') {
            const std::size_t close = form.find('}', i);
            if (close != std::string_view::npos && close > i + 1) {
                std::size_t number = 0;
                bool digits = true;
                for (std::size_t j = i + 1; j < close; ++j) {
                    if (form[j] < '0' || form[j] > '9') {
                        digits = false;
                        break;
                    }
                    number = number * 10 + static_cast<std::size_t>(form[j] - '0');
                }
                if (digits && number >= 1 && number <= values.size()) {
                    text += values[number - 1];
                    i = close;
                    continue;
                }
            }
        }
        text += form[i];
    }
    return text;
}

std::span<const std::string_view> plan_message_forms() { return message_forms; }

std::string bytes_text(std::uint64_t bytes) {
    constexpr double mebibyte = 1024.0 * 1024.0;
    const double mib = static_cast<double>(bytes) / mebibyte;
    std::array<char, 32> buffer{};
    if (mib < 1024.0) {
        std::snprintf(buffer.data(), buffer.size(), "%.0f MiB", std::ceil(mib));
    } else {
        std::snprintf(buffer.data(), buffer.size(), "%.1f GiB", mib / 1024.0);
    }
    return buffer.data();
}

std::string run_time_text(double seconds) {
    const auto whole = static_cast<long long>(std::llround(std::max(0.0, seconds)));
    if (whole < 60) {
        return std::to_string(whole) + " s";
    }
    if (whole < 3600) {
        return std::to_string(whole / 60) + " min " + std::to_string(whole % 60) + " s";
    }
    return std::to_string(whole / 3600) + " h " + std::to_string(whole % 3600 / 60) + " min " +
           std::to_string(whole % 60) + " s";
}

std::string findings_text(const std::vector<Finding>& findings) {
    std::string text;
    for (const Severity severity : {Severity::problem, Severity::warning, Severity::note}) {
        std::string lines;
        std::size_t count = 0;
        for (const Finding& finding : findings) {
            if (finding.severity == severity) {
                lines += "  " + finding.text() + " (" + place_text(finding.place) + ")\n";
                ++count;
            }
        }
        if (count > 0) {
            text += severity_heading(severity) + " (" + std::to_string(count) + ")\n" + lines;
        }
    }
    return text;
}

namespace {

std::string header_text(const Plan& plan) {
    std::string text = "Preprocessing into " + path_text(plan.output_folder) + "\n";
    text += "Room on disk: " + bytes_text(plan.peak_bytes) + " at the peak, " +
            bytes_text(plan.final_bytes) + " at the end\n";
    return text;
}

std::string steps_text(const Plan& plan, const std::vector<StepReport>& reports) {
    std::string text = findings_text(plan.findings);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        const Step& step = plan.steps[i];
        const StepReport waiting;
        const StepReport& report = i < reports.size() ? reports[i] : waiting;
        text += "\n" + std::to_string(i + 1) + ". " + step.title + ": " + state_text(report.state) +
                "\n";
        if (!report.earlier.empty()) {
            text += "  Taken from the run of " + report.earlier + ".\n";
        }
        if (!report.summary.empty()) {
            text += "  " + report.summary + "\n";
        }
        if (!report.reason.empty()) {
            text += "  " + report.reason + "\n";
        }
        for (const std::string& note : step.notes) {
            text += "  Note: " + note + "\n";
        }
        for (const std::string& failure : report.failures) {
            text += "  Failed: " + failure + "\n";
        }
        for (const std::string& warning : report.warnings) {
            text += "  Warning: " + warning + "\n";
        }
        for (const std::string& detail : report.details) {
            text += "    " + detail + "\n";
        }
    }
    return text;
}

} // namespace

std::string report_text(const Plan& plan, const std::vector<StepReport>& reports) {
    return header_text(plan) + steps_text(plan, reports);
}

std::string run_report_text(const Plan& plan, const RunReport& report) {
    std::string text = header_text(plan);
    const bool taken = std::any_of(report.steps.begin(), report.steps.end(),
                                   [](const StepReport& step) { return !step.earlier.empty(); });
    text += "Time of this run: " + run_time_text(report.seconds) +
            (taken ? " (the steps taken from earlier runs not counted)\n" : "\n");
    if (!report.record_error.empty()) {
        text += "The final record of the run cannot be written: " + report.record_error + "\n";
    }
    if (!report.waiting.empty()) {
        std::string stacks;
        for (const PlannedStack& stack : plan.stacks) {
            if (std::find(report.waiting.begin(), report.waiting.end(), stack.stack.key) !=
                report.waiting.end()) {
                stacks += (stacks.empty() ? "" : ", ") + stack.title;
            }
        }
        text += "Waiting for the review of " + std::to_string(report.waiting.size()) +
                " stack(s): " + stacks + "; the run goes on when it is continued.\n";
    }
    return text + steps_text(plan, report.steps);
}

std::string report_json(const Plan& plan, const std::vector<StepReport>& reports) {
    detail::JsonWriter json;
    json.begin_object();
    write_findings(json, plan);
    write_steps(json, plan, reports);
    json.end_object();
    return json.text();
}

std::string run_report_json(const Plan& plan, const RunReport& report) {
    detail::JsonWriter json;
    json.begin_object();
    write_findings(json, plan);
    json.member("cancelled", report.cancelled);
    if (!report.record_error.empty()) {
        json.member("record_error", report.record_error);
    }
    json.member("seconds", report.seconds);
    write_lines(json, "waiting", report.waiting);
    write_lines(json, "log", report.log);
    write_steps(json, plan, report.steps);
    json.end_object();
    return json.text();
}

std::string findings_json(const Plan& plan) {
    detail::JsonWriter json;
    json.begin_object();
    write_findings(json, plan);
    json.member("problems", static_cast<std::uint64_t>(count_of(plan, Severity::problem)));
    json.member("warnings", static_cast<std::uint64_t>(count_of(plan, Severity::warning)));
    json.member("notes", static_cast<std::uint64_t>(count_of(plan, Severity::note)));
    json.end_object();
    return json.text();
}

} // namespace starbench::preprocessing
