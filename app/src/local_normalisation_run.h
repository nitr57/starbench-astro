// SPDX-License-Identifier: GPL-3.0-or-later

// Local normalisation of registered frames in the program (starbench/local_normalisation.h), for
// the Local Normalisation window (local_normalisation_window.h):
//
// - the declaration of the window's options, so that they show as a process's parameters do
//   (parameter_form.h), and the engine's options made from them;
// - the run on a thread of the pool;
// - the report for the console: the reference, a line per frame (its star signal, brightness
//   scale, the stars it came from, the range of its offsets and the share of outliers, or why it
//   failed) and the warnings.

#pragma once

#include "background.h"
#include "integration_run.h"
#include "open_image_input.h"

#include <starbench/local_normalisation.h>
#include <starbench/process_declaration.h>

#include <QString>
#include <QStringList>

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

class QObject;
class QThreadPool;

namespace starbench::app {

/// The options of the Local Normalisation window as parameters: sections Reference, Model,
/// Outliers, Stars, Samples and Outputs. The reference file, the output folder and the suffix of
/// the normalised frames are the window's own.
[[nodiscard]] const ProcessDeclaration& local_normalisation_declaration();

/// The name of the reference that the window saves into the output folder when asked to.
[[nodiscard]] QString saved_reference_name();

/// The engine's options from the parameters of local_normalisation_declaration, the reference
/// file (used when the reference is a file), the output folder and the suffix of the normalised
/// frames.
[[nodiscard]] LocalNormalisationOptions
local_normalisation_options_from(const ParameterSet& parameters, const QString& reference_file,
                                 const QString& output_folder, const QString& suffix);

/// What a run did, and how long it took.
struct LocalNormalisationRun {
    LocalNormalisationReport report;
    double seconds = 0.0;
};

using LocalNormalisationOutcome = Outcome<std::shared_ptr<LocalNormalisationRun>>;

/// Normalises the frames locally with the options on a thread of pool. done(outcome) is called
/// on the thread of receiver when it has ended, unless receiver is destroyed first;
/// progress(fraction), if given, there too. Setting cancel stops it. The reference of the best
/// frames is combined on device, with the same bits as on the CPU; the report says where, and why
/// the CPU did it where the device cannot be opened.
void run_local_normalisation(QThreadPool& pool, QObject* receiver,
                             std::vector<std::filesystem::path> frames,
                             LocalNormalisationOptions options,
                             std::shared_ptr<std::atomic<bool>> cancel,
                             std::function<void(LocalNormalisationOutcome)> done,
                             std::function<void(double)> progress = {},
                             IntegrationDevice device = {});

/// compute_local_normalisation on the thread of the caller with the reference combined on device,
/// as run_local_normalisation does it.
[[nodiscard]] LocalNormalisationReport
normalise_on_device(const std::vector<std::filesystem::path>& frames,
                    const LocalNormalisationOptions& options, ExecutionContext context,
                    const IntegrationDevice& device);

/// One line saying what was done: the frames normalised, invalid and failed of those given, the
/// scale, the reference and the time.
[[nodiscard]] QString local_normalisation_summary(const LocalNormalisationReport& report,
                                                  double seconds);

/// The lines for the console after the summary: one per frame, where the reference was combined
/// if a GPU device was to do it, and the warnings.
[[nodiscard]] QStringList local_normalisation_report_lines(const LocalNormalisationReport& report);

/// The name of the measure a frame's weight holds by the criterion of the best frames, as the
/// heading of a column: "Star signal", "PSF signal weight" or "Star count".
[[nodiscard]] QString ranking_measure_heading(ReferenceCriterion criterion);

/// The range of a frame's offsets per channel, "-0.0021 to 0.0034", channels separated by
/// commas.
[[nodiscard]] QString offsets_text(const NormalisedFrame& frame);

/// A frame's brightness scale per channel: k at the middle of the frame, with how much it
/// changes across the frame where it does, "1.0234 (4.10 % across)", channels separated by
/// commas.
[[nodiscard]] QString scale_text(const NormalisedFrame& frame);

/// The values of the channels, "0.0123" or "0.0123, 0.0145, 0.0201".
[[nodiscard]] QString channel_values_text(const std::vector<double>& values, int digits = 4);

} // namespace starbench::app
