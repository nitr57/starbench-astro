// SPDX-License-Identifier: GPL-3.0-or-later

// The device's part of integrate_frames; frames/integration_device.h describes it and
// frames/integration.comp the kernel and its exactness.
//
// Memory. The device holds chunks of rows of one channel: the samples of every frame used
// (4 bytes per sample) and of the master subtracted from them, if any, and, with local
// normalisation, the rows of spline coefficients and scales of every frame (8 bytes a value), and
// with large-scale rejection its areas (a bit per sample and side); and once, for the chunk the
// kernel combines, the result and the two maps (12 bytes per pixel; where they need more, the
// marks of the samples a large-scale rejection finds first, a bit per sample and side) and the
// list of pixels left to the CPU (4 bytes per pixel). Where the host can write the device's
// memory directly (create_upload_buffer: resizable BAR on a discrete GPU, the shared memory of an
// integrated or software device), there are two sets of samples and coefficients of chunks of at
// most stream_chunk_pixels pixels, so that the host fills one while the kernel combines the
// other; elsewhere one set of chunks as large as allowed, at most preferred_device_chunk_pixels
// pixels, since a copy through staging waits for the running kernel anyway and every chunk costs
// a kernel's tail. Either way the chunks hold as many rows as fit the device's largest buffer
// and, with the constants and the counters, what a process may take of its memory when the run
// starts (gpu_memory_allowance in gpu/gpu_common.h, as for the tile loop), and at most the limit
// the context sets (GpuExecution::max_tile_pixels); the two smaller sets need less memory than
// the one large set. The samples reach the device from the strip buffers of read_strips directly
// or through the device's staging memory, without a host buffer of their own; the results go
// straight into the result and the maps. On the host the device path holds nothing beyond what
// the CPU path holds but the coefficient rows of one chunk.
//
// Sharing a strip. The device's thread streams the rows it takes chunk by chunk: it uploads the
// next chunk while the kernel combines the one before, then reads that one's results and starts
// the kernel on the next (with two sets; with one, upload, kernel and download follow one
// another). The device and the threads share a strip as a queue: the device takes whole rows
// from the top, as many at a time as it will combine while the threads combine the rest, after
// its first piece at most a chunk at a time so that its next chunks follow both speeds, and the
// threads take parts of a row of one channel (at least 512 pixels, at most 16 to a row) from the
// bottom, one at a time, until the two meet; whoever finishes early takes more of what is left,
// so that neither waits for the other longer than the device's last chunk or a thread's last
// part. The speeds come from the run itself: the device's as a latency plus a time per row of
// one channel, a straight line through its times from the start of a stream (rows taken while
// it was idle) to the end of each block of rows it took (least squares; the first pieces are of
// different sizes for it); while a stream runs, what it still needs is that line at the rows
// taken in the stream less the time since its start. The threads' speeds are their time per row
// of one channel, kept apart for parts they combined while the device was working and while it
// was not, since the device's feeding slows them.
// Older measurements count half at every strip. Where the device does not shorten the strip by
// more than 2 % over the threads alone, as with a software device that runs on the same cores,
// it takes nothing, but one row now and then to measure it again, where the threads have more
// than eight times as long to work. What the speeds were at the end of a run is kept in the
// process (never on disk) for the next run of the same kind (device, kernel, frames, width,
// channels, threads), which starts from it with its first piece halved; the run's first
// measurements replace it, so that a change of load since costs at most part of a first strip.
// One thread fewer works for the CPU while the device does, so that the thread that feeds the
// device does not wait for a core. Which rows the device takes changes nothing in the result:
// every pixel is computed alike on either.

#include "frames/integration_device.h"
#include "frames/integration_frames.h"

#include "frames/integration_pixel.h"
#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"
#include "process/parallel.h"

#include "kernels/integration.comp.h"

#include <starbench/statistics.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <future>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace starbench::detail {

namespace {

/// The chunk and step of fail_device_integration, and the chunks counted at each step so far.
std::atomic<std::size_t> failing_chunk{0};
std::atomic<int> failing_step{0};
std::array<std::atomic<std::size_t>, 4> chunks_so_far{};

/// Counts a chunk at a step; whether fail_device_integration chose it.
bool failing(DeviceIntegrationStep step) {
    const auto index = static_cast<std::size_t>(step);
    const std::size_t number = chunks_so_far[index].fetch_add(1) + 1;
    return number == failing_chunk.load() && failing_step.load() == static_cast<int>(step);
}

GpuError simulated_failure(const GpuDevice& device) {
    return GpuError(device.info().name +
                    ": the device stopped working (a failure simulated by a test)");
}

/// The pixels of a chunk, and of the first chunk of a stream, where the host writes the chunks'
/// buffers directly (see the top of this file).
constexpr std::size_t stream_chunk_pixels = std::size_t{1} << 20U;
constexpr std::size_t first_chunk_pixels = std::size_t{1} << 18U;
/// The share of set_device_integration_share.
std::atomic<double> forced_share{0.0};
/// Whether one_device_chunk_set was asked for.
std::atomic<bool> one_set{false};
/// The delay of slow_device_integration, in seconds per row of one channel.
std::atomic<double> added_seconds{0.0};

/// The speeds of the device and of one of the CPU's threads on one kind of run, 0 where not
/// measured.
struct Speeds {
    /// The device's seconds for a piece: latency plus unit times the units (rows of one channel)
    /// of the piece.
    double latency = 0.0;
    double unit = 0.0;
    /// Seconds per unit of one thread while the device works, and while it does not.
    double busy_unit = 0.0;
    double idle_unit = 0.0;
};

/// The speeds at the end of the last run of each kind in the process.
std::mutex remembered_mutex;
std::map<std::string, Speeds> remembered;

/// The threads the CPU leaves to the thread that feeds the device while they share a strip.
constexpr unsigned device_thread_reserve = 1;
/// The device takes part where the threads and the device together are faster than the threads
/// alone by more than this factor.
constexpr double worth_it = 1.02;
/// The threads' units are parts of a row of one channel: at least this wide, unless the row is
/// narrower, and at most this many of a row.
constexpr std::size_t smallest_part = 512;
constexpr std::size_t most_parts = 16;

/// The kernel's parameter block; mirrors Parameters of integration.comp.
struct KernelParameters {
    std::uint32_t pixels = 0;
    std::uint32_t width = 0;
    std::uint32_t frames = 0;
    std::uint32_t group_columns = 0;
    std::uint32_t flags = 0;
    std::uint32_t combination = 0;
    std::uint32_t min_max_low = 0;
    std::uint32_t min_max_high = 0;
    std::uint32_t frame_words = 0;
    std::uint32_t table_words = 0;
    std::uint32_t tap_words = 0;
    std::uint32_t row_length = 0;
    std::uint32_t redo_capacity = 0;
    std::uint32_t critical_words = 0;
    std::uint32_t pass = 0;
};

constexpr std::uint32_t range_low_flag = 1U;
constexpr std::uint32_t range_high_flag = 2U;
constexpr std::uint32_t clip_low_flag = 4U;
constexpr std::uint32_t clip_high_flag = 8U;
constexpr std::uint32_t local_output_flag = 16U;
constexpr std::uint32_t local_rejection_flag = 32U;
constexpr std::uint32_t map_range_flag = 64U;
constexpr std::uint32_t keep_some_flag = 128U;
constexpr std::uint32_t cfa_sites_flag = 256U;
constexpr std::uint32_t odd_row_flag = 512U;
constexpr std::uint32_t large_scale_low_flag = 1024U;
constexpr std::uint32_t large_scale_high_flag = 2048U;
constexpr std::uint32_t mark_rejected_flag = 4096U;

/// The doubles at the start of the constants (see integration.comp), and the words per frame
/// and per column tap.
constexpr std::size_t setting_count = 23;
constexpr std::size_t setting_words = 2 * setting_count;
constexpr std::size_t frame_words = 16;
constexpr std::size_t tap_words = 12;
/// Counters before the list of pixels left to the CPU: frame_counters per frame and three.
std::size_t counter_words(std::size_t frames) { return frame_counters * frames + 3; }

/// The settings in the order of integration.comp.
std::array<double, setting_count> settings_of(const IntegrationOptions& options) {
    return {options.range_low_limit, options.range_high_limit, options.sigma_low,
            options.sigma_high, options.percentile_low, options.percentile_high,
            options.sensor_gain,
            // As PixelRejector::sensor_noise computes it.
            options.sensor_read_noise / options.sensor_gain, options.sensor_scale_noise,
            options.sensor_full_scale, winsorising_bound, documented_winsorising_correction,
            winsorising_convergence, mad_to_standard_deviation, robust_winsorising_correction,
            options.winsorisation_cutoff, options.linear_fit_low, options.linear_fit_high,
            linear_fit_on_line, least_linear_fit_spread, linear_fit_deviations,
            options.esd_outliers, options.esd_low_relaxation};
}

/// Whether the device's arithmetic reproduces a parameter exactly: 0, or a magnitude from 2^-200
/// to 2^200 (see integration.comp).
bool safe(double value) {
    if (value == 0.0) {
        return !std::signbit(value);
    }
    const double magnitude = std::abs(value);
    return magnitude >= 0x1p-200 && magnitude <= 0x1p200;
}

/// The sizes of a chunk on a device.
struct ChunkLayout {
    std::size_t rows = 0;
    std::size_t constant_words = 0;
    std::size_t coefficient_words_per_row = 0;
    /// Words of device memory per row of a chunk, and besides the rows.
    std::uint64_t row_words = 0;
    std::uint64_t fixed_words = 0;

    /// Bytes of device memory with chunks of that many rows.
    [[nodiscard]] std::uint64_t bytes(std::uint64_t chunk_rows) const noexcept {
        return 4 * (fixed_words + chunk_rows * row_words);
    }
};

/// Whether the run measures the factor of averaged sigma clipping on every row first.
bool measures_rows(const DeviceIntegrationRun& run) {
    return run.options->rejection == IntegrationRejection::averaged_sigma_clipping;
}

/// The words of the rows buffer per row of a chunk (see integration.comp).
std::size_t row_words_of(const DeviceIntegrationRun& run) { return measures_rows(run) ? 3 : 0; }

/// The planes of the results buffer: the value, the two maps, and with the spread its plane,
/// that of the number of kept samples and that of their mean's offset (see integration.comp).
std::size_t result_planes(const DeviceIntegrationRun& run) { return run.spread ? 6 : 3; }

/// The words of a row of a mask of the large-scale rejection, and of the masks of every frame, low
/// and high, per row of a chunk (see integration.comp).
std::size_t mask_row_words(const DeviceIntegrationRun& run) { return (run.width + 31) / 32; }
std::size_t mask_words_of(const DeviceIntegrationRun& run) {
    return run.large_scale ? 2 * run.frames * mask_row_words(run) : 0;
}

/// The words per row of a chunk of a set's samples (the frames', the master's and the large-scale
/// areas) and of the results (the planes, or the marks of the samples rejected).
std::size_t sample_words_of(const DeviceIntegrationRun& run) {
    return (run.frames + (run.subtract ? 1 : 0)) * run.width + mask_words_of(run);
}
std::size_t result_words_of(const DeviceIntegrationRun& run) {
    return std::max(result_planes(run) * run.width, mask_words_of(run));
}

/// The words of the critical values of generalised ESD: a double for 0 to n samples.
std::size_t critical_words_of(const DeviceIntegrationRun& run) {
    return run.options->rejection == IntegrationRejection::generalised_esd ? 2 * (run.frames + 1)
                                                                           : 0;
}

std::size_t constant_words_of(const DeviceIntegrationRun& run) {
    return setting_words + (run.cfa_sites ? 4 : run.channels) * run.frames * frame_words +
           run.frames + 1 + critical_words_of(run) + run.column_taps.size() * tap_words;
}

/// The rows of a chunk: as many as the limits allow (0 if not even one row fits).
ChunkLayout chunk_layout(const GpuDeviceInfo& device, const GpuMemoryAllowance& allowance,
                         const DeviceIntegrationRun& run, std::size_t max_pixels,
                         std::size_t sets = 1) {
    ChunkLayout layout;
    const std::size_t n = run.frames;
    const std::size_t width = std::max<std::size_t>(run.width, 1);
    layout.constant_words = constant_words_of(run);
    layout.coefficient_words_per_row = run.column_taps.empty() ? 0 : 2 * n * run.row_length;
    // Words per row of a chunk: the samples, the result, the maps and the spread, the list of
    // pixels left to the CPU, the coefficients, the row's factor.
    const std::uint64_t row_words =
        std::uint64_t{sets} * sample_words_of(run) + result_words_of(run) + width +
        sets * layout.coefficient_words_per_row + row_words_of(run);
    // Besides the rows: the constants, the counters, and a word for each buffer that a run
    // without its contents still makes (a device buffer holds at least one): the coefficients'
    // of each set without local normalisation, the rows' without averaged sigma clipping.
    const std::uint64_t empty_words =
        (layout.coefficient_words_per_row == 0 ? sets : 0) + (row_words_of(run) == 0 ? 1 : 0);
    const std::uint64_t fixed_words = layout.constant_words + counter_words(n) + empty_words;
    layout.row_words = row_words;
    layout.fixed_words = fixed_words;
    // The largest buffer's words per row: the samples' of a set, the results' (as many planes as
    // the run has, or the marks of a large-scale rejection), the coefficients' of a set or the
    // counters' (the list of pixels left to the CPU, after the counters themselves).
    const std::uint64_t largest_row_words = std::max<std::uint64_t>(
        {sample_words_of(run), result_words_of(run), layout.coefficient_words_per_row, width});
    const std::uint64_t buffer_words = device.max_buffer_size / 4;
    // Indices of samples and counts of a chunk are 32-bit numbers.
    std::uint64_t pixels = max_pixels != 0 ? max_pixels : preferred_device_chunk_pixels;
    std::uint64_t rows = pixels / width;
    rows = std::min<std::uint64_t>(
        rows, std::numeric_limits<std::uint32_t>::max() /
                  (std::max(sample_words_of(run), result_words_of(run)) + width));
    rows = std::min<std::uint64_t>(rows, buffer_words / largest_row_words);
    rows = buffer_words > counter_words(n)
               ? std::min<std::uint64_t>(rows, (buffer_words - counter_words(n)) / width)
               : 0;
    const std::uint64_t memory_words = allowance.bytes / 4;
    rows =
        memory_words > fixed_words ? std::min(rows, (memory_words - fixed_words) / row_words) : 0;
    if (layout.constant_words * 4 > device.max_buffer_size) {
        rows = 0;
    }
    layout.rows = static_cast<std::size_t>(rows);
    return layout;
}

/// The settings of the run as #define lines for integration.comp.
std::string kernel_defines(const DeviceIntegrationRun& run) {
    const std::size_t most = std::max<std::size_t>(8, std::bit_ceil(run.frames));
    return "#define METHOD " + std::to_string(static_cast<int>(run.options->rejection)) +
           "\n#define MOST_FRAMES " + std::to_string(most) + "\n#define LOCAL_NORMALISATION " +
           (run.column_taps.empty() ? "0" : "1") + "\n#define SUBTRACT " +
           (run.subtract ? "1" : "0") + "\n#define SPREAD " + (run.spread ? "1" : "0") +
           "\n#define LARGE_SCALE " + (run.large_scale ? "1" : "0") + "\n";
}

/// Words of a double, low word first.
void put_double(std::vector<std::uint32_t>& words, std::size_t at, double value) {
    const Float64Words parts = float64_words(value);
    words[at] = parts.low;
    words[at + 1] = parts.high;
}

std::vector<float> as_floats(const std::vector<std::uint32_t>& words) {
    std::vector<float> floats(words.size());
    std::transform(words.begin(), words.end(), floats.begin(),
                   [](std::uint32_t word) { return std::bit_cast<float>(word); });
    return floats;
}

} // namespace

void set_device_integration_share(double share) noexcept { forced_share.store(share); }

void one_device_chunk_set(bool one) noexcept { one_set.store(one); }

void slow_device_integration(double seconds_per_row) noexcept {
    added_seconds.store(seconds_per_row);
    const std::lock_guard lock(remembered_mutex);
    remembered.clear();
}

void fail_device_integration(std::size_t chunk, DeviceIntegrationStep step) noexcept {
    for (std::atomic<std::size_t>& count : chunks_so_far) {
        count.store(0);
    }
    failing_step.store(static_cast<int>(step));
    failing_chunk.store(chunk);
}

void fail_device_integration_run(std::size_t run) noexcept {
    fail_device_integration(run, DeviceIntegrationStep::kernel);
}

std::optional<std::string> device_integration_refusal(const GpuDeviceInfo& device,
                                                      const GpuMemoryAllowance& allowance,
                                                      const DeviceIntegrationRun& run,
                                                      std::size_t max_pixels) {
    const std::string start =
        "The rejection and combination ran on the CPU: the GPU device " + device.name;
    if (!device.float64) {
        return start + " has no 64-bit floating point with rounding to nearest in its kernels, "
                       "which they need.";
    }
    if (run.frames > most_device_frames) {
        return start + " combines at most " + std::to_string(most_device_frames) +
               " frames at once, and " + std::to_string(run.frames) + " were combined.";
    }
    const IntegrationOptions& options = *run.options;
    bool exact = std::all_of(run.parameters.begin(), run.parameters.end(), [](const auto& frame) {
        return std::all_of(frame.begin(), frame.end(), safe);
    });
    switch (options.rejection) {
    case IntegrationRejection::percentile_clipping:
        exact = exact && safe(options.percentile_low) && safe(options.percentile_high);
        break;
    case IntegrationRejection::robust_sigma_clipping:
    case IntegrationRejection::robust_winsorised_sigma_clipping:
        exact = exact && safe(options.sigma_low) && safe(options.sigma_high);
        break;
    case IntegrationRejection::winsorised_sigma_clipping:
        exact = exact && safe(options.winsorisation_cutoff);
        break;
    case IntegrationRejection::linear_fit_clipping:
        exact = exact && safe(options.linear_fit_low) && safe(options.linear_fit_high);
        break;
    case IntegrationRejection::generalised_esd:
        exact = exact && safe(options.esd_outliers) && safe(options.esd_low_relaxation);
        break;
    case IntegrationRejection::sensor_noise_clipping:
        exact = exact && safe(options.sensor_gain) &&
                safe(options.sensor_read_noise / options.sensor_gain) &&
                safe(options.sensor_scale_noise) && safe(options.sensor_full_scale);
        break;
    default:
        break;
    }
    for (const BSplineSurface::Taps& taps : run.column_taps) {
        exact = exact && std::all_of(taps.weights.begin(), taps.weights.end(), safe);
    }
    exact = exact && std::all_of(run.column_positions.begin(), run.column_positions.end(), safe);
    if (!exact) {
        return start + " computes exactly only numbers that are 0 or between 2^-200 and 2^200 in "
                       "magnitude, and the normalisation, the weights or the settings hold "
                       "others.";
    }
    if (chunk_layout(device, allowance, run, max_pixels).rows == 0) {
        const std::string row = "one row of " + std::to_string(run.width) + " pixels of the " +
                                std::to_string(run.frames) + " frames";
        if (max_pixels != 0 && max_pixels < run.width) {
            return start + " was given chunks of at most " + std::to_string(max_pixels) +
                   " pixels, less than " + row + ".";
        }
        return start + " " + gpu_memory_allowance_text(allowance) +
               ", and allows buffers of at most " + byte_size_text(device.max_buffer_size) +
               ", too little for " + row + ".";
    }
    return std::nullopt;
}

DeviceIntegrationBuffers device_integration_buffers(const GpuDeviceInfo& device,
                                                    const GpuMemoryAllowance& allowance,
                                                    const DeviceIntegrationRun& run,
                                                    std::size_t max_pixels, std::size_t sets) {
    const ChunkLayout layout = chunk_layout(device, allowance, run, max_pixels, sets);
    const std::uint64_t pixels = std::uint64_t{layout.rows} * run.width;
    // As DeviceIntegration makes them with that many sets of chunks.
    DeviceIntegrationBuffers buffers;
    buffers.rows = layout.rows;
    buffers.sets = sets;
    buffers.samples = 4 * std::uint64_t{sample_words_of(run)} * layout.rows;
    buffers.coefficients =
        4 * std::max<std::uint64_t>(layout.coefficient_words_per_row * layout.rows, 1);
    buffers.results = 4 * std::uint64_t{result_words_of(run)} * layout.rows;
    buffers.counters = 4 * (counter_words(run.frames) + pixels);
    buffers.row_factors = 4 * std::max<std::uint64_t>(row_words_of(run) * layout.rows, 1);
    buffers.constants = 4 * std::uint64_t{layout.constant_words};
    return buffers;
}

DeviceIntegrationMemory device_integration_memory(const GpuDeviceInfo& device,
                                                  const DeviceIntegrationRun& run,
                                                  std::size_t max_pixels) {
    GpuMemoryAllowance unlimited;
    unlimited.bytes = std::numeric_limits<std::uint64_t>::max();
    // One set of chunks as large as allowed, or two sets of smaller ones (DeviceIntegration).
    const ChunkLayout one = chunk_layout(device, unlimited, run, max_pixels, 1);
    const std::size_t stream_pixels =
        max_pixels != 0 ? std::min(max_pixels, stream_chunk_pixels) : stream_chunk_pixels;
    const ChunkLayout two = chunk_layout(device, unlimited, run, stream_pixels, 2);
    return DeviceIntegrationMemory{.least = one.bytes(1),
                                   .wanted = std::max(one.bytes(one.rows), two.bytes(two.rows))};
}

DeviceIntegration::DeviceIntegration(GpuDevice& device, const DeviceIntegrationRun& run,
                                     std::size_t max_pixels, const GpuMemoryAllowance& allowance)
    : device_(device), run_(run),
      kernel_(create_tile_kernel(device, "integration", kernels::integration, kernel_defines(run))),
      constants_(device.create_buffer(1)), results_(device.create_buffer(1)),
      counters_(device.create_buffer(1)), rows_(device.create_buffer(1)),
      sharing_(std::make_unique<Sharing>()) {
    ChunkLayout layout = chunk_layout(device.info(), allowance, run, max_pixels, 1);
    if (layout.rows == 0) {
        throw GpuMemoryError(device.info().name + ": too little memory for one row of the frames");
    }
    const std::size_t n = run.frames;
    const std::size_t sample_words = sample_words_of(run);
    const std::size_t width = run.width;
    // Two sets of smaller chunks where the host writes them into the device's memory directly,
    // so that one chunk's samples go to the device while the kernel combines the other's; one
    // set of chunks as large as allowed elsewhere (see the top of this file).
    const std::size_t stream_pixels =
        max_pixels != 0 ? std::min(max_pixels, stream_chunk_pixels) : stream_chunk_pixels;
    const ChunkLayout streamed = chunk_layout(device.info(), allowance, run, stream_pixels, 2);
    if (streamed.rows > 0 && !one_set.load()) {
        GpuBuffer samples = create_upload_buffer(device, sample_words * streamed.rows);
        if (host_writes_directly(samples)) {
            layout = streamed;
            const std::size_t coefficients =
                std::max<std::size_t>(layout.coefficient_words_per_row * layout.rows, 1);
            sets_.push_back(
                ChunkSet{std::move(samples), create_upload_buffer(device, coefficients)});
            sets_.push_back(ChunkSet{create_upload_buffer(device, sample_words * layout.rows),
                                     create_upload_buffer(device, coefficients)});
        }
    }
    chunk_rows_ = layout.rows;
    chunk_pixels_ = layout.rows * width;
    first_rows_ = sets_.empty()
                      ? chunk_rows_
                      : std::clamp<std::size_t>(first_chunk_pixels / width, 1, chunk_rows_);
    if (sets_.empty()) {
        sets_.push_back(ChunkSet{device.create_buffer(sample_words * chunk_rows_),
                                 device.create_buffer(std::max<std::size_t>(
                                     layout.coefficient_words_per_row * chunk_rows_, 1))});
    }
    // The kind of run, for the speeds remembered: the device, the kernel (its settings and the
    // way it computes doubles) and the size of a unit; the threads are added by share.
    kind_ = device.info().name + '|' + kernel_defines(run) + '|' +
            float64_way_name(float64_way(device, float64_arithmetic("integration"))) + '|' +
            std::to_string(n) + '|' + std::to_string(run.width) + '|' +
            std::to_string(run.channels) + '|' + std::to_string(chunk_rows_) + '|' +
            std::to_string(sets_.size());
    results_ = device.create_buffer(result_words_of(run) * chunk_rows_);
    counters_ = device.create_buffer(counter_words(n) + chunk_pixels_);
    rows_ = device.create_buffer(std::max<std::size_t>(row_words_of(run) * chunk_rows_, 1));

    // The constants: the settings, the frames' parameters, the map table and the column taps.
    std::vector<std::uint32_t> words(layout.constant_words, 0);
    const std::array<double, setting_count> settings = settings_of(*run.options);
    for (std::size_t i = 0; i < setting_count; ++i) {
        put_double(words, 2 * i, settings[i]);
    }
    for (std::size_t i = 0; i < run.parameters.size(); ++i) {
        for (std::size_t j = 0; j < run.parameters[i].size(); ++j) {
            put_double(words, setting_words + i * frame_words + 2 * j, run.parameters[i][j]);
        }
    }
    table_words_ = static_cast<std::uint32_t>(setting_words + run.parameters.size() * frame_words);
    const auto frame_count = static_cast<double>(n);
    for (std::size_t i = 0; i <= n; ++i) {
        words[table_words_ + i] =
            std::bit_cast<std::uint32_t>(static_cast<float>(static_cast<double>(i) / frame_count));
    }
    critical_words_ = static_cast<std::uint32_t>(table_words_ + n + 1);
    if (run.options->rejection == IntegrationRejection::generalised_esd) {
        // The CPU's own values (integrate_frames computes the same).
        const std::vector<double> critical = esd_critical_values(run.options->esd_significance, n);
        for (std::size_t i = 0; i <= n; ++i) {
            put_double(words, critical_words_ + 2 * i, critical[i]);
        }
    }
    tap_words_ = static_cast<std::uint32_t>(critical_words_ + critical_words_of(run));
    for (std::size_t x = 0; x < run.column_taps.size(); ++x) {
        const BSplineSurface::Taps& taps = run.column_taps[x];
        words[tap_words_ + x * tap_words] = static_cast<std::uint32_t>(taps.first);
        for (std::size_t j = 0; j < 4; ++j) {
            put_double(words, tap_words_ + x * tap_words + 2 + 2 * j, taps.weights[j]);
        }
        put_double(words, tap_words_ + x * tap_words + 10, run.column_positions[x]);
    }
    constants_ = device.create_buffer(words.size());
    constants_.write(0, as_floats(words));
}

std::vector<bool> DeviceIntegration::large_scale_sides() const {
    std::vector<bool> sides;
    if (run_.large_scale && run_.options->large_scale_low) {
        sides.push_back(false);
    }
    if (run_.large_scale && run_.options->large_scale_high) {
        sides.push_back(true);
    }
    return sides;
}

void DeviceIntegration::upload(const FrameStrip& strip, Chunk& chunk,
                               const DeviceStripOutput& output) {
    const DeviceIntegrationRun& run = run_;
    const std::size_t n = run.frames;
    const std::size_t width = run.width;
    const std::size_t c = chunk.channel;
    const std::size_t pixels = chunk.rows * width;
    const std::size_t planes = n + (run.subtract ? 1 : 0);
    const bool fails = failing(DeviceIntegrationStep::upload);
    ChunkSet& set = sets_[chunk.set];
    write_buffer(set.samples, 0, planes * pixels, [&](std::size_t first, std::span<float> part) {
        if (fails) {
            throw simulated_failure(device_);
        }
        std::size_t at = first;
        std::size_t done = 0;
        while (done < part.size()) {
            const std::size_t k = at / pixels;
            const std::size_t pixel = at % pixels;
            const std::size_t r = pixel / width;
            const std::size_t x = pixel % width;
            const std::size_t length = std::min(width - x, part.size() - done);
            // After the frames' samples, the master's.
            const float* source = (k < n ? strip.row(k, c, chunk.first_row + r) + run.first_column
                                         : output.subtracted(c, chunk.first_row + r)) +
                                  x;
            std::copy(source, source + length, part.begin() + static_cast<std::ptrdiff_t>(done));
            done += length;
            at += length;
        }
    });
    chunk.odd_row = (strip.first_row() + chunk.first_row) % 2 != 0;
    chunk.exact = true;
    chunk.marks = output.rejected != nullptr;
    if (output.area != nullptr) {
        // The masks of a side, frame after frame, whose rows end in padding.
        const std::size_t row_words = mask_row_words(run);
        const std::size_t row_bytes = (width + 7) / 8;
        const std::size_t side_words = n * chunk.rows * row_words;
        for (const bool high : large_scale_sides()) {
            write_buffer(
                set.samples, planes * pixels + (high ? side_words : 0), side_words,
                [&](std::size_t first, std::span<float> part) {
                    for (std::size_t done = 0; done < part.size();) {
                        const std::size_t row = (first + done) / row_words;
                        const std::size_t word = (first + done) % row_words;
                        const std::size_t length = std::min(row_words - word, part.size() - done);
                        const std::size_t bytes = std::min(4 * length, row_bytes - 4 * word);
                        std::array<std::byte, 4> last{};
                        const std::uint8_t* source =
                            output.area(row / chunk.rows, high, c,
                                        chunk.first_row + row % chunk.rows) +
                            4 * word;
                        const std::size_t whole = bytes / 4 * 4;
                        std::memcpy(part.data() + done, source, whole);
                        if (whole < bytes) {
                            std::memcpy(last.data(), source + whole, bytes - whole);
                            std::memcpy(part.data() + done + whole / 4, last.data(), last.size());
                        }
                        done += length;
                    }
                });
        }
    }
    if (run.column_taps.empty()) {
        return;
    }
    const std::size_t row_values = n * run.row_length;
    coefficient_rows_.resize(chunk.rows * row_values);
    for (std::size_t r = 0; r < chunk.rows; ++r) {
        output.coefficients(
            c, chunk.first_row + r,
            std::span<double>(coefficient_rows_).subspan(r * row_values, row_values));
    }
    write_buffer(set.coefficients, 0, 2 * coefficient_rows_.size(),
                 [&](std::size_t first, std::span<float> part) {
                     std::memcpy(part.data(),
                                 reinterpret_cast<const std::byte*>(coefficient_rows_.data()) +
                                     first * sizeof(float),
                                 part.size_bytes());
                 });
    chunk.exact = std::all_of(coefficient_rows_.begin(), coefficient_rows_.end(),
                              [](double value) { return safe(value); });
}

void DeviceIntegration::submit(const Chunk& chunk) {
    const DeviceIntegrationRun& run = run_;
    const IntegrationOptions& options = *run.options;
    const std::size_t n = run.frames;
    const std::size_t pixels = chunk.rows * run.width;
    counters_.write(0, std::vector<float>(counter_words(n), 0.0F));

    KernelParameters parameters;
    parameters.width = static_cast<std::uint32_t>(run.width);
    parameters.frames = static_cast<std::uint32_t>(n);
    parameters.flags =
        (options.range_low ? range_low_flag : 0U) | (options.range_high ? range_high_flag : 0U) |
        (options.clip_low ? clip_low_flag : 0U) | (options.clip_high ? clip_high_flag : 0U) |
        (run.local_output ? local_output_flag : 0U) |
        (run.local_rejection ? local_rejection_flag : 0U) |
        (options.map_range_rejection ? map_range_flag : 0U) | (run.keep_some ? keep_some_flag : 0U);
    if (run.cfa_sites) {
        parameters.flags |= cfa_sites_flag | (chunk.odd_row ? odd_row_flag : 0U);
    }
    for (const bool high : large_scale_sides()) {
        parameters.flags |= high ? large_scale_high_flag : large_scale_low_flag;
    }
    parameters.flags |= chunk.marks ? mark_rejected_flag : 0U;
    parameters.combination = static_cast<std::uint32_t>(options.combination);
    // More than the frames is as many as the frames: nothing is rejected.
    parameters.min_max_low = static_cast<std::uint32_t>(std::min(options.min_max_low, n + 1));
    parameters.min_max_high = static_cast<std::uint32_t>(std::min(options.min_max_high, n + 1));
    parameters.table_words = table_words_;
    parameters.critical_words = critical_words_;
    parameters.tap_words = tap_words_;
    parameters.row_length = static_cast<std::uint32_t>(run.row_length);
    const std::uint32_t groups = gpu_group_count(pixels, 64);
    const std::uint32_t columns = std::min(groups, device_.info().max_work_groups[0]);
    parameters.frame_words =
        static_cast<std::uint32_t>(setting_words + chunk.channel * n * frame_words);
    parameters.pixels = static_cast<std::uint32_t>(pixels);
    parameters.group_columns = columns;
    parameters.redo_capacity = static_cast<std::uint32_t>(pixels);
    if (failing(DeviceIntegrationStep::kernel)) {
        throw simulated_failure(device_);
    }
    ChunkSet& set = sets_[chunk.set];
    const std::array<GpuBuffer*, 6> buffers{&set.samples, &constants_, &set.coefficients,
                                            &results_,    &counters_,  &rows_};
    const GpuWorkGroups pixel_groups{.x = columns, .y = (groups + columns - 1) / columns, .z = 1};
    std::vector<GpuDispatch> dispatches;
    KernelParameters terms = parameters;
    KernelParameters rows = parameters;
    if (measures_rows(run)) {
        // Averaged sigma clipping: the pixels' terms, the rows' factors, then the pixels.
        terms.pass = 1;
        rows.pass = 2;
        const std::uint32_t row_groups = gpu_group_count(chunk.rows, 64);
        rows.group_columns = std::min(row_groups, device_.info().max_work_groups[0]);
        dispatches.push_back({gpu_parameter_bytes(terms), pixel_groups});
        dispatches.push_back(
            {gpu_parameter_bytes(rows),
             GpuWorkGroups{.x = rows.group_columns,
                           .y = (row_groups + rows.group_columns - 1) / rows.group_columns,
                           .z = 1}});
    }
    KernelParameters clearing = parameters;
    if (chunk.marks) {
        clearing.pass = 3;
        dispatches.push_back({gpu_parameter_bytes(clearing), pixel_groups});
    }
    dispatches.push_back({gpu_parameter_bytes(parameters), pixel_groups});
    submit_kernel_sequence(kernel_, buffers, dispatches);
}

void DeviceIntegration::finish(const Chunk& chunk, const DeviceStripOutput& output,
                               StripCounts& counts) {
    const std::size_t n = run_.frames;
    const std::size_t width = run_.width;
    const std::size_t channels = run_.channels;
    const std::size_t c = chunk.channel;
    const std::size_t pixels = chunk.rows * width;
    if (failing(DeviceIntegrationStep::wait)) {
        throw simulated_failure(device_);
    }
    const bool fails = failing(DeviceIntegrationStep::download);
    // The planes of the results read: the value, the maps if wanted, the spread, the number of
    // kept samples and their mean's offset if wanted.
    const auto read_planes = [&](std::size_t first_plane, std::size_t planes) {
        read_buffer(
            results_, first_plane * pixels, planes * pixels,
            [&](std::size_t first, std::span<const float> part) {
                if (fails) {
                    throw simulated_failure(device_);
                }
                std::size_t at = first;
                std::size_t done = 0;
                while (done < part.size()) {
                    const std::size_t plane = first_plane + at / pixels;
                    const std::size_t pixel = at % pixels;
                    const std::size_t r = pixel / width;
                    const std::size_t x = pixel % width;
                    const std::size_t length = std::min(width - x, part.size() - done);
                    if (plane == 4) {
                        // Counts, narrowed as the CPU narrows them.
                        std::uint16_t* into = output.kept(c, chunk.first_row + r) + x;
                        for (std::size_t i = 0; i < length; ++i) {
                            into[i] = static_cast<std::uint16_t>(std::min<std::uint32_t>(
                                std::bit_cast<std::uint32_t>(part[done + i]), most_kept_samples));
                        }
                        done += length;
                        at += length;
                        continue;
                    }
                    const auto& row = plane == 0   ? output.result
                                      : plane == 1 ? output.low_map
                                      : plane == 2 ? output.high_map
                                      : plane == 3 ? output.spread
                                                   : output.offset;
                    std::copy(part.begin() + static_cast<std::ptrdiff_t>(done),
                              part.begin() + static_cast<std::ptrdiff_t>(done + length),
                              row(c, chunk.first_row + r) + x);
                    done += length;
                    at += length;
                }
            });
    };
    // The samples rejected on a side, added to the masks of the host; the parts begin and end at
    // whole words, so no two threads share a byte.
    const auto read_marks = [&](bool high) {
        const std::size_t row_words = mask_row_words(run_);
        const std::size_t row_bytes = (width + 7) / 8;
        const std::size_t side_words = n * chunk.rows * row_words;
        read_buffer(results_, high ? side_words : 0, side_words,
                    [&](std::size_t first, std::span<const float> part) {
                        if (fails) {
                            throw simulated_failure(device_);
                        }
                        for (std::size_t done = 0; done < part.size();) {
                            const std::size_t row = (first + done) / row_words;
                            const std::size_t word = (first + done) % row_words;
                            const std::size_t length =
                                std::min(row_words - word, part.size() - done);
                            const std::size_t bytes = std::min(4 * length, row_bytes - 4 * word);
                            const auto* source =
                                reinterpret_cast<const std::uint8_t*>(part.data() + done);
                            std::uint8_t* into = output.rejected(row / chunk.rows, high, c,
                                                                 chunk.first_row +
                                                                     row % chunk.rows) +
                                                 4 * word;
                            for (std::size_t i = 0; i < bytes; ++i) {
                                into[i] |= source[i];
                            }
                            done += length;
                        }
                    });
    };
    if (!chunk.marks) {
        read_planes(0, output.low_map != nullptr ? 3 : 1);
        if (output.spread != nullptr) {
            read_planes(3, 3);
        }
    } else if (chunk.exact) {
        for (const bool high : large_scale_sides()) {
            read_marks(high);
        }
    }
    std::vector<float> counter_floats(counter_words(n));
    counters_.read(0, counter_floats);
    std::vector<std::uint32_t> counter_values(counter_floats.size());
    std::transform(counter_floats.begin(), counter_floats.end(), counter_values.begin(),
                   [](float word) { return std::bit_cast<std::uint32_t>(word); });

    std::vector<std::pair<std::size_t, std::size_t>> on_cpu;
    if (!chunk.exact) {
        // The device's results stand only for coefficients it computes exactly: the CPU takes
        // the whole chunk, and the device's counts of it do not count.
        for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
            on_cpu.emplace_back(chunk.first_row + pixel / width, pixel % width);
        }
    } else {
        for (std::size_t k = 0; k < n; ++k) {
            for (std::size_t q = 0; q < frame_counters; ++q) {
                counts.frames[(k * channels + c) * frame_counters + q] +=
                    counter_values[k * frame_counters + q];
            }
        }
        counts.non_finite += counter_values[frame_counters * n];
        counts.all_rejected[c] += counter_values[frame_counters * n + 1];
        if (const std::uint32_t left = counter_values[frame_counters * n + 2]; left > 0) {
            std::vector<float> list(std::min<std::size_t>(left, pixels));
            counters_.read(counter_words(n), list);
            for (const float word : list) {
                const std::uint32_t pixel = std::bit_cast<std::uint32_t>(word);
                on_cpu.emplace_back(chunk.first_row + pixel / width, pixel % width);
            }
        }
    }
    if (!on_cpu.empty()) {
        pixels_on_cpu_ += on_cpu.size();
        output.on_cpu(c, on_cpu, counts);
    }
}

/// What the device and the threads measured of the run, for the sizes of the device's pieces:
/// sums of units and seconds, halved at the start of each strip, so that the speeds follow the
/// recent strips.
struct DeviceIntegration::Sharing {
    Speeds speeds;
    /// Whether the speeds come from an earlier run (nothing of this one measured yet).
    bool remembered = false;
    /// The device's pieces, for a straight line through (units, seconds) by least squares: their
    /// number, the sums of units, of squared units, of seconds and of units times seconds.
    double pieces = 0.0;
    double units = 0.0;
    double squares = 0.0;
    double seconds = 0.0;
    double products = 0.0;
    /// The largest piece so far and the shortest time of one (at least the latency), and whether
    /// pieces of more than one size were measured.
    double largest = 0.0;
    double shortest = 0.0;
    bool sizes = false;
    double busy_units = 0.0;
    double busy_seconds = 0.0;
    double idle_units = 0.0;
    double idle_seconds = 0.0;
    std::string key;

    void halve() noexcept {
        for (double* sum : {&pieces, &units, &squares, &seconds, &products, &busy_units,
                            &busy_seconds, &idle_units, &idle_seconds}) {
            *sum *= 0.5;
        }
    }
    void add_piece(double piece_units, double piece_seconds) noexcept {
        sizes = sizes || (pieces > 0.0 && piece_units != largest);
        largest = std::max(largest, piece_units);
        shortest = pieces > 0.0 ? std::min(shortest, piece_seconds) : piece_seconds;
        pieces += 1.0;
        units += piece_units;
        squares += piece_units * piece_units;
        seconds += piece_seconds;
        products += piece_units * piece_seconds;
        // Latency and time per unit; with pieces of one size only, no latency (the time per unit
        // is then overestimated, and the pieces grow until it is measured).
        const double determinant = pieces * squares - units * units;
        double unit = 0.0;
        double latency = 0.0;
        if (sizes && determinant > 1e-9 * pieces * squares) {
            unit = (pieces * products - units * seconds) / determinant;
            latency = (seconds - unit * units) / pieces;
        }
        if (!(unit > 0.0) || latency < 0.0) {
            unit = seconds / units;
            latency = 0.0;
        }
        speeds.latency = std::min(latency, shortest);
        speeds.unit = unit;
    }
    /// The threads' speeds from what they measured: while the device works only from at least
    /// least_busy rows (a unit for each thread), since the device's speed is weighed against it.
    void update(double least_busy) noexcept {
        if (busy_units >= least_busy) {
            speeds.busy_unit = busy_seconds / busy_units;
        }
        if (idle_units > 0.0) {
            speeds.idle_unit = idle_seconds / idle_units;
        }
    }
};

DeviceIntegration::~DeviceIntegration() = default;

namespace {

/// The units of a strip, units_per_row for each row: the device's rows from the top, the
/// threads' units from the bottom. Thread-safe.
class UnitQueue {
  public:
    UnitQueue(std::size_t rows, std::size_t units_per_row)
        : per_row_(units_per_row), back_(rows * units_per_row) {}

    /// Up to rows whole rows from the top: their first row and their number (0 for none).
    std::pair<std::size_t, std::size_t> take_rows(std::size_t rows) {
        const std::lock_guard lock(mutex_);
        const std::size_t first = front_ / per_row_;
        const std::size_t whole = back_ / per_row_;
        const std::size_t taken = std::min(rows, whole > first ? whole - first : 0);
        front_ += taken * per_row_;
        return {first, taken};
    }
    /// The last unit left, if any.
    std::optional<std::size_t> take_unit() {
        const std::lock_guard lock(mutex_);
        if (back_ <= front_) {
            return std::nullopt;
        }
        return --back_;
    }
    /// Units left.
    std::size_t left() {
        const std::lock_guard lock(mutex_);
        return back_ - front_;
    }

  private:
    std::mutex mutex_;
    std::size_t per_row_;
    std::size_t front_ = 0;
    std::size_t back_;
};

using SharingClock = std::chrono::steady_clock;

double seconds_between(SharingClock::time_point from, SharingClock::time_point to) {
    return std::chrono::duration<double>(to - from).count();
}

} // namespace

SharedStrip DeviceIntegration::share(const FrameStrip& strip, const DeviceStripOutput& output,
                                     const CpuStripWork& cpu, const ExecutionContext& context) {
    const std::size_t channels = run_.channels;
    const std::size_t rows = strip.rows();
    // The threads' units: parts of a row of one channel, of whole tiles of 64 pixels, so that the
    // threads' last units, which the device cannot share, are short.
    const std::size_t width = run_.width;
    const std::size_t parts = std::clamp<std::size_t>(width / smallest_part, 1, most_parts);
    const std::size_t part_width = (width / parts + 63) / 64 * 64;
    const std::size_t per_row = channels * ((width + part_width - 1) / part_width);
    const std::size_t units = rows * per_row;
    // Unit u: row u / per_row, channel (u % per_row) / parts of a row, the part after that.
    // Returns the share of the row it combined.
    const auto unit_work = [&](std::size_t unit) {
        const std::size_t r = unit / per_row;
        const std::size_t in_row = unit % per_row;
        const std::size_t row_parts = per_row / channels;
        const std::size_t begin = (in_row % row_parts) * part_width;
        const std::size_t end = std::min(width, begin + part_width);
        cpu(r, in_row / row_parts, begin, end);
        return static_cast<double>(end - begin) / static_cast<double>(width);
    };
    const unsigned threads = std::max(context.thread_count(), 1U);
    const unsigned workers = threads > device_thread_reserve ? threads - device_thread_reserve : 1U;
    // The two times a large-scale rejection shares every strip are work of two kinds.
    std::string key = kind_ + '|' + std::to_string(workers);
    if (output.rejected != nullptr) {
        key += "|marks";
    }
    if (sharing_->key != key) {
        sharing_ = std::make_unique<Sharing>();
        sharing_->key = std::move(key);
        const std::lock_guard lock(remembered_mutex);
        if (const auto found = remembered.find(sharing_->key); found != remembered.end()) {
            sharing_->speeds = found->second;
            sharing_->remembered = true;
        }
    }
    Sharing& sharing = *sharing_;
    sharing.halve();

    SharedStrip result;
    result.counts.frames.assign(run_.frames * channels * frame_counters, 0);
    result.counts.all_rejected.assign(channels, 0);
    UnitQueue queue(rows, per_row);

    // What the threads and the device have done and the device's state, under state_mutex.
    std::mutex state_mutex;
    std::condition_variable changed;
    std::size_t cpu_units_done = 0;
    double device_units_done = 0.0;
    bool device_busy = false;
    bool device_finished = false;
    bool stop = false;
    // The rows the device took and had not finished when it failed.
    std::size_t lost_first = 0;
    std::size_t lost_rows = 0;
    std::exception_ptr device_error;

    // The device's stream: the rows it has taken, when the stream started (its first chunk's
    // upload) and the units (rows of one channel) taken in it. Under state_mutex.
    bool streaming = false;
    bool stream_first_chunk = false;
    SharingClock::time_point stream_start;
    double stream_units = 0.0;
    double stream_units_done = 0.0;

    // The rows the device takes next, of the units left; 0 for none. Under state_mutex.
    const double forced = forced_share.load();
    bool first_piece = true;
    const auto rows_to_take = [&](std::size_t left) -> std::size_t {
        if (forced > 0.0) {
            const auto taken =
                static_cast<std::size_t>(std::llround(forced * static_cast<double>(rows)));
            return first_piece ? std::clamp<std::size_t>(taken, 1, rows) : 0;
        }
        const Speeds& speeds = sharing.speeds;
        if (!(speeds.unit > 0.0)) {
            // Not measured yet: one row.
            return first_piece ? 1 : 0;
        }
        // Units per second of the threads while the device works and while it does not; the one
        // for the other where only one is measured.
        const auto speed_of = [&](double unit_seconds) {
            return unit_seconds > 0.0 ? static_cast<double>(workers) / unit_seconds : 0.0;
        };
        double busy = speed_of(speeds.busy_unit);
        double idle = speed_of(speeds.idle_unit);
        busy = busy > 0.0 ? busy : idle;
        idle = idle > 0.0 ? idle : busy;
        // In rows of one channel, the unit of the speeds.
        const double remaining = static_cast<double>(left) * static_cast<double>(channels) /
                                 static_cast<double>(per_row);
        if (!(busy > 0.0)) {
            return 0;
        }
        // The time the device still needs for what it took: its latency at the start of a
        // stream, and in a stream what is left of latency + unit x the units taken since its
        // start.
        double backlog = speeds.latency;
        if (streaming) {
            backlog = std::max(speeds.latency + speeds.unit * stream_units -
                                   seconds_between(stream_start, SharingClock::now()),
                               0.0);
        }
        // As many units as the device combines while the threads combine the others: backlog +
        // unit x = (remaining - x) / busy.
        const double take = (remaining / busy - backlog) / (speeds.unit + 1.0 / busy);
        const double row_units = static_cast<double>(channels);
        // The device is worth it where the strip ends sooner with it, the threads slowed by its
        // work, than on the threads alone.
        if (take < row_units || worth_it * (remaining - take) / busy >= remaining / idle) {
            // A piece now and then to measure it again, where the threads have much more to do
            // than the device would take for it: one row, or twice the largest piece while the
            // device's latency is not known.
            const double piece =
                sharing.sizes ? row_units : std::max(row_units, 2.0 * sharing.largest);
            const double piece_seconds = speeds.latency + speeds.unit * piece;
            return first_piece && remaining / idle > 8.0 * piece_seconds
                       ? static_cast<std::size_t>(piece / row_units)
                       : 0;
        }
        // Less on the first piece of a strip, which the threads' speed of this strip corrects, and
        // on the first piece of a run that starts from remembered speeds.
        const double scale = first_piece ? (sharing.remembered ? 0.5 : 0.8) : 1.0;
        return std::max<std::size_t>(static_cast<std::size_t>(scale * take / row_units), 1);
    };
    bool taking = true;
    // Takes rows for the device, under state_mutex: at most a chunk at a time after the first
    // piece, so that the device's next chunks follow the speeds of both.
    std::size_t taken_begin = 0;
    std::size_t taken_end = 0;
    const auto take_rows = [&] {
        std::size_t wanted = rows_to_take(queue.left());
        if (!first_piece) {
            wanted = std::min(wanted, chunk_rows_);
        }
        const auto [first, taken] = queue.take_rows(wanted);
        first_piece = false;
        if (taken > 0) {
            if (!streaming) {
                streaming = true;
                stream_first_chunk = true;
                stream_start = SharingClock::now();
                stream_units = 0.0;
                stream_units_done = 0.0;
            }
            stream_units += static_cast<double>(taken * channels);
            taken_begin = first;
            taken_end = first + taken;
            device_busy = true;
        }
        return taken;
    };

    // The device's part, on a thread of its own: chunks of rows from the top of the strip, one
    // channel at a time, the samples of each uploaded while the kernel of the one before runs.
    // Rows count as the device's once every channel of them is done.
    struct Rows {
        std::size_t first = 0;
        std::size_t count = 0;
        std::size_t channels_done = 0;
        StripCounts counts;
    };
    // Says that the device's thread has ended, however it ends: the calling thread waits for it.
    struct Finished {
        std::mutex& mutex;
        std::condition_variable& changed;
        bool& finished;
        Finished(std::mutex& m, std::condition_variable& c, bool& f)
            : mutex(m), changed(c), finished(f) {}
        Finished(const Finished&) = delete;
        Finished& operator=(const Finished&) = delete;
        ~Finished() {
            const std::lock_guard lock(mutex);
            finished = true;
            changed.notify_all();
        }
    };
    const auto on_device = [&] {
        const Finished finished(state_mutex, changed, device_finished);
        // The rows of the chunks uploaded and not finished, oldest first, and the next channel
        // of the newest; the chunk whose kernel runs.
        std::deque<Rows> open;
        std::size_t next_channel = channels;
        std::optional<Chunk> running;
        std::size_t next_set = 0;
        try {
            while (true) {
                std::optional<Chunk> next;
                if (next_channel < channels) {
                    next = Chunk{.first_row = open.back().first,
                                 .rows = open.back().count,
                                 .channel = next_channel++};
                } else {
                    std::unique_lock lock(state_mutex);
                    if (taking && taken_begin == taken_end) {
                        if (first_piece) {
                            // Without the threads' speed, the first unit they combine gives it.
                            changed.wait(lock, [&] {
                                return stop || !first_piece || sharing.speeds.busy_unit > 0.0 ||
                                       sharing.speeds.idle_unit > 0.0 || queue.left() == 0;
                            });
                        }
                        taking = !stop && take_rows() > 0;
                    }
                    if (taken_begin < taken_end) {
                        // A smaller first chunk, whose upload nothing overlaps.
                        const std::size_t most = stream_first_chunk ? first_rows_ : chunk_rows_;
                        stream_first_chunk = false;
                        Rows block;
                        block.first = taken_begin;
                        block.count = std::min(most, taken_end - taken_begin);
                        block.counts.frames.assign(result.counts.frames.size(), 0);
                        block.counts.all_rejected.assign(channels, 0);
                        taken_begin += block.count;
                        open.push_back(std::move(block));
                        next = Chunk{.first_row = open.back().first,
                                     .rows = open.back().count,
                                     .channel = 0};
                        next_channel = 1;
                    }
                }
                if (!next && !running) {
                    break;
                }
                if (next) {
                    if (context.cancel_requested()) {
                        finish_device_work(device_);
                        throw ProcessCancelled();
                    }
                    next->set = next_set;
                    next_set = (next_set + 1) % sets_.size();
                    upload(strip, *next, output);
                }
                if (running) {
                    Rows& block = open.front();
                    finish(*running, output, block.counts);
                    if (const double added = added_seconds.load(); added > 0.0) {
                        std::this_thread::sleep_for(std::chrono::duration<double>(
                            added * static_cast<double>(running->rows)));
                    }
                    if (++block.channels_done == channels) {
                        const std::lock_guard lock(state_mutex);
                        for (std::size_t i = 0; i < block.counts.frames.size(); ++i) {
                            result.counts.frames[i] += block.counts.frames[i];
                        }
                        result.counts.non_finite += block.counts.non_finite;
                        for (std::size_t c = 0; c < channels; ++c) {
                            result.counts.all_rejected[c] += block.counts.all_rejected[c];
                        }
                        result.device_rows += block.count;
                        device_units_done = static_cast<double>(result.device_rows * per_row);
                        // The time from the stream's start to the end of every block measures the
                        // device, so that its speed follows the stream as it goes.
                        stream_units_done += static_cast<double>(block.count * channels);
                        sharing.add_piece(stream_units_done,
                                          seconds_between(stream_start, SharingClock::now()));
                        sharing.remembered = false;
                        open.pop_front();
                        changed.notify_all();
                    }
                }
                if (next) {
                    submit(*next);
                    running = next;
                } else {
                    running.reset();
                    const std::lock_guard lock(state_mutex);
                    streaming = false;
                    device_busy = false;
                    changed.notify_all();
                }
            }
        } catch (const GpuError& error) {
            const std::lock_guard lock(state_mutex);
            result.failure = error.what();
            lost_first = open.empty() ? taken_begin : open.front().first;
            lost_rows = taken_end - lost_first;
            result.failed_row = lost_first;
            device_busy = false;
        } catch (...) {
            const std::lock_guard lock(state_mutex);
            device_error = std::current_exception();
            device_busy = false;
            stop = true;
        }
        if (running) {
            // Nothing of the device's work outlives the strip.
            try {
                finish_device_work(device_);
            } catch (const GpuError&) { // NOLINT(bugprone-empty-catch): reported above or below
            }
        }
    };
    // The device's first rows, taken before the threads start where nothing is to wait for:
    // with a share set for tests, before the device was measured, and with the threads' speed
    // known.
    if (forced > 0.0 || !(sharing.speeds.unit > 0.0) || sharing.speeds.busy_unit > 0.0 ||
        sharing.speeds.idle_unit > 0.0) {
        const std::lock_guard lock(state_mutex);
        taking = take_rows() > 0;
    }
    std::future<void> device_thread = std::async(std::launch::async, on_device);

    // The threads' part: units from the bottom, one at a time. The calling thread reports the
    // progress.
    const std::thread::id caller = std::this_thread::get_id();
    double reported = 0.0;
    const auto report = [&] {
        double done = 0.0;
        {
            const std::lock_guard lock(state_mutex);
            done = static_cast<double>(cpu_units_done) + device_units_done;
        }
        const double fraction = std::min(done / static_cast<double>(units), 1.0);
        if (fraction > reported) {
            reported = fraction;
            context.report_progress(fraction);
        }
    };
    ExecutionContext on_threads;
    on_threads.cancel = context.cancel;
    on_threads.thread_limit = workers;
    std::exception_ptr cpu_error;
    try {
        detail::parallel_for(workers, 1, on_threads, [&](std::size_t, std::size_t) {
            const bool reports = std::this_thread::get_id() == caller;
            while (!context.cancel_requested()) {
                bool busy_before = false;
                {
                    const std::lock_guard lock(state_mutex);
                    if (stop) {
                        break;
                    }
                    busy_before = device_busy;
                }
                const std::optional<std::size_t> unit = queue.take_unit();
                if (!unit) {
                    break;
                }
                const SharingClock::time_point start = SharingClock::now();
                const double share = unit_work(*unit);
                const double seconds = seconds_between(start, SharingClock::now());
                {
                    const std::lock_guard lock(state_mutex);
                    ++cpu_units_done;
                    // The unit counts for the threads' speed while the device works, or while
                    // it does not, if the device did the same before and after it.
                    if (busy_before == device_busy) {
                        const bool was_measured =
                            sharing.speeds.busy_unit > 0.0 || sharing.speeds.idle_unit > 0.0;
                        (device_busy ? sharing.busy_units : sharing.idle_units) += share;
                        (device_busy ? sharing.busy_seconds : sharing.idle_seconds) += seconds;
                        sharing.update(static_cast<double>(workers * channels) /
                                       static_cast<double>(per_row));
                        if (!was_measured) {
                            changed.notify_all();
                        }
                    }
                }
                if (reports) {
                    report();
                }
            }
        });
    } catch (...) {
        cpu_error = std::current_exception();
    }
    {
        const std::lock_guard lock(state_mutex);
        // Nothing is left for the device to wait for; after a cancellation the threads may have
        // left without the speed the device's first piece waits for.
        if (cpu_error || context.cancel_requested()) {
            stop = true;
        }
        changed.notify_all();
    }
    // The device's last piece; the calling thread reports its progress meanwhile.
    while (true) {
        {
            std::unique_lock lock(state_mutex);
            if (device_finished) {
                break;
            }
            changed.wait_for(lock, std::chrono::milliseconds(50));
            if (device_finished) {
                break;
            }
        }
        report();
    }
    device_thread.get();
    if (cpu_error) {
        std::rethrow_exception(cpu_error);
    }
    if (device_error) {
        std::rethrow_exception(device_error);
    }
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (!result.failure.empty()) {
        // The rows the device took and had not finished, on the threads.
        failed_ = true;
        detail::parallel_for(lost_rows * per_row, 1, on_threads,
                             [&](std::size_t begin, std::size_t end) {
                                 for (std::size_t unit = begin; unit < end; ++unit) {
                                     unit_work(lost_first * per_row + unit);
                                 }
                             });
    }
    report();
    const std::lock_guard lock(remembered_mutex);
    remembered[sharing.key] = sharing.speeds;
    return result;
}

} // namespace starbench::detail
