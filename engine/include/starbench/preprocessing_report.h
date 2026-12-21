// SPDX-License-Identifier: GPL-3.0-or-later

// The report of a run of preprocessing (preprocessing_run.h) and the findings of its plan
// (preprocessing_plan.h), as text for people and as JSON for programs, and the message forms of
// the findings, which a program with a user interface translates as it translates the messages
// of the calibration (calibration_message_forms): the English form with {1}, {2} ... where its
// values go.

#pragma once

#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_run.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::preprocessing {

/// The form with its values put in for {1}, {2} ...; a placeholder without a value stays.
[[nodiscard]] std::string message_text(std::string_view form,
                                       const std::vector<std::string>& values);

/// Every message form of the findings of make_plan and system_findings.
[[nodiscard]] std::span<const std::string_view> plan_message_forms();

/// A size on disk: "850 MiB", "2.3 GiB".
[[nodiscard]] std::string bytes_text(std::uint64_t bytes);

/// A time as a run's report writes it: "12 s", "3 min 5 s", "1 h 2 min 5 s".
[[nodiscard]] std::string run_time_text(double seconds);

/// The findings as text: problems, warnings and notes, a line each with its place.
[[nodiscard]] std::string findings_text(const std::vector<Finding>& findings);

/// The report as text: the room on disk, the findings, then per step its title, state, summary,
/// notes, reason, failures, warnings and details. reports may be shorter than the steps (a run
/// that goes on): the steps without one are listed as waiting.
[[nodiscard]] std::string report_text(const Plan& plan, const std::vector<StepReport>& reports);
/// The report of a run as text: that of its steps, with the run's own time (RunReport::seconds,
/// the steps taken from earlier runs not counted) and the stacks a run stopped for the review
/// waits for, below the room on disk.
[[nodiscard]] std::string run_report_text(const Plan& plan, const RunReport& report);

/// The report as JSON: {"output_folder", "peak_bytes", "final_bytes", "runnable" (whether the
/// findings hold no problem), "findings": [...], "steps": [{"kind", "process", "scope", "title",
/// "state", "summary", "reason", "notes", "warnings", "failures", "details", "results",
/// "reference", "left_out", "taken", "earlier", "frames_done", "frames_failed", "seconds",
/// "inputs", "outputs"}]}.
[[nodiscard]] std::string report_json(const Plan& plan, const std::vector<StepReport>& reports);

/// The report of a run as JSON: that of report_json with "cancelled", "seconds" (the run's own
/// time), "waiting" (the keys of the stacks a run stopped for the review waits for) and "log"
/// (the lines of the run's log) besides.
[[nodiscard]] std::string run_report_json(const Plan& plan, const RunReport& report);

/// The findings alone as JSON, as the check gives them: {"output_folder", "peak_bytes",
/// "final_bytes", "runnable", "problems", "warnings", "notes" (their counts), "findings": [...]}.
[[nodiscard]] std::string findings_json(const Plan& plan);

} // namespace starbench::preprocessing
