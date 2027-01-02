// SPDX-License-Identifier: GPL-3.0-or-later

// Integration of registered frames in the program (starbench/integration.h), for the
// Integration window (integration_window.h) and the MCP tool integrate_frames:
//
// - the declaration of the window's options, so that they show as a process's parameters do
//   (parameter_form.h), and the engine's options made from them;
// - the run on a thread of the pool, which also makes the documents of the images (the result
//   and its rejection maps), so that opening them costs the GUI thread nothing;
// - the report for the console: the methods, every frame's statistics and weight, the noise of
//   the result and the warnings.

#pragma once

#include "background.h"
#include "image_session.h"

#include <starbench/integration.h>
#include <starbench/process_declaration.h>

#include <QString>
#include <QStringList>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class QObject;
class QThreadPool;

namespace starbench::app {

/// The options of the Integration window as parameters: sections Combination, Normalisation,
/// Local Normalisation, Rejection, Weights, Outputs and Region. The weight keyword, the frame
/// marked as the reference and the folder of the local normalisation data are the window's own.
[[nodiscard]] const ProcessDeclaration& integration_declaration();

/// The engine's options from the parameters of integration_declaration, the name of the weight
/// keyword and the index of the marked reference frame.
[[nodiscard]] IntegrationOptions integration_options_from(const ParameterSet& parameters,
                                                          const QString& weight_keyword,
                                                          std::size_t reference);

/// Where the frames' local normalisation data (starbench/local_normalisation.h) are read from:
/// not at all, beside the frames (an empty folder) or in a folder.
struct LocalNormalisationSource {
    bool use = false;
    std::filesystem::path folder;
};

/// The source the parameters of integration_declaration choose, with the folder of the window.
[[nodiscard]] LocalNormalisationSource local_normalisation_source(const ParameterSet& parameters,
                                                                  const QString& folder);

/// What an integration made, ready to be opened as images.
struct IntegratedDocuments {
    RenderedDocument image;
    std::optional<RenderedDocument> low_rejection_map;
    std::optional<RenderedDocument> high_rejection_map;
    IntegrationReport report;
    /// How long the run took, in seconds.
    double seconds = 0.0;
};

using IntegrationOutcome = Outcome<std::shared_ptr<IntegratedDocuments>>;

/// Where the rejection and combination of a run, or the resampling of Star Alignment, go: the
/// device chosen when it started (the Device menu) and the pool that opens it; the CPU without a
/// pool.
struct IntegrationDevice {
    ComputeChoice choice;
    std::shared_ptr<GpuDevicePool> devices;
};

/// The GPU device of a run of integrate_frames, combine_frames or register_frames, opened from
/// the pool on the thread of the run; none for the CPU, or with the note for the report of an
/// integration (a sentence) and the bare reason where it could not be opened, the CPU then doing
/// the work.
struct OpenedIntegrationDevice {
    std::shared_ptr<GpuDevice> gpu;
    QString unopened;
    QString reason;
};
[[nodiscard]] OpenedIntegrationDevice open_integration_device(const IntegrationDevice& device);

/// The lines for a report on where the rejection and combination of a run ran: on the device,
/// with its rows of all rows and the pixels of them it left to the CPU (none if no device
/// combined any rows), and why the CPU did the work (the report's device_note), if it did.
[[nodiscard]] QStringList device_report_lines(const std::string& device, std::size_t device_rows,
                                              std::size_t rows, std::uint64_t cpu_pixels,
                                              const std::string& note);

/// Integrates the frames with the options on a thread of pool and makes the documents of the
/// images; with a local normalisation source that is used, the frames' data are read there
/// first. On a GPU device the result is the same, bit for bit; a device that cannot be opened
/// or cannot do it exactly leaves the work to the CPU, and the report's device_note says why.
/// done(outcome) is called on the thread of receiver when it has ended, unless receiver is
/// destroyed first; progress(fraction), if given, there too. Setting cancel stops it.
void run_integration(QThreadPool& pool, QObject* receiver,
                     std::vector<std::filesystem::path> frames, IntegrationOptions options,
                     std::shared_ptr<std::atomic<bool>> cancel,
                     std::function<void(IntegrationOutcome)> done,
                     std::function<void(double)> progress = {}, LocalNormalisationSource local = {},
                     IntegrationDevice device = {}, std::filesystem::path output_folder = {});

/// One line saying what was integrated and how: the frames used of those given, the
/// combination, the rejection, the weights, the reference and the time.
[[nodiscard]] QString integration_summary(const IntegrationReport& report, double seconds);

/// The lines for the console after the summary: one per frame (its weight, noise, scale and the
/// share of its samples rejected, or why it was left out), the noise of the result and its
/// reduction against the reference, the pixels where every sample was rejected, where the
/// rejection and combination ran, and the engine's warnings.
[[nodiscard]] QStringList integration_report_lines(const IntegrationReport& report);

/// The line of a report with the gain and read noise that sensor noise clipping used (the options
/// of an engine report), and whether the gain came from EGAIN; nothing with another rejection.
[[nodiscard]] QStringList sensor_model_report_lines(const IntegrationOptions& options);

/// The line of a report about the area all frames cover (starbench/common_area.h): its size,
/// where it lies, how much of the stack it keeps, the frames it asks and the frames that limit
/// it most (named by names, one per frame of the report); nothing where none was found.
[[nodiscard]] QStringList common_area_report_lines(const CommonArea& area, bool cropped,
                                                   const std::vector<QString>& names);

/// The share of a frame's samples of one channel that the rejection left out: rejected of the
/// pixels of the region, as a fraction.
[[nodiscard]] double rejected_share(const IntegrationReport& report, std::size_t rejected);

} // namespace starbench::app
