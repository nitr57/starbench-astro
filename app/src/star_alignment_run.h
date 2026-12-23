// SPDX-License-Identifier: GPL-3.0-or-later

// Star Alignment in the program (register_frames, starbench/registration.h), for the Star
// Alignment window (star_alignment_window.h) and the MCP tool register_frames:
//
// - the declaration of the window's options, so that they show as a process's parameters do
//   (parameter_form.h), and the engine's options and output made from them;
// - the run on a thread of the pool;
// - the report for the console: the reference, a line per frame (its transformation and
//   residual, or why it failed or was left out) and the warnings.

#pragma once

#include "background.h"
#include "integration_run.h"

#include <starbench/frame_commands.h>
#include <starbench/process_declaration.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>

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

/// Drizzle needs the original samples and their transforms, before resampling.
struct AlignmentSource {
    RegistrationRecord record;
    FrameIO originals;
};

/// The name of the registration record in the output folder, when one is written.
inline constexpr const char* star_alignment_record_name = starbench::star_alignment_record_file;

/// The options of the Star Alignment window as parameters: sections Stars, Matching,
/// Resampling, Frame Acceptance and Output. Reference chooses the frame of the sharpest stars,
/// the frame marked in the list or an open image. The window also offers unsaved images
/// as a destination. The output folder, the suffix and the frame marked
/// as the reference are the window's own.
[[nodiscard]] const ProcessDeclaration& star_alignment_declaration();
/// The file options in English, for the MCP server: the engine's declaration
/// (starbench::star_alignment_declaration, starbench/frame_commands.h).
[[nodiscard]] const ProcessDeclaration& star_alignment_source_declaration();

/// The engine's options from the parameters of star_alignment_declaration; reference is the
/// frame marked as the reference, or the name of the open image, taken when the parameter
/// "reference" says so.
[[nodiscard]] RegistrationOptions
star_alignment_options_from(const ParameterSet& parameters,
                            const std::optional<std::filesystem::path>& reference);

/// Where and how the results are written: into folder, named with suffix, the registration
/// record (star_alignment_record_name) in the folder too if the parameter "output" asks for it.
[[nodiscard]] RegistrationOutput star_alignment_output_from(const ParameterSet& parameters,
                                                            const std::filesystem::path& folder,
                                                            const QString& suffix);

/// What a run made: the report and how long it took.
struct StarAlignmentResult {
    RegistrationReport report;
    double seconds = 0.0;
};

using StarAlignmentOutcome = Outcome<StarAlignmentResult>;

/// Registers the frames on a thread of pool. done(outcome) is called on the thread of receiver
/// when it has ended, unless receiver is destroyed first; progress(fraction), if given, there
/// too. Setting cancel stops it. Finished files stay. In-memory results are delivered together.
/// The frames are resampled on the GPU device where it can do it exactly, with the same results;
/// the report's device_note says why where the CPU did it instead.
void run_star_alignment(QThreadPool& pool, QObject* receiver,
                        std::vector<std::filesystem::path> frames, RegistrationOptions options,
                        RegistrationOutput output, std::shared_ptr<std::atomic<bool>> cancel,
                        std::function<void(StarAlignmentOutcome)> done,
                        std::function<void(double)> progress = {}, IntegrationDevice device = {});

/// One line saying what was registered: the frames registered, failed and left out of those
/// given, the reference, the folder or the record, and the time.
[[nodiscard]] QString star_alignment_summary(const RegistrationReport& report, double seconds);

/// The lines for the console after the summary: the reference and why it was chosen, one line
/// per frame (its model, pairs, residual, shift, rotation and scale, the distortion model if one
/// was fitted, the shift and scale of each channel if they were aligned each by itself, or why it
/// failed or was left out), where the frames were resampled, the engine's warnings, and
/// undersampled_caution where the reference's
/// stars are undersampled and frames were resampled.
[[nodiscard]] QStringList star_alignment_report_lines(const RegistrationReport& report);

/// The caution that stars of the median FWHM are undersampled, if it lies below
/// undersampled_fwhm (starbench/registration.h): what resampling does to them, and that Drizzle
/// Integration works from the frames without resampling them. Empty otherwise.
[[nodiscard]] QString undersampled_caution(double median_fwhm);

/// The shift and scale of each channel of a frame whose channels were aligned each by itself, or
/// that it kept the frame's transformation, in one sentence; empty for a frame without channels.
[[nodiscard]] QString star_alignment_channel_text(const RegisteredFrame& frame);

/// Why a frame failed or was left out, without the path that the engine's message starts with.
[[nodiscard]] QString star_alignment_reason(const RegisteredFrame& frame);

/// The words of a frame's status: "registered", "failed", "rejected" or "not_started".
[[nodiscard]] QString star_alignment_status_identifier(RegisteredFrame::Status status);

} // namespace starbench::app
