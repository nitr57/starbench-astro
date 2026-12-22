// SPDX-License-Identifier: GPL-3.0-or-later

#include "frames/resampling_device.h"

#include "frames/resampling_kernel.h"
#include "gpu/float64_way.h"
#include "gpu/tiled_kernel.h"
#include "process/parallel.h"

#include "kernels/resampling.comp.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// The pixels of a row one work group computes (the local size of the kernel).
constexpr std::size_t group_pixels = 64;

/// The most pixels of one submission of the kernel, so that none keeps the device long.
constexpr std::size_t most_submitted_pixels = std::size_t{1} << 22U;

/// The sets of buffers of a run: one frame is copied to or from the device while the kernel
/// computes another. More made 26 megapixel frames no faster.
constexpr std::size_t most_sets = 2;

/// The buffers hold notes for one in this many samples of the result; a piece with more is
/// computed again in smaller ones. On sky with a ringing limit of 0.3 one in 30 to 60 has one.
constexpr std::size_t samples_per_note = 8;

/// The rows of a strip that a run asks for at least.
constexpr std::size_t least_strip_rows = 64;

/// The rows of the frame that a kernel widened by less than 2 can reach beyond the source points
/// of a strip, with some to spare for their rounding.
constexpr double strip_margin = 10.0;

/// The largest buffer, in words, whatever the device allows: its indices stay below 2^31.
constexpr std::uint64_t most_buffer_words = (std::uint64_t{1} << 31U) - 1;

constexpr std::size_t note_words = 4;
constexpr std::size_t constant_doubles = 12;

/// The kernel's parameter block; mirrors Parameters of resampling.comp.
struct Parameters {
    std::uint32_t source_width;
    std::uint32_t source_height;
    std::uint32_t source_first;
    std::uint32_t source_rows;
    std::uint32_t width;
    std::uint32_t first_row;
    std::uint32_t rows;
    std::uint32_t dispatch_row;
    std::uint32_t segments_per_row;
    std::uint32_t capacity;
    std::uint32_t grid_columns;
    std::uint32_t grid_rows;
    std::uint32_t perspective;
    std::uint32_t limited;
};

std::size_t quotient_up(std::size_t a, std::size_t b) { return a / b + (a % b != 0 ? 1 : 0); }

std::uint32_t word(std::size_t value) { return static_cast<std::uint32_t>(value); }

/// Rows from first on.
struct Rows {
    std::size_t first = 0;
    std::size_t count = 0;
};

/// The rows of the frame that the pixels of the rows of the result use, found from the corners of
/// the strip: where the map's denominator is positive at all four, their images' hull holds the
/// images of the strip; elsewhere all rows.
Rows source_rows(const ResamplingPass& pass, std::size_t width, Rows strip) {
    const std::size_t height = pass.frame->height();
    const auto& m = pass.matrix;
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const double px : {0.5, static_cast<double>(width) - 0.5}) {
        for (const double py : {static_cast<double>(strip.first) + 0.5,
                                static_cast<double>(strip.first + strip.count) - 0.5}) {
            const double w = m[6] * px + m[7] * py + m[8];
            const double y = (m[3] * px + m[4] * py + m[5]) / w;
            if (!(w > 0.0) || !std::isfinite(y)) {
                return {0, height};
            }
            low = std::min(low, y);
            high = std::max(high, y);
        }
    }
    if (!pass.grid.empty()) {
        // The corrections between the points of the grid lie within the range of those at them.
        const std::size_t begin = strip.first / distortion_step * pass.grid_columns;
        const std::size_t end = std::min(
            ((strip.first + strip.count) / distortion_step + 2) * pass.grid_columns,
            pass.grid.size());
        double least = 0.0;
        double most = 0.0;
        for (std::size_t i = begin; i < end; ++i) {
            least = std::min(least, pass.grid[i][1]);
            most = std::max(most, pass.grid[i][1]);
        }
        low += least;
        high += most;
        if (!std::isfinite(low) || !std::isfinite(high)) {
            return {0, height};
        }
    }
    const auto last = static_cast<double>(height - 1);
    const auto first = static_cast<std::size_t>(std::clamp(low - strip_margin, 0.0, last));
    const auto end = static_cast<std::size_t>(std::clamp(high + strip_margin, 0.0, last)) + 1;
    return {first, end - first};
}

/// What the buffers of a set hold, in words, for strips of the given rows of the result.
struct Layout {
    std::size_t strip_rows = 0;
    /// Notes that fit the buffer of notes: at least those of one row.
    std::size_t capacity = 0;
    std::uint64_t samples = 0;
    std::uint64_t grid = 0;
    std::uint64_t results = 0;
    std::uint64_t notes = 0;
    std::uint64_t segments = 0;

    [[nodiscard]] std::uint64_t bytes() const noexcept {
        constexpr std::uint64_t small = 2 * constant_doubles + 2;
        return sizeof(float) * (samples + grid + results + notes + segments + small);
    }
    [[nodiscard]] std::uint64_t largest() const noexcept {
        return std::max({samples, grid, results, notes, segments});
    }
    [[nodiscard]] bool holds(const Layout& other) const noexcept {
        return samples >= other.samples && grid >= other.grid && results >= other.results &&
               notes >= other.notes && segments >= other.segments;
    }
};

/// The layout for strips of rows rows of a result of width pixels per row, with source_rows rows
/// of source_width pixels of the frame each.
Layout layout_of(std::size_t source_width, std::size_t source_rows, std::size_t width,
                 std::size_t rows, std::size_t channels, std::size_t grid_points) {
    Layout layout;
    const std::uint64_t row = std::uint64_t{width} * channels;
    layout.strip_rows = rows;
    layout.capacity = std::max(row, row * rows / samples_per_note);
    layout.samples = std::uint64_t{source_width} * source_rows * channels;
    layout.grid = std::max<std::uint64_t>(4 * std::uint64_t{grid_points}, 1);
    layout.results = row * rows;
    layout.notes = note_words * std::uint64_t{layout.capacity};
    layout.segments = 2 * std::uint64_t{quotient_up(width, group_pixels)} * rows * channels;
    return layout;
}

/// The buffers of one frame on the device.
struct Buffers {
    Layout layout;
    GpuBuffer samples;
    GpuBuffer constants;
    GpuBuffer grid;
    GpuBuffer results;
    GpuBuffer notes;
    GpuBuffer segments;
    GpuBuffer counters;

    Buffers(GpuDevice& device, const Layout& size)
        : layout(size), samples(create_upload_buffer(device, size.samples)),
          constants(create_upload_buffer(device, 2 * constant_doubles)),
          grid(create_upload_buffer(device, size.grid)),
          results(device.create_buffer(size.results)), notes(device.create_buffer(size.notes)),
          segments(device.create_buffer(size.segments)), counters(device.create_buffer(2)) {}
};

/// A set of buffers, made for the first frame that takes it and kept for the next ones that fit.
struct BufferSet {
    std::optional<Buffers> buffers;
    bool taken = false;
};

/// The settings of a kernel as #define lines for resampling.comp.
std::string kernel_defines(std::size_t channels, Interpolation interpolation) {
    const auto literal = [](double value) {
        const Float64Words words = float64_words(value);
        return "uvec2(" + std::to_string(words.low) + "u, " + std::to_string(words.high) + "u)";
    };
    std::string coefficients;
    for (const double value : half_turn_sine_coefficients) {
        coefficients += (coefficients.empty() ? "" : ", ") + literal(value);
    }
    std::string text;
    const auto define = [&text](const char* name, const std::string& value) {
        text += std::string("#define ") + name + " " + value + "\n";
    };
    define("CHANNELS", std::to_string(channels));
    define("LANCZOS", interpolation == Interpolation::lanczos3 ? "1" : "0");
    define("SINE_COEFFICIENTS", std::to_string(half_turn_sine_coefficients.size()));
    define("SINE_COEFFICIENT_LIST", coefficients);
    define("PI", literal(resampling_pi));
    define("THIRD", literal(resampling_third));
    define("INVERSE_ROOT_FIRST", literal(inverse_root_first));
    define("INVERSE_ROOT_SLOPE", literal(inverse_root_slope));
    define("INVERSE_ROOT_STEPS", std::to_string(inverse_root_steps));
    define("LEAST_WIDENING_SQUARE", literal(least_widening_square));
    define("MOST_WIDENING_SQUARE", literal(most_widening_square));
    return text;
}

/// Reads the first count words of a buffer into values of 32-bit words.
template <typename T>
void read_words(const GpuBuffer& buffer, std::vector<T>& values, std::size_t count) {
    static_assert(sizeof(T) % sizeof(float) == 0 && std::is_trivially_copyable_v<T>);
    values.resize(quotient_up(count * sizeof(float), sizeof(T)));
    if (count == 0) {
        return;
    }
    auto* bytes = reinterpret_cast<std::byte*>(values.data());
    read_buffer(buffer, 0, count, [bytes](std::size_t first, std::span<const float> part) {
        std::memcpy(bytes + first * sizeof(float), part.data(), part.size_bytes());
    });
}

/// A note as the kernel writes it.
struct DeviceNote {
    std::uint32_t column;
    float lower;
    double light;
};
static_assert(sizeof(DeviceNote) == note_words * sizeof(float));

} // namespace

struct DeviceResampling::State {
    GpuDevice* device = nullptr;
    std::string name;
    Interpolation interpolation = Interpolation::lanczos3;
    std::size_t max_pixels = 0;
    /// The words of the largest buffer and the bytes of one set of buffers.
    std::uint64_t buffer_words = 0;
    std::uint64_t set_bytes = 0;
    GpuMemoryReservation reservation;

    mutable std::mutex mutex;
    std::condition_variable set_free;
    std::vector<BufferSet> sets;
    std::map<std::size_t, GpuKernel> kernels;
    std::mutex kernels_mutex;
    /// Why the device takes no part, or no further part; empty while it does.
    std::string refusal;
    /// Frames it left to the CPU for their scale, for their channels and for its memory.
    bool wide = false;
    bool many_channels = false;
    bool large = false;

    [[nodiscard]] bool active() const {
        const std::lock_guard lock(mutex);
        return refusal.empty();
    }

    /// Marks a reason why a frame was left to the CPU. Always false.
    bool leave(bool State::* reason) {
        const std::lock_guard lock(mutex);
        this->*reason = true;
        return false;
    }

    void fail(std::string reason) {
        const std::lock_guard lock(mutex);
        if (!refusal.empty()) {
            return;
        }
        if (reason.ends_with('.')) {
            reason.pop_back();
        }
        refusal = "The GPU device " + name + " failed (" + reason +
                  "); the CPU resampled the frames it had not finished.";
        for (BufferSet& set : sets) {
            if (!set.taken) {
                set.buffers.reset();
            }
        }
    }

    /// The layout of a set of buffers for the pass within budget bytes: the whole result, or the
    /// largest of its halves, quarters and so on that fits; nothing if not even one row fits.
    [[nodiscard]] std::optional<Layout> layout_for(const ResamplingPass& pass) const {
        const std::size_t width = pass.result->width();
        const std::size_t height = pass.result->height();
        std::size_t rows = height;
        if (max_pixels != 0) {
            rows = std::min(rows, max_pixels / width);
        }
        while (rows > 0) {
            std::size_t most = 0;
            for (std::size_t first = 0; first < height; first += rows) {
                most = std::max(
                    most,
                    source_rows(pass, width, {first, std::min(rows, height - first)}).count);
            }
            const Layout layout = layout_of(pass.frame->width(), most, width, rows,
                                            pass.frame->channels(), pass.grid.size());
            if (layout.bytes() <= set_bytes && layout.largest() <= buffer_words) {
                return layout;
            }
            rows = rows == 1 ? 0 : quotient_up(rows, 2);
        }
        return std::nullopt;
    }

    [[nodiscard]] GpuKernel kernel_for(std::size_t channels) {
        const std::lock_guard lock(kernels_mutex);
        const auto found = kernels.find(channels);
        if (found != kernels.end()) {
            return found->second;
        }
        return kernels
            .emplace(channels, create_tile_kernel(*device, "resampling", kernels::resampling,
                                                  kernel_defines(channels, interpolation)))
            .first->second;
    }

    /// Takes a free set, waiting while other frames have them all; null if the device failed.
    [[nodiscard]] BufferSet* take(const ExecutionContext& context) {
        std::unique_lock lock(mutex);
        while (true) {
            if (!refusal.empty()) {
                return nullptr;
            }
            const auto free = std::find_if(sets.begin(), sets.end(),
                                           [](const BufferSet& set) { return !set.taken; });
            if (free != sets.end()) {
                free->taken = true;
                return &*free;
            }
            set_free.wait_for(lock, std::chrono::milliseconds(20));
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
        }
    }

    void give(BufferSet& set) {
        {
            const std::lock_guard lock(mutex);
            set.taken = false;
            if (!refusal.empty()) {
                set.buffers.reset();
                // The last frame to leave a failed device gives its memory to other runs.
                if (std::none_of(sets.begin(), sets.end(),
                                 [](const BufferSet& other) { return other.taken; })) {
                    reservation.release();
                }
            }
        }
        set_free.notify_one();
    }

    bool compute(const ResamplingPass& pass, const Layout& layout, const GpuKernel& kernel,
                 Buffers& buffers, const ExecutionContext& context);
};

/// Computes the pass on the buffers strip by strip; false where the kernel gave up on a pixel.
bool DeviceResampling::State::compute(const ResamplingPass& pass, const Layout& layout,
                                      const GpuKernel& kernel, Buffers& buffers,
                                      const ExecutionContext& context) {
    const Image& frame = *pass.frame;
    Image& result = *pass.result;
    const std::size_t channels = frame.channels();
    const std::size_t width = result.width();
    const std::size_t height = result.height();
    const std::size_t source_width = frame.width();
    const std::size_t segments = quotient_up(width, group_pixels);
    ExecutionContext quiet;
    quiet.cancel = context.cancel;
    quiet.thread_limit = context.thread_limit;

    std::array<double, constant_doubles> constants{};
    std::copy(pass.matrix.begin(), pass.matrix.end(), constants.begin());
    constants[9] = pass.ringing_limit;
    constants[10] = pass.widen_x;
    constants[11] = pass.widen_y;
    const auto write_doubles = [](GpuBuffer& buffer, const void* doubles, std::size_t count) {
        const auto* bytes = static_cast<const std::byte*>(doubles);
        write_buffer(buffer, 0, 2 * count, [bytes](std::size_t first, std::span<float> part) {
            std::memcpy(part.data(), bytes + first * sizeof(float), part.size_bytes());
        });
    };
    write_doubles(buffers.constants, constants.data(), constants.size());
    if (!pass.grid.empty()) {
        write_doubles(buffers.grid, pass.grid.data(), 2 * pass.grid.size());
    }

    Parameters parameters{};
    parameters.source_width = word(source_width);
    parameters.source_height = word(frame.height());
    parameters.width = word(width);
    parameters.segments_per_row = word(segments);
    parameters.capacity = word(layout.capacity);
    parameters.grid_columns = word(pass.grid.empty() ? 0 : pass.grid_columns);
    parameters.grid_rows =
        word(pass.grid.empty() ? 0 : pass.grid.size() / pass.grid_columns);
    parameters.perspective = pass.perspective ? 1 : 0;
    parameters.limited = pass.ringing_limit < 1.0 ? 1 : 0;
    const std::array<GpuBuffer*, 7> bound{&buffers.samples,  &buffers.constants, &buffers.grid,
                                          &buffers.results,  &buffers.notes,     &buffers.segments,
                                          &buffers.counters};
    std::vector<std::uint32_t> segment_table;
    std::vector<DeviceNote> notes;
    for (std::size_t strip = 0; strip < height; strip += layout.strip_rows) {
        const std::size_t strip_end = std::min(strip + layout.strip_rows, height);
        const Rows source = source_rows(pass, width, {strip, strip_end - strip});
        const std::size_t source_count = source.count * source_width;
        for (std::size_t c = 0; c < channels; ++c) {
            const float* samples = frame.plane(c).data() + source.first * source_width;
            write_buffer(buffers.samples, c * source_count, source_count,
                         [samples](std::size_t first, std::span<float> part) {
                             std::memcpy(part.data(), samples + first, part.size_bytes());
                         });
        }
        parameters.source_first = word(source.first);
        parameters.source_rows = word(source.count);
        // The strip at once, or in pieces where it has more notes than their buffer holds.
        std::size_t step = strip_end - strip;
        bool touched = false;
        for (std::size_t first = strip; first < strip_end;) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            const std::size_t rows = std::min(step, strip_end - first);
            buffers.counters.write(0, std::array<float, 2>{});
            parameters.first_row = word(first);
            parameters.rows = word(rows);
            const std::size_t submitted =
                std::clamp<std::size_t>(most_submitted_pixels / width, 1,
                                        std::max(device->info().max_work_groups[1], 1U));
            for (std::size_t row = 0; row < rows; row += submitted) {
                parameters.dispatch_row = word(row);
                submit_kernel(kernel, bound, gpu_parameter_bytes(parameters),
                              GpuWorkGroups{.x = word(segments),
                                            .y = word(std::min(submitted, rows - row)),
                                            .z = 1});
            }
            if (!touched) {
                // The pages of the result are touched on all threads while the device computes,
                // not on the few that copy the results.
                touched = true;
                constexpr std::size_t stride = 4096 / sizeof(float);
                const std::size_t count = (strip_end - strip) * width;
                for (std::size_t c = 0; c < channels; ++c) {
                    float* samples = result.plane(c).data() + strip * width;
                    parallel_for(quotient_up(count, stride), 256, quiet,
                                 [samples](std::size_t begin, std::size_t end) {
                                     for (std::size_t page = begin; page < end; ++page) {
                                         samples[page * stride] = 0.0F;
                                     }
                                 });
                }
            }
            std::array<float, 2> counted{};
            buffers.counters.read(0, counted);
            const std::size_t count = std::bit_cast<std::uint32_t>(counted[0]);
            if (std::bit_cast<std::uint32_t>(counted[1]) != 0) {
                return false;
            }
            if (count > layout.capacity) {
                // As many rows as have room if the notes are spread evenly, less an eighth; one
                // row always has.
                step = std::clamp<std::size_t>(rows * layout.capacity / count * 7 / 8, 1, rows - 1);
                continue;
            }
            const std::size_t plane = rows * width;
            for (std::size_t c = 0; c < channels; ++c) {
                float* samples = result.plane(c).data() + first * width;
                read_buffer(buffers.results, c * plane, plane,
                            [samples](std::size_t begin, std::span<const float> part) {
                                std::memcpy(samples + begin, part.data(), part.size_bytes());
                            });
            }
            if (count > 0) {
                read_words(buffers.segments, segment_table, 2 * segments * rows * channels);
                read_words(buffers.notes, notes, note_words * count);
                parallel_for(rows * channels, 16, quiet, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t line = begin; line < end; ++line) {
                        const std::uint32_t* entries = segment_table.data() + 2 * line * segments;
                        for (std::size_t s = 0; s < segments; ++s) {
                            const DeviceNote* note = notes.data() + entries[2 * s];
                            for (std::uint32_t k = 0; k < entries[2 * s + 1]; ++k) {
                                pass.clamped->note(line / rows, first + line % rows,
                                                   note[k].column, note[k].light, 0.0,
                                                   note[k].lower);
                            }
                        }
                    }
                });
            }
            first += rows;
            context.report_progress(static_cast<double>(first) / static_cast<double>(height));
        }
    }
    return true;
}

DeviceResampling::DeviceResampling(const ExecutionContext& context, Interpolation interpolation,
                                   std::size_t width, std::size_t height, std::size_t channels,
                                   std::size_t at_once)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.device = context.gpu.device;
    state.interpolation = interpolation;
    state.max_pixels = context.gpu.max_tile_pixels;
    const GpuDeviceInfo& info = state.device->info();
    state.name = info.name;
    const std::string start = "The frames were resampled on the CPU: the GPU device " + info.name;
    if (interpolation != Interpolation::bicubic && interpolation != Interpolation::lanczos3) {
        state.refusal = start + " resamples with the bicubic and Lanczos-3 interpolations only.";
        return;
    }
    if (!info.float64) {
        state.refusal = start + " has no 64-bit floating point with rounding to nearest in its "
                                "kernels, which resampling needs.";
        return;
    }
    // In the emulation of 64-bit arithmetic a graphics card is slower than the CPU's threads.
    // Tests force it to compare its results.
    try {
        if (!float64_emulation_forced(*state.device) &&
            float64_way(*state.device, Float64Arithmetic::with_division) != Float64Way::native) {
            state.refusal = start + " divides 64-bit numbers exactly only in slow emulation.";
            return;
        }
    } catch (const GpuError& error) {
        state.refusal = start + " could not be used: " + error.what();
        return;
    }
    state.buffer_words =
        std::min<std::uint64_t>(info.max_buffer_size / sizeof(float), most_buffer_words);
    const std::size_t used = std::clamp<std::size_t>(channels, 1, most_resampling_channels);
    const std::size_t rows = std::max<std::size_t>(height, 1);
    const std::size_t columns = std::max<std::size_t>(width, 1);
    const std::size_t grid = (columns / distortion_step + 2) * (rows / distortion_step + 2);
    const std::size_t strip = std::min(rows, least_strip_rows);
    // A strip of a frame turned by a small angle needs little more rows of the frame than its own.
    const std::uint64_t least =
        layout_of(columns, std::min(rows, 2 * strip), columns, strip, used, grid).bytes();
    const std::uint64_t whole = layout_of(columns, rows, columns, rows, used, grid).bytes();
    const std::size_t sets = std::clamp<std::size_t>(at_once, 1, most_sets);
    // Frames of more rows than the reference find some room beyond the whole layout.
    const std::uint64_t wanted = std::max(least, (whole + whole / 16) * sets);
    state.reservation = reserve_gpu_memory(context, least, wanted);
    if (!state.reservation.granted()) {
        state.refusal = start + " " + gpu_memory_allowance_text(state.reservation.allowance()) +
                        ", too little for " + std::to_string(strip) + " rows of the frames.";
        return;
    }
    const std::uint64_t bytes = state.reservation.bytes();
    state.sets.resize(
        std::clamp<std::size_t>(static_cast<std::size_t>(bytes / whole), 1, sets));
    state.set_bytes = bytes / state.sets.size();
}

DeviceResampling::~DeviceResampling() = default;

bool DeviceResampling::first_pass(const ResamplingPass& pass, const ExecutionContext& context) {
    State& state = *state_;
    if (!state.active()) {
        return false;
    }
    const std::size_t channels = pass.frame->channels();
    if (channels == 0 || channels > most_resampling_channels) {
        return state.leave(&State::many_channels);
    }
    if (!pass.perspective && !(pass.widen_x < 2.0 && pass.widen_y < 2.0)) {
        return state.leave(&State::wide);
    }
    const std::optional<Layout> layout = state.layout_for(pass);
    if (!layout) {
        return state.leave(&State::large);
    }
    BufferSet* set = state.take(context);
    if (set == nullptr) {
        return false;
    }
    struct Return {
        State& state;
        BufferSet& set;
        ~Return() { state.give(set); }
    } const giving{state, *set};
    try {
        const GpuKernel kernel = state.kernel_for(channels);
        if (!set->buffers || !set->buffers->layout.holds(*layout)) {
            // The old buffers go first: both would not fit the reservation.
            set->buffers.reset();
            set->buffers.emplace(*state.device, *layout);
        }
        return state.compute(pass, *layout, kernel, *set->buffers, context) ||
               state.leave(&State::wide);
    } catch (const GpuError& error) {
        state.fail(error.what());
        return false;
    }
}

std::string DeviceResampling::note() const {
    const State& state = *state_;
    const std::lock_guard lock(state.mutex);
    if (!state.refusal.empty()) {
        return state.refusal;
    }
    std::string reasons;
    const auto add = [&reasons](bool holds, const std::string& reason) {
        if (holds) {
            reasons += (reasons.empty() ? "" : "; ") + reason;
        }
    };
    add(state.wide, "frames whose scale reduces them by 2 or more");
    add(state.many_channels,
        "frames of more than " + std::to_string(most_resampling_channels) + " channels");
    add(state.large, "frames too large for the memory it may take");
    return reasons.empty() ? std::string()
                           : "The CPU resampled what the GPU device " + state.name +
                                 " does not take: " + reasons + ".";
}

} // namespace starbench::detail
