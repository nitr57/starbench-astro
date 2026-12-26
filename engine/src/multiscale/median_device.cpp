// SPDX-License-Identifier: GPL-3.0-or-later

#include "multiscale/median_device.h"

#include "gpu/float64_way.h"
#include "gpu/tiled_kernel.h"
#include "process/parallel.h"

#include "kernels/disc_median.comp.h"
#include "kernels/small_disc_median.comp.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <map>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace starbench::detail {

namespace {

/// The side of the tile of samples one work group computes (TILE of the kernel).
constexpr std::size_t tile = 32;

constexpr std::size_t largest_radius = 64;

/// The tiles of one submission of the kernel, so that none keeps the device long: a graphics
/// card computes them in 10 to 40 ms.
constexpr std::size_t tiles_per_submission = 2048;

/// The passes over its region a tile may take before it gives up. Most tiles take a few; the
/// slowest tile of an image took 7 to 29, and of planes made to be difficult 55.
constexpr unsigned usual_steps = 96;

/// The memory the kernel shares within a work group, with some to spare (30 124 bytes at radius
/// 64 with two discs), and the invocations of a group (its local size).
constexpr std::uint32_t shared_bytes = 30 * 1024;
constexpr std::uint32_t group_invocations = 256;

/// The largest buffer, in words, whatever the device allows: its indices stay below 2^31.
constexpr std::uint64_t most_buffer_words = (std::uint64_t{1} << 31U) - 1;

/// Words of the kernel's working memory per sample of a submission: two keys for each disc.
constexpr std::uint64_t found_words = 8;

/// The kernel's parameter block; mirrors Parameters of disc_median.comp.
struct Parameters {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t source_first;
    std::uint32_t target_first;
    std::uint32_t tile_row;
    std::uint32_t most_scans;
    std::array<std::uint32_t, 2> disc_samples;
};

/// The samples of one submission of small_disc_median.comp: a graphics card computes them in a few
/// milliseconds.
constexpr std::size_t samples_per_submission = std::size_t{1} << 22U;

/// Invocations per work group of small_disc_median.comp, along the rows.
constexpr std::size_t small_group = 64;

/// The parameter block of small_disc_median.comp.
struct SmallParameters {
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t first_row;
};

std::uint32_t word(std::size_t value) { return static_cast<std::uint32_t>(value); }

std::size_t quotient_up(std::size_t a, std::size_t b) { return a / b + (a % b != 0 ? 1 : 0); }

/// The largest w >= 0 with w^2 <= value.
std::size_t whole_root(std::size_t value) {
    std::size_t w = 0;
    while ((w + 1) * (w + 1) <= value) {
        ++w;
    }
    return w;
}

/// The discs of a scale as the kernel takes them: the half widths per row, the inner disc in the
/// low 16 bits, and the samples of each.
struct KernelDiscs {
    std::vector<float> widths;
    std::array<std::uint32_t, 2> samples{};
};

KernelDiscs kernel_discs(std::size_t radius, MedianDiscs choice) {
    const std::size_t square = radius * radius;
    const bool one = choice == MedianDiscs::one;
    const std::array<std::size_t, 2> limits{one ? square + radius / 2 : square, square + radius};
    KernelDiscs discs;
    for (std::size_t row = 0; row <= 2 * radius; ++row) {
        const std::size_t d = row > radius ? row - radius : radius - row;
        std::uint32_t entry = 0;
        for (std::size_t disc = 0; disc < 2; ++disc) {
            // Every disc reaches the rows -radius and radius, its bound being at least their
            // square.
            const std::size_t w = whole_root(limits.at(disc) - d * d);
            entry |= word(w) << (16 * disc);
            discs.samples.at(disc) += word(2 * w + 1);
        }
        discs.widths.push_back(std::bit_cast<float>(entry));
    }
    return discs;
}

/// The selection of the median of the words v[0] to v[count - 1], count odd and at least 5, as
/// the macros of small_disc_median.comp. It holds count / 2 + 2 of the words at first. The least
/// and the greatest of those it holds have too many others above or below them to be the median:
/// it drops both, takes the next word in, and so on until three are left, whose middle one is
/// the median. This is the forgetful selection of G. Perrot, S. Domas and R. Couturier,
/// "Fine-tuned high-speed implementation of a GPU-based median filter", Journal of Signal
/// Processing Systems 75 (2014), 185-190.
std::string selection_network(std::size_t count) {
    std::string text;
    const auto order = [&text](std::size_t lesser, std::size_t greater) {
        text += "ORDER(" + std::to_string(lesser) + "," + std::to_string(greater) + ") ";
    };
    std::vector<std::size_t> held(count / 2 + 2);
    std::iota(held.begin(), held.end(), std::size_t{0});
    std::size_t next = held.size();
    while (held.size() > 3) {
        // Halves whose words are ordered in pairs, so that the least word is in the first half
        // or in the middle and the greatest in the second half or in the middle.
        const std::size_t half = held.size() / 2;
        const std::size_t last = held.size() - 1;
        for (std::size_t i = 0; i < half; ++i) {
            order(held[i], held[last - i]);
        }
        const std::size_t least = held.front();
        const std::size_t greatest = held[last - half + 1];
        if (held.size() % 2 != 0) {
            order(least, held[half]);
            order(held[half], greatest);
        }
        for (std::size_t i = 1; i < half; ++i) {
            order(least, held[i]);
        }
        for (std::size_t i = last - half + 2; i <= last; ++i) {
            order(held[i], greatest);
        }
        held.erase(held.begin() + static_cast<std::ptrdiff_t>(last - half + 1));
        held.erase(held.begin());
        if (next < count) {
            held.push_back(next++);
        }
    }
    return text + "MIDDLE(" + std::to_string(held[0]) + "," + std::to_string(held[1]) + "," +
           std::to_string(held[2]) + ")";
}

/// The settings of small_disc_median.comp for a radius, as #define lines.
std::string small_disc_defines(std::size_t radius) {
    const auto r = static_cast<int>(radius);
    std::array<std::string, 2> offsets; // of the inner disc, and of the ring around it
    std::array<std::size_t, 2> samples{};
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            const int square = dx * dx + dy * dy;
            if (square <= r * r + r) {
                const std::size_t part = square <= r * r ? 0 : 1;
                offsets.at(part) += ",ivec2(" + std::to_string(dx) + "," + std::to_string(dy) + ")";
                ++samples.at(part);
            }
        }
    }
    const std::size_t inner = samples[0];
    const std::size_t outer = samples[0] + samples[1];
    return "#define RADIUS " + std::to_string(radius) + "\n#define INNER_SAMPLES " +
           std::to_string(inner) + "\n#define OUTER_SAMPLES " + std::to_string(outer) +
           "\n#define OFFSETS " + (offsets[0] + offsets[1]).substr(1) + "\n#define SELECT_INNER " +
           selection_network(inner) + "\n#define SELECT_OUTER " + selection_network(outer) + "\n";
}

/// How the planes lie on the device: strips of so many rows of tiles, of which so many are
/// computed in one submission.
struct Layout {
    std::size_t strip = 0;
    std::size_t submitted = 0;
    /// Words of the buffers.
    std::uint64_t samples = 0;
    std::uint64_t results = 0;
    std::uint64_t found = 0;

    [[nodiscard]] std::uint64_t bytes() const noexcept {
        constexpr std::uint64_t small = 2 * largest_radius + 1 + 1;
        return sizeof(float) * (samples + results + found + small);
    }
    [[nodiscard]] std::uint64_t largest() const noexcept {
        return std::max({samples, results, found});
    }
};

/// The rows of the source that the tiles from row first on reach, strip rows of them: the radius
/// around the strip, and above it one tile more, since the region of a tile that ends beyond the
/// plane is folded back by up to so much further.
struct Rows {
    std::size_t first = 0;
    std::size_t end = 0;
};
Rows source_rows(std::size_t height, std::size_t radius, std::size_t first, std::size_t strip) {
    const std::size_t above = radius + tile;
    const std::size_t top = first * tile;
    return {top > above ? top - above : 0, std::min(height, top + strip * tile + radius)};
}

Layout layout_of(PlaneSize size, std::size_t strip) {
    const std::size_t across = quotient_up(size.width, tile);
    const std::size_t rows = std::min(size.height, strip * tile);
    const std::size_t reached = std::min(size.height, strip * tile + 2 * largest_radius + tile);
    Layout layout;
    layout.strip = strip;
    layout.submitted = std::clamp<std::size_t>(tiles_per_submission / across, 1, strip);
    layout.samples = 2 * std::uint64_t{size.width} * reached;
    layout.results = 2 * std::uint64_t{size.width} * rows;
    layout.found = found_words * tile * tile * std::uint64_t{across} * layout.submitted;
    return layout;
}

struct Buffers {
    GpuBuffer samples;
    GpuBuffer widths;
    GpuBuffer found;
    GpuBuffer results;
    GpuBuffer status;

    Buffers(GpuDevice& device, const Layout& layout)
        : samples(create_upload_buffer(device, layout.samples)),
          widths(create_upload_buffer(device, 2 * largest_radius + 1)),
          found(device.create_buffer(layout.found)), results(device.create_buffer(layout.results)),
          status(device.create_buffer(1)) {}
};

/// The kernels of a run, by radius and choice of discs.
class Kernels {
  public:
    /// Notes a kernel that the run will need.
    void add(std::size_t radius, MedianDiscs disc_choice) {
        kernels_.try_emplace({radius, disc_choice});
    }

    /// The kernel, compiled together with all others noted and not compiled yet: several at once
    /// on the threads context allows.
    const GpuKernel& get(GpuDevice& device, std::size_t radius, MedianDiscs disc_choice,
                         const ExecutionContext& context) {
        add(radius, disc_choice);
        const std::optional<GpuKernel>& kernel = kernels_.at({radius, disc_choice});
        if (!kernel) {
            compile(device, context);
        }
        return *kernel;
    }

  private:
    using Map = std::map<std::pair<std::size_t, MedianDiscs>, std::optional<GpuKernel>>;

    void compile(GpuDevice& device, const ExecutionContext& context) {
        std::vector<Map::value_type*> waiting;
        for (auto& entry : kernels_) {
            if (!entry.second) {
                waiting.push_back(&entry);
            }
        }
        ExecutionContext quiet;
        quiet.cancel = context.cancel;
        quiet.thread_limit = context.thread_limit;
        parallel_for(waiting.size(), 1, quiet, [&](std::size_t begin, std::size_t end) {
            for (std::size_t i = begin; i < end; ++i) {
                const auto [radius, disc_choice] = waiting[i]->first;
                waiting[i]->second =
                    device_takes_median_radius(radius)
                        ? create_tile_kernel(
                              device, "disc_median", kernels::disc_median,
                              "#define RADIUS " + std::to_string(radius) + "\n#define DISCS " +
                                  (disc_choice == MedianDiscs::one ? "1" : "2") + "\n")
                        : create_tile_kernel(device, "small_disc_median",
                                             kernels::small_disc_median,
                                             small_disc_defines(radius));
            }
        });
    }

    Map kernels_;
};

/// Why the device cannot compute the medians of planes of the size, whatever its memory, to follow
/// "... ran on the processor: "; empty if it can.
std::string inability(GpuDevice& device, PlaneSize size) {
    const GpuDeviceInfo& info = device.info();
    const std::string name = "the GPU device " + info.name;
    if (size.count() == 0) {
        return "the image is empty.";
    }
    // In the emulation of 64-bit arithmetic a graphics card gains nothing over the CPU's threads.
    // Tests force it to compare its results.
    if (!float64_emulation_forced(device) &&
        float64_way(device, Float64Arithmetic::without_division) == Float64Way::emulation) {
        return name + " has no 64-bit floating point with rounding to nearest in its kernels, "
                      "which the medians need.";
    }
    if (info.max_shared_memory < shared_bytes) {
        return name + " offers " + std::to_string(info.max_shared_memory) +
               " bytes of memory per work group; the medians need " + std::to_string(shared_bytes) +
               ".";
    }
    if (info.max_group_invocations < group_invocations) {
        return name + " runs at most " + std::to_string(info.max_group_invocations) +
               " invocations per work group; the medians need " +
               std::to_string(group_invocations) + ".";
    }
    if (quotient_up(size.width, tile) > info.max_work_groups[0]) {
        return "the image is too wide for " + name + ".";
    }
    return {};
}

void throw_if_cancelled(const ExecutionContext& context) {
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
}

/// The parameters of the kernel for the discs of a scale; the rows are left to be set.
Parameters disc_parameters(PlaneSize size, const KernelDiscs& discs, unsigned steps) {
    Parameters parameters{};
    parameters.width = word(size.width);
    parameters.height = word(size.height);
    parameters.most_scans = steps;
    parameters.disc_samples = discs.samples;
    return parameters;
}

/// Submits the kernel for the rows of tiles from first to end, of the down rows of the plane, so
/// many at a time. Checks for cancellation and reports the share of the plane computed, but for
/// the last report, which follows the results.
void submit_tiles(const GpuKernel& kernel, std::span<GpuBuffer* const> buffers,
                  Parameters parameters, std::size_t first, std::size_t end, std::size_t down,
                  std::size_t submitted, const ExecutionContext& context) {
    const std::size_t across = quotient_up(parameters.width, tile);
    for (std::size_t row = first; row < end; row += submitted) {
        throw_if_cancelled(context);
        const std::size_t rows = std::min(submitted, end - row);
        parameters.tile_row = word(row);
        submit_kernel(kernel, buffers, gpu_parameter_bytes(parameters),
                      GpuWorkGroups{.x = word(across), .y = word(rows), .z = 1});
        if (row + rows < down) {
            context.report_progress(static_cast<double>(row + rows) / static_cast<double>(down));
        }
    }
}

/// Whether a tile gave up, as status says once the kernels submitted are done.
bool gave_up(const GpuBuffer& status) {
    std::array<float, 1> word{};
    status.read(0, word);
    return std::bit_cast<std::uint32_t>(word[0]) != 0;
}

} // namespace

struct DeviceMedian::State {
    GpuDevice* device = nullptr;
    PlaneSize size;
    std::string refusal;
    GpuMemoryReservation reservation;
    Layout layout;
    std::optional<Buffers> buffers;
    Kernels kernels;
    unsigned steps = usual_steps;
    std::size_t computed = 0;
    std::size_t given_up = 0;
};

DeviceMedian::DeviceMedian(const ExecutionContext& context, PlaneSize size)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.device = context.gpu.device;
    state.size = size;
    const GpuDeviceInfo& info = state.device->info();
    const std::string device = "the GPU device " + info.name;
    state.refusal = inability(*state.device, size);
    if (!state.refusal.empty()) {
        return;
    }
    std::size_t strip = quotient_up(size.height, tile);
    if (context.gpu.max_tile_pixels != 0) {
        // The rows of a strip with those around it that its tiles reach; one row of tiles always.
        const std::size_t rows = context.gpu.max_tile_pixels / size.width;
        const std::size_t around = 2 * largest_radius + tile;
        if (rows < size.height) {
            strip = std::clamp<std::size_t>(rows > around ? (rows - around) / tile : 0, 1, strip);
        }
    }
    // The whole plane, or the largest of its halves, quarters and so on that the largest buffer
    // and the memory allow.
    const std::uint64_t buffer_words =
        std::min<std::uint64_t>(info.max_buffer_size / sizeof(float), most_buffer_words);
    while (strip > 1 && layout_of(size, strip).largest() > buffer_words) {
        strip = quotient_up(strip, 2);
    }
    const Layout least = layout_of(size, 1);
    if (least.largest() > buffer_words) {
        state.refusal = "the image is too wide for the buffers of " + device + ".";
        return;
    }
    state.reservation = reserve_gpu_memory(context, least.bytes(), layout_of(size, strip).bytes());
    if (!state.reservation.granted()) {
        state.refusal = device + " " + gpu_memory_allowance_text(state.reservation.allowance()) +
                        ", too little for the medians.";
        return;
    }
    while (strip > 1 && layout_of(size, strip).bytes() > state.reservation.bytes()) {
        strip = quotient_up(strip, 2);
    }
    state.layout = layout_of(size, strip);
    state.buffers.emplace(*state.device, state.layout);
}

DeviceMedian::~DeviceMedian() = default;

const std::string& DeviceMedian::refusal() const noexcept { return state_->refusal; }
std::size_t DeviceMedian::scales_computed() const noexcept { return state_->computed; }
std::size_t DeviceMedian::scales_given_up() const noexcept { return state_->given_up; }
void DeviceMedian::limit_steps(unsigned steps) noexcept { state_->steps = steps; }

void DeviceMedian::prepare(std::size_t radius, MedianDiscs disc_choice) {
    if (state_->refusal.empty() && device_takes_median_radius(radius)) {
        state_->kernels.add(radius, disc_choice);
    }
}

bool DeviceMedian::scale(std::span<const double> source, std::size_t radius,
                         std::span<double> target, const ExecutionContext& context,
                         MedianDiscs disc_choice) {
    State& state = *state_;
    const PlaneSize size = state.size;
    if (source.size() != size.count() || target.size() != size.count()) {
        throw std::invalid_argument("DeviceMedian: the planes do not have the size given");
    }
    if (!state.refusal.empty() || !device_takes_median_radius(radius)) {
        return false;
    }
    throw_if_cancelled(context);
    const GpuKernel& kernel = state.kernels.get(*state.device, radius, disc_choice, context);
    Buffers& buffers = *state.buffers;
    const std::array<GpuBuffer*, 5> bound{&buffers.samples, &buffers.widths, &buffers.found,
                                          &buffers.results, &buffers.status};
    const KernelDiscs discs = kernel_discs(radius, disc_choice);
    buffers.widths.write(0, discs.widths);
    buffers.status.write(0, std::array<float, 1>{});

    const std::size_t down = quotient_up(size.height, tile);
    Parameters parameters = disc_parameters(size, discs, state.steps);
    for (std::size_t first = 0; first < down; first += state.layout.strip) {
        const std::size_t end = std::min(first + state.layout.strip, down);
        const Rows reached = source_rows(size.height, radius, first, end - first);
        const double* samples = source.data() + reached.first * size.width;
        write_buffer(buffers.samples, 0, 2 * (reached.end - reached.first) * size.width,
                     [samples](std::size_t begin, std::span<float> part) {
                         std::memcpy(part.data(),
                                     reinterpret_cast<const std::byte*>(samples) +
                                         begin * sizeof(float),
                                     part.size_bytes());
                     });
        parameters.source_first = word(reached.first);
        parameters.target_first = word(first * tile);
        submit_tiles(kernel, bound, parameters, first, end, down, state.layout.submitted, context);
        if (gave_up(buffers.status)) {
            ++state.given_up;
            return false;
        }
        throw_if_cancelled(context);
        const std::size_t begin_row = first * tile;
        const std::size_t end_row = std::min(size.height, end * tile);
        double* results = target.data() + begin_row * size.width;
        read_buffer(buffers.results, 0, 2 * (end_row - begin_row) * size.width,
                    [results](std::size_t begin, std::span<const float> part) {
                        std::memcpy(reinterpret_cast<std::byte*>(results) + begin * sizeof(float),
                                    part.data(), part.size_bytes());
                    });
    }
    ++state.computed;
    context.report_progress(1.0);
    return true;
}

// --- Planes that stay on the device -------------------------------------------------------------

struct DevicePlaneMedian::State {
    GpuDevice* device = nullptr;
    PlaneSize size;
    std::size_t submitted = 0;
    Kernels kernels;
    /// The buffers of disc_median.comp beside the planes; none without a radius it takes.
    std::optional<GpuBuffer> widths;
    std::optional<GpuBuffer> found;
    std::optional<GpuBuffer> status;
    unsigned steps = usual_steps;
};

std::string DevicePlaneMedian::refusal(GpuDevice& device, PlaneSize size) {
    std::string reason = inability(device, size);
    if (reason.empty() && 2 * std::uint64_t{size.count()} > most_buffer_words) {
        reason =
            "the image is too large for the medians on the GPU device " + device.info().name + ".";
    }
    return reason;
}

std::uint64_t DevicePlaneMedian::bytes(PlaneSize size, std::size_t largest) {
    if (largest < smallest_shared_radius) {
        return 0;
    }
    const Layout layout = layout_of(size, quotient_up(size.height, tile));
    return sizeof(float) * (layout.found + 2 * largest_radius + 1 + 1);
}

DevicePlaneMedian::DevicePlaneMedian(GpuDevice& device, PlaneSize size, std::size_t largest)
    : state_(std::make_unique<State>()) {
    State& state = *state_;
    state.device = &device;
    state.size = size;
    if (const std::string reason = refusal(device, size); !reason.empty()) {
        throw std::invalid_argument("DevicePlaneMedian: " + reason);
    }
    for (std::size_t radius = 1; radius <= std::min(largest, largest_radius); radius *= 2) {
        state.kernels.add(radius, MedianDiscs::two_mean);
    }
    if (bytes(size, largest) != 0) {
        const Layout layout = layout_of(size, quotient_up(size.height, tile));
        state.submitted = layout.submitted;
        state.widths.emplace(create_upload_buffer(device, 2 * largest_radius + 1));
        state.found.emplace(device.create_buffer(layout.found));
        state.status.emplace(device.create_buffer(1));
    }
}

DevicePlaneMedian::~DevicePlaneMedian() = default;

void DevicePlaneMedian::limit_steps(unsigned steps) noexcept { state_->steps = steps; }

bool DevicePlaneMedian::scale(GpuBuffer& source, std::size_t radius, GpuBuffer& target,
                              const ExecutionContext& context) {
    State& state = *state_;
    const PlaneSize size = state.size;
    if (source.size() < 2 * size.count() || target.size() < 2 * size.count()) {
        throw std::invalid_argument("DevicePlaneMedian: a plane is too small");
    }
    const bool shared = device_takes_median_radius(radius);
    if (!takes(radius) || (shared && !state.found)) {
        return false;
    }
    throw_if_cancelled(context);
    const GpuKernel& kernel =
        state.kernels.get(*state.device, radius, MedianDiscs::two_mean, context);
    if (shared) {
        const KernelDiscs discs = kernel_discs(radius, MedianDiscs::two_mean);
        state.widths->write(0, discs.widths);
        state.status->write(0, std::array<float, 1>{});
        const std::array<GpuBuffer*, 5> bound{&source, &*state.widths, &*state.found, &target,
                                              &*state.status};
        const std::size_t down = quotient_up(size.height, tile);
        submit_tiles(kernel, bound, disc_parameters(size, discs, state.steps), 0, down, down,
                     state.submitted, context);
        return !gave_up(*state.status);
    }
    const std::array<GpuBuffer*, 2> bound{&source, &target};
    const auto& limit = state.device->info().max_work_groups;
    const std::size_t rows_at_once = std::clamp<std::size_t>(
        samples_per_submission / size.width, 1, std::min<std::size_t>(size.height, limit[1]));
    SmallParameters parameters{word(size.width), word(size.height), 0};
    for (std::size_t row = 0; row < size.height; row += rows_at_once) {
        throw_if_cancelled(context);
        parameters.first_row = word(row);
        submit_kernel(kernel, bound, gpu_parameter_bytes(parameters),
                      GpuWorkGroups{.x = word(quotient_up(size.width, small_group)),
                                    .y = word(std::min(rows_at_once, size.height - row)),
                                    .z = 1});
    }
    return true;
}

void median_scale_with(DeviceMedian* device, std::span<const double> source, PlaneSize size,
                       std::size_t radius, std::span<double> target, std::size_t scratch_bytes,
                       const ExecutionContext& context, MedianDiscs disc_choice) {
    const bool on_device = device != nullptr && device_takes_median_radius(radius);
    if (on_device && device->scale(source, radius, target, context, disc_choice)) {
        return;
    }
    if (on_device) {
        context.report_processor();
    }
    median_scale(source, size, radius, target, scratch_bytes,
                 on_device ? context.part(1.0, 1.0) : context, disc_choice);
}

} // namespace starbench::detail
