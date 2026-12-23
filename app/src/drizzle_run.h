// SPDX-License-Identifier: GPL-3.0-or-later

// Drizzle integration in the program (drizzle_frames, starbench/drizzle.h), for the Drizzle
// Integration window (drizzle_window.h) and the MCP tool drizzle_frames:
//
// - the declaration of the window's options, so that they show as a process's parameters do
//   (parameter_form.h): the grid and the drop, and the normalisation, rejection and weights
//   taken over from the Integration window's declaration (integration_run.h) with their texts;
// - the engine's options made from them;
// - the run on a thread of the pool, which writes the result and the weight map, each under a
//   temporary name renamed when complete;
// - the report for the console: the grid, a line per frame (its weight and rejected samples, or
//   why it was left out), the empty pixels and the warnings.

#pragma once

#include "background.h"
#include "integration_run.h"

#include <starbench/drizzle.h>
#include <starbench/process_declaration.h>

#include <QString>
#include <QStringList>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

class QObject;
class QThreadPool;

namespace starbench::app {

/// The options of the Drizzle Integration window as parameters: sections Drizzle,
/// Normalisation, Rejection, Weights and Output. The record, the output file, the weight-map
/// file and the weight keyword are the window's own.
[[nodiscard]] const ProcessDeclaration& drizzle_declaration();
/// The same in English, for the MCP server: the engine's declaration
/// (starbench::drizzle_integration_declaration, starbench/frame_commands.h).
[[nodiscard]] const ProcessDeclaration& drizzle_source_declaration();

/// The engine's options from the parameters of drizzle_declaration and the name of the weight
/// keyword.
[[nodiscard]] DrizzleOptions drizzle_options_from(const ParameterSet& parameters,
                                                  const QString& weight_keyword);

/// The weight map's file beside the output: its name with "_weights" before the extension.
[[nodiscard]] QString drizzle_weight_map_path(const QString& output);

/// What keeps an output file from being written, for the user: no absolute path, no FITS or
/// XISF name, a folder that is missing, or a file that exists without overwrite. Empty if
/// nothing does.
[[nodiscard]] QString drizzle_output_problem(const QString& path, bool overwrite);

/// What keeps an output file from being written although it may be replaced, for the user: it is
/// the registration record or one of its frames, used or not, by whatever name (the same file on
/// disk). record_file is empty for a record that is no file. Empty if nothing does.
[[nodiscard]] QString drizzle_input_problem(const QString& path, const QString& record_file,
                                            const RegistrationRecord& record);

/// What one run does.
struct DrizzleJob {
    /// The record, with only the frames to drizzle, and the folder its relative paths are
    /// looked for in.
    RegistrationRecord record;
    std::filesystem::path record_folder;
    DrizzleOptions options;
    std::filesystem::path output;
    /// Where the weight map goes, with DrizzleOptions::weight_map.
    std::filesystem::path weight_map;
    bool overwrite = false;
};

/// What a run made: the report, the files written and how long it took.
struct DrizzleResult {
    DrizzleReport report;
    std::filesystem::path output;
    std::filesystem::path weight_map;
    double seconds = 0.0;
};

using DrizzleOutcome = Outcome<DrizzleResult>;

/// Drizzles on a thread of pool and writes the files. done(outcome) is called on the thread of
/// receiver when it has ended, unless receiver is destroyed first; progress(fraction), if
/// given, there too. Setting cancel stops it; no file is written then. The first result, with
/// which the rejection compares the samples, is combined on device, with the same bits as on the
/// CPU; the report says where, and why the CPU did it where the device cannot be opened.
void run_drizzle(QThreadPool& pool, QObject* receiver, DrizzleJob job,
                 std::shared_ptr<std::atomic<bool>> cancel,
                 std::function<void(DrizzleOutcome)> done,
                 std::function<void(double)> progress = {}, IntegrationDevice device = {});

/// One line saying what was drizzled: the frames used of those listed, the output size and
/// scale, the drop shrink, the kernel, the rejection and the time.
[[nodiscard]] QString drizzle_summary(const DrizzleReport& report, double seconds);

/// The lines for the console after the summary: one per frame (its weight and the share of its
/// samples rejected, or why it was left out), the empty output pixels, where the first result was
/// combined if a GPU device was to do it, and the engine's warnings.
[[nodiscard]] QStringList drizzle_report_lines(const DrizzleReport& report);

/// The share of a frame's samples that the rejection left out, over all channels.
[[nodiscard]] double drizzle_rejected_share(const DrizzledFrame& frame);

} // namespace starbench::app
