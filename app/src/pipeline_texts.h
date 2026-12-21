// SPDX-License-Identifier: GPL-3.0-or-later

// The words of the Preprocessing window (pipeline_window.h) for what the engine's preprocessing
// (starbench/preprocessing_*.h) gives in English: the names of its processes, presets, kinds,
// roles and states; its findings (Finding, by their forms, plan_message_forms) and the texts of a
// run (the titles and notes of steps, the summaries, reasons and details of their reports, the
// remarks about masters), each in the user's language.
//
// Findings are translated by their form: a table here holds each form of plan_message_forms with
// the window's text in its place, and the values are put in, each translated where it is one of
// the engine's own words (a process, a role, a title of a group, a remark). The texts of a run are
// composed by the engine as free sentences (preprocessing_run.cpp); a second table holds their
// forms, and engine_text translates a text sentence by sentence, and a sentence whose form it
// does not know part by part (the parts a detail joins with "; "). What none of its forms covers
// stays as the engine wrote it; engine_text_known says whether a text was covered whole, which
// the tests check for every text of runs on synthetic frames.

#pragma once

#include <starbench/calibration.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_masters.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_run.h>
#include <starbench/preprocessing_settings.h>
#include <starbench/process_declaration.h>

#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace starbench::app::pipeline {

namespace pre = ::starbench::preprocessing;

/// The processes in the order the window shows them.
[[nodiscard]] const std::vector<pre::ProcessId>& shown_processes();

/// The declaration of a process's settings in the user's language (process_declaration through
/// translated_command_declaration), made once.
[[nodiscard]] const ProcessDeclaration& declaration(pre::ProcessId process);

/// "Calibration", "Star Alignment" ...: the declaration's label in the user's language.
[[nodiscard]] QString process_name(pre::ProcessId process);
/// "Quick", "Balanced", "Thorough".
[[nodiscard]] QString preset_name(pre::Preset preset);
/// "Problem", "Warning", "Note".
[[nodiscard]] QString severity_name(pre::Severity severity);
/// "Problems", "Warnings", "Notes".
[[nodiscard]] QString severity_heading(pre::Severity severity);
/// "waiting", "running", "done" ...
[[nodiscard]] QString state_name(pre::StepState state);
/// "Bias", "Darks", "Flats", "Lights".
[[nodiscard]] QString kind_name(pre::FrameKind kind);
/// "Bias", "Dark", "Flat", "Light": one frame's kind, as a menu names it.
[[nodiscard]] QString kind_singular(pre::FrameKind kind);
/// "Subtract", "Dark", "Flat", "Bias".
[[nodiscard]] QString role_name(pre::Role role);
/// "Fail", "Replace", "Skip".
[[nodiscard]] QString existing_name(ExistingResults existing);
/// "Remove", "Keep Calibrated", "Keep All".
[[nodiscard]] QString intermediates_name(pre::Intermediates intermediates);
/// "in groups", "in stacks", "in both".
[[nodiscard]] QString keep_apart_name(pre::KeepApartScope scope);
/// Where a finding belongs, as the rail names it: "Frames", "Masters", a process, "Run".
[[nodiscard]] QString place_name(const pre::Place& place);

/// The finding in the user's language.
[[nodiscard]] QString finding_text(const pre::Finding& finding);
/// Whether the table knows the form, and how many forms it knows.
[[nodiscard]] bool has_finding_text(std::string_view form);
[[nodiscard]] std::size_t finding_text_count();

/// A text of the engine's preprocessing in the user's language: a title or a note of a step, a
/// summary, reason or detail of a report, a part of a title.
[[nodiscard]] QString engine_text(const std::string& text);
/// Whether engine_text knows every sentence of the text (or every part of it).
[[nodiscard]] bool engine_text_known(const std::string& text);
/// A warning or a failure of a report, "<file>: <message>": the file as it is, the message in
/// the user's language where it is one the calibration's messages know (calibration_texts.h),
/// else as engine_text says it.
[[nodiscard]] QString report_line_text(const std::string& line);

/// The title of a group in the user's language (group_title).
[[nodiscard]] QString group_title(const pre::Group& group, const std::vector<pre::Frame>& frames);
/// The engine's remark about a master in the user's language.
[[nodiscard]] QString remark_text(const pre::Remark& remark, const std::vector<pre::Group>& groups,
                                  const std::vector<pre::Frame>& frames);
/// "512 MiB", "1.5 GiB".
[[nodiscard]] QString bytes_text(std::uint64_t bytes);

/// A tolerance of the exposures of a stack as the window shows it: "0 %", "1 %", "2 s", "any".
[[nodiscard]] QString exposure_tolerance_text(const pre::Tolerance& tolerance);
/// A tolerance as the user wrote it: a share ("1 %", "1%", "2,5 %"), seconds ("2 s") or any (as
/// the window names it, or "any"); none for other text.
[[nodiscard]] std::optional<pre::Tolerance> exposure_tolerance_from_text(const QString& text);
/// What the switches of the recognition of frames hold, short, for their folded section.
[[nodiscard]] QString recognition_summary(const pre::RecognitionOptions& options);
/// How the kind of a frame was found ("Dark, from IMAGETYP"), each value that came from
/// elsewhere than the header, and each value that the header and the path give differently, a
/// line each.
[[nodiscard]] QStringList recognised_lines(const pre::Frame& frame);
/// The time of a step's earlier run (StepReport::earlier, in UTC) in local time,
/// "2026-12-15 22:04"; the text as it is where it is no such time.
[[nodiscard]] QString earlier_time_text(const std::string& earlier);
/// The state of a step taken from an earlier run: "taken from the run of 2026-12-15 22:04".
[[nodiscard]] QString taken_state_text(const std::string& earlier);

/// The report of a run as text, in the user's language: the output folder, the room on disk,
/// the findings and each step with its state and report (Copy Report).
[[nodiscard]] QString report_text(const pre::Plan& plan,
                                  const std::vector<pre::StepReport>& reports);

} // namespace starbench::app::pipeline
