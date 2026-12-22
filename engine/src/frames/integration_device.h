// SPDX-License-Identifier: GPL-3.0-or-later

// The rejection and combination of integrate_frames (starbench/integration.h) and combine_frames
// (starbench/frame_combination.h) on a GPU device: rows of the strips they read go to the device
// in chunks, one channel at a time, and frames/integration.comp rejects and combines every pixel
// there with the CPU's arithmetic, so that the result, the rejection maps and the counts are the
// CPU's bit for bit. The CPU's threads combine the other rows of each strip meanwhile: the device
// takes rows from the top of the strip and the threads from the bottom until they meet, the
// device as many at a time as the speeds of the two say (see DeviceIntegration::share). Everything
// else of a run stays on the CPU: reading, the statistics, noise and weights of the frames, the
// local normalisation's spline rows, the evaluation of the result.

#pragma once

#include "frames/frame_set.h"
#include "frames/normalisation_model.h"
#include "gpu/gpu_common.h"

#include <starbench/gpu.h>
#include <starbench/integration.h>
#include <starbench/process.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

/// What the device needs of a run of integrate_frames or combine_frames, as they prepare it.
struct DeviceIntegrationRun {
    /// The options of the run (its rejection, combination and their settings).
    const IntegrationOptions* options = nullptr;
    /// Frames used, channels, and the width and first column of the region.
    std::size_t frames = 0;
    std::size_t channels = 0;
    std::size_t width = 0;
    std::size_t first_column = 0;
    /// Per channel and frame used, at c x frames + k: the rejection normalisation's offset,
    /// scale and reference, the output normalisation's offset, scale and reference, the weight,
    /// and for sensor noise clipping the factor of the model's noise (SensorSample::factor; 1
    /// otherwise; with local normalisation for the rejection the frame's excess, which the
    /// kernel multiplies by the scale at the pixel).
    std::vector<std::array<double, 8>> parameters;
    /// One parameter set per Bayer site of a single-channel master flat.
    bool cfa_sites = false;
    /// Local normalisation: whether its maps enter the result and the rejection, the taps of
    /// the region's columns and their positions from the middle of the frames, and the length
    /// of a row of a frame: the spline coefficients of its offsets, then its brightness scale
    /// at the row's middle and the scale's slope along the row (DeviceStripOutput::
    /// coefficients); empty taps without. Where local normalisation applies, the scale at a
    /// pixel replaces the normalisation's scale of that side.
    bool local_output = false;
    bool local_rejection = false;
    std::span<const BSplineSurface::Taps> column_taps;
    std::span<const double> column_positions;
    std::size_t row_length = 0;
    /// combine_frames: a master subtracted from every sample before anything else (its rows come
    /// from DeviceStripOutput::subtracted; a sample counts as non-finite where the difference is
    /// not finite), and its sigma test and percentile clipping, which reject nothing where they
    /// would reject every kept sample.
    bool subtract = false;
    bool keep_some = false;
    /// integrate_frames_with_spread (frames/integration_frames.h): the standard deviation of the
    /// kept samples of every pixel, their number and their mean's offset from the result go to
    /// DeviceStripOutput::spread, kept and offset too.
    bool spread = false;
    /// Large-scale rejection on the sides the options switch on: every strip is shared twice,
    /// first with DeviceStripOutput::rejected, then with DeviceStripOutput::area.
    bool large_scale = false;
};

/// The most frames the device combines; a run of more is combined on the CPU.
inline constexpr std::size_t most_device_frames = 512;

/// The most pixels of a chunk the device takes at once when the context sets no limit
/// (GpuExecution::max_tile_pixels).
inline constexpr std::size_t preferred_device_chunk_pixels = std::size_t{1} << 24U;

/// Why the device cannot reject and combine the run exactly, as a sentence for the report (the
/// device named, ending with a full stop); nothing if it can. allowance is what the run may take
/// of the device's memory (gpu_memory_allowance, asked once for the run). max_pixels is
/// GpuExecution::max_tile_pixels: the most pixels of one chunk, 0 for the device's choice.
[[nodiscard]] std::optional<std::string>
device_integration_refusal(const GpuDeviceInfo& device, const GpuMemoryAllowance& allowance,
                           const DeviceIntegrationRun& run, std::size_t max_pixels);

/// The device memory a run needs: for chunks of one row, and for the chunks it takes without a
/// limit of memory (the most it would use).
struct DeviceIntegrationMemory {
    std::uint64_t least = 0;
    std::uint64_t wanted = 0;
};

/// The device memory of the run, for reserving it (reserve_gpu_memory in gpu/gpu_common.h)
/// before DeviceIntegration is made with what was reserved. max_pixels as for
/// device_integration_refusal.
[[nodiscard]] DeviceIntegrationMemory device_integration_memory(const GpuDeviceInfo& device,
                                                                const DeviceIntegrationRun& run,
                                                                std::size_t max_pixels);

/// The bytes of the buffers of a run's chunks (DeviceIntegration with sets sets of chunks, 1 or
/// 2), each of which the device must allow (GpuDeviceInfo::max_buffer_size), and the rows of a
/// chunk (0 if not even one row fits). Each set has its samples and coefficients; the results,
/// counters, row factors and constants are one each. A buffer without contents (the
/// coefficients without local normalisation, the row factors without averaged sigma clipping)
/// still holds a word. allowance and max_pixels as for device_integration_refusal.
struct DeviceIntegrationBuffers {
    std::size_t rows = 0;
    std::size_t sets = 1;
    std::uint64_t samples = 0;
    std::uint64_t coefficients = 0;
    std::uint64_t results = 0;
    std::uint64_t counters = 0;
    std::uint64_t row_factors = 0;
    std::uint64_t constants = 0;

    /// The bytes of all the buffers of the chunks: what the run holds on the device.
    [[nodiscard]] std::uint64_t total() const noexcept {
        return sets * (samples + coefficients) + results + counters + row_factors + constants;
    }
};
[[nodiscard]] DeviceIntegrationBuffers
device_integration_buffers(const GpuDeviceInfo& device, const GpuMemoryAllowance& allowance,
                           const DeviceIntegrationRun& run, std::size_t max_pixels,
                           std::size_t sets = 1);

/// The counts kept per frame used and channel: samples rejected low and high, left out by the
/// range rejection below and above, and non-finite.
inline constexpr std::size_t frame_counters = 5;

/// The counts of one strip as integrate_frames keeps them.
struct StripCounts {
    /// Per frame used and channel, at (k x channels + c) x frame_counters.
    std::vector<std::uint64_t> frames;
    /// Non-finite samples.
    std::uint64_t non_finite = 0;
    /// Per channel: pixels whose every sample was rejected.
    std::vector<std::uint64_t> all_rejected;
};

/// Where the device's results go, and the CPU's part in them.
struct DeviceStripOutput {
    /// The row of the result, of the low and of the high rejection map (null without maps) for
    /// channel c and row r of the strip, from the region's first column.
    std::function<float*(std::size_t c, std::size_t r)> result;
    std::function<float*(std::size_t c, std::size_t r)> low_map;
    std::function<float*(std::size_t c, std::size_t r)> high_map;
    /// The row of the spread of the kept samples (kept_deviation of frames/integration_pixel.h)
    /// for channel c and row r of the strip, from the region's first column; null without it.
    std::function<float*(std::size_t c, std::size_t r)> spread;
    /// The row of the number of kept samples (KeptSpread::kept), as spread; null without it.
    std::function<std::uint16_t*(std::size_t c, std::size_t r)> kept;
    /// The row of the kept samples' mean less the result (KeptSpread::offset), as spread.
    std::function<float*(std::size_t c, std::size_t r)> offset;
    /// Local normalisation: fills the rows of every frame used (DeviceIntegrationRun::
    /// row_length), frame after frame, for channel c and row r of the strip (frames x row_length
    /// values).
    std::function<void(std::size_t c, std::size_t r, std::span<double> rows)> coefficients;
    /// With DeviceIntegrationRun::subtract: the row of the master for channel c and row r of the
    /// strip, from the region's first column.
    std::function<const float*(std::size_t c, std::size_t r)> subtracted;
    /// With DeviceIntegrationRun::large_scale, one of the two: the row of a mask of frame k, of
    /// the samples rejected low or high, for channel c and row r of the strip, a bit per column of
    /// the region (bit x % 8 of byte x / 8). Asked only for the sides the options switch on.
    /// With rejected, the device only rejects and sets the bits of the samples it rejects (it
    /// writes no result or map, and the counts mean nothing); with area, it rejects the samples
    /// kept inside it as well.
    std::function<std::uint8_t*(std::size_t k, bool high, std::size_t c, std::size_t r)> rejected;
    std::function<const std::uint8_t*(std::size_t k, bool high, std::size_t c, std::size_t r)> area;
    /// Rejects and combines pixels on the CPU, each given as (row of the strip, column of the
    /// region), in channel c: writes their result and maps and adds their counts.
    std::function<void(std::size_t c, std::span<const std::pair<std::size_t, std::size_t>> pixels,
                       StripCounts& counts)>
        on_cpu;
};

/// The CPU's part of a shared strip: combines row r of the strip in channel c, columns
/// column_begin to column_end of the region, and adds the counts to the run's. Called from
/// several threads at once, for parts that do not overlap.
using CpuStripWork = std::function<void(std::size_t r, std::size_t c, std::size_t column_begin,
                                        std::size_t column_end)>;

/// What the device did of one strip that DeviceIntegration::share shared.
struct SharedStrip {
    /// The counts of the rows the device combined (with those of the pixels it left to the CPU).
    StripCounts counts;
    /// The rows of the strip the device combined, all channels of each.
    std::size_t device_rows = 0;
    /// If the device failed: why (GpuError::what), and the first row of the strip it had taken
    /// but not combined; the CPU combined those rows. Empty otherwise.
    std::string failure;
    std::size_t failed_row = 0;
};

/// The device's part of one run. Not thread-safe; one strip at a time.
class DeviceIntegration {
  public:
    /// Compiles the kernel for the run and makes the device's buffers, sized as
    /// device_integration_refusal allows with the same allowance. Throws GpuError (GpuMemoryError
    /// where the device has less memory free than asked).
    DeviceIntegration(GpuDevice& device, const DeviceIntegrationRun& run, std::size_t max_pixels,
                      const GpuMemoryAllowance& allowance);
    ~DeviceIntegration();
    DeviceIntegration(const DeviceIntegration&) = delete;
    DeviceIntegration& operator=(const DeviceIntegration&) = delete;
    DeviceIntegration(DeviceIntegration&&) = delete;
    DeviceIntegration& operator=(DeviceIntegration&&) = delete;

    /// Combines every row of every channel of the strip, the region's columns, the device and the
    /// context's threads together, and returns what the device did; the CPU's part goes through
    /// cpu. The device takes rows from the top of the strip on a thread of its own, a piece at a
    /// time, which it combines chunk by chunk, uploading each while the kernel combines the one
    /// before where it has two sets of buffers; the threads take parts of rows of one channel from
    /// the bottom, one at a time, until nothing is left: whoever is faster takes more, and neither
    /// waits for the other but for the last chunk or part it took. The device takes as many rows
    /// at once (after its first piece at most a chunk) as it will have
    /// combined when the threads have combined the rest, by the speeds of both measured on the
    /// run so far (at first those of the last run of the same kind in the process, see
    /// integration_device.cpp); none where it would not make the strip faster, such as a device
    /// whose work slows the threads as much as it adds, but for one row now and then to measure
    /// it again. If the device fails, the CPU combines the rows it took and had not finished, and
    /// it takes no more (failed() is then true). Progress is reported on the calling thread.
    /// Throws ProcessCancelled and what cpu throws.
    [[nodiscard]] SharedStrip share(const FrameStrip& strip, const DeviceStripOutput& output,
                                    const CpuStripWork& cpu, const ExecutionContext& context);

    /// Whether the device failed in share.
    [[nodiscard]] bool failed() const noexcept { return failed_; }
    /// Pixels the device left to the CPU so far.
    [[nodiscard]] std::uint64_t pixels_on_cpu() const noexcept { return pixels_on_cpu_; }

  private:
    struct Sharing;

    /// Rows of the strip in one channel, which the device combines at once, and the set of
    /// buffers it uses.
    struct Chunk {
        std::size_t first_row = 0;
        std::size_t rows = 0;
        std::size_t channel = 0;
        std::size_t set = 0;
        /// Whether its spline coefficients are all within the device's exact range.
        bool exact = true;
        bool odd_row = false;
        /// Whether its samples rejected are marked rather than combined.
        bool marks = false;
    };
    /// The buffers of a chunk's samples and spline coefficients.
    struct ChunkSet {
        GpuBuffer samples;
        GpuBuffer coefficients;
    };

    /// Copies the samples of the chunk (its spline coefficients and large-scale areas too) into
    /// its set of buffers and sets chunk.exact, odd_row and marks. Throws GpuError.
    void upload(const FrameStrip& strip, Chunk& chunk, const DeviceStripOutput& output);
    /// Submits the kernel of an uploaded chunk, without waiting for it. Throws GpuError.
    void submit(const Chunk& chunk);
    /// Waits for the kernel of the chunk, writes its results and adds its counts; pixels the
    /// device leaves to the CPU (see frames/integration.comp) go to output.on_cpu meanwhile.
    /// Throws GpuError and what output.on_cpu throws.
    void finish(const Chunk& chunk, const DeviceStripOutput& output, StripCounts& counts);
    /// The sides of the large-scale rejection, high or not.
    [[nodiscard]] std::vector<bool> large_scale_sides() const;

    GpuDevice& device_;
    const DeviceIntegrationRun& run_;
    /// The most rows of a chunk, and of the first chunk of a stream (see share).
    std::size_t chunk_rows_ = 0;
    std::size_t first_rows_ = 0;
    std::size_t chunk_pixels_ = 0;
    GpuKernel kernel_;
    /// One set, or two that the host writes directly, used in turn.
    std::vector<ChunkSet> sets_;
    std::vector<double> coefficient_rows_;
    GpuBuffer constants_;
    GpuBuffer results_;
    GpuBuffer counters_;
    /// Averaged sigma clipping: the factor of every row of the chunk (see integration.comp).
    GpuBuffer rows_;
    std::uint32_t table_words_ = 0;
    std::uint32_t critical_words_ = 0;
    std::uint32_t tap_words_ = 0;
    std::uint64_t pixels_on_cpu_ = 0;
    bool failed_ = false;
    /// The kind of work, for the speeds remembered in the process, and the speeds measured.
    std::string kind_;
    std::unique_ptr<Sharing> sharing_;
};

/// For tests: the device's share of the rows of every strip from now on (1 for all of them), taken
/// at the start of each strip, or 0 for the measured one.
void set_device_integration_share(double share) noexcept;

/// For tests: from now on one set of chunk buffers, as on a device whose memory the host cannot
/// write directly (false: two sets where it can).
void one_device_chunk_set(bool one) noexcept;

/// For tests: from now on the device takes this long more for each row of each channel it
/// combines, as a slow device would (0 for none); and forgets the speeds remembered in the
/// process.
void slow_device_integration(double seconds_per_row) noexcept;

/// The steps of a chunk on the device, for fail_device_integration.
enum class DeviceIntegrationStep {
    /// Its samples going to the device, while the kernel of the chunk before may run.
    upload,
    /// Its kernel being submitted.
    kernel,
    /// Waiting for its kernel, the next chunk uploaded.
    wait,
    /// Its results coming back.
    download,
};

/// For tests: the chunk with this number, counted from 1 over every chunk of every
/// DeviceIntegration from now on, fails at the step with GpuError as a lost device would; 0 for
/// none.
void fail_device_integration(std::size_t chunk, DeviceIntegrationStep step) noexcept;

/// For tests: the kernel run with this number fails as it is submitted; the same as
/// fail_device_integration(run, DeviceIntegrationStep::kernel).
void fail_device_integration_run(std::size_t run) noexcept;

} // namespace starbench::detail
