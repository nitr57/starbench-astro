// SPDX-License-Identifier: GPL-3.0-or-later

#include "gpu/tiled_kernel.h"

#include "gpu/gpu_common.h"

#include "kernels/float64.glsl.h"
#include "kernels/float64_bits.glsl.h"
#include "kernels/float64_native.glsl.h"
#include "kernels/tile_header.glsl.h"
#include "kernels/tone_range.glsl.h"
#include "process/parallel.h"
#include "tiling/tile_plan.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace starbench::detail {

// How preferred_tile_pixels was chosen. The reference system is a desktop graphics card with 20 GB
// and a 32-core processor. The midtone transfer of midtone_stretch, a kernel that is limited by the
// transfers, was run over a 6224 x 4168 RGB image (311 MB) and a 9576 x 6388 mono image (245 MB)
// with tile limits from 2^18 to 2^26 pixels (medians of 7 runs, Release build):
//
//     tile limit          2^18   2^20   2^22   2^23   2^24   2^25   one tile
//     RGB: tiles           100     25      7      4      2      1      1
//          ms              133    106     81     72     67     64     64
//     mono: tiles          237     59     15      8      4      2      1
//          ms              115     86     65     58     53     52     50
//
// In these measurements each tile waited for its transfers and its kernel run, so larger tiles were
// faster all the way up; the kernel itself takes 1 ms. (The copies of the next tile now overlap the
// kernel of the current one, which favours smaller tiles a little.) 2^24 pixels are within 6 % of a
// single tile on both images, keep the two device buffers of an RGB run at 400 MB, and leave
// several progress steps for large images. On lavapipe (CPU, 128 MiB largest buffer, so at most 11
// million RGB pixels per tile) the tile size changes the time by about 10 % either way, without a
// trend.

namespace {

using Clock = std::chrono::steady_clock;

/// Adds the time since start to total, if times are collected, and restarts the clock.
class Stopwatch {
  public:
    explicit Stopwatch(bool enabled) : enabled_(enabled) { restart(); }

    void add_to(double& total) {
        if (enabled_) {
            const Clock::time_point now = Clock::now();
            total += std::chrono::duration<double>(now - start_).count();
            start_ = now;
        }
    }

    void restart() {
        if (enabled_) {
            start_ = Clock::now();
        }
    }

  private:
    bool enabled_;
    Clock::time_point start_;
};

std::uint32_t to_uint32(std::size_t value) {
    // Images are planned only if their buffers fit the device, whose buffers hold fewer than
    // 2^32 bytes; their dimensions are smaller still.
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        throw std::length_error("tile kernel: a dimension of " + std::to_string(value) +
                                " does not fit the tile header");
    }
    return static_cast<std::uint32_t>(value);
}

std::size_t ceil_divide(std::size_t a, std::size_t b) { return a / b + (a % b != 0 ? 1 : 0); }

/// Where every run adds its durations while measurements are made (measure_tile_runs).
std::atomic<TileRunTimes*> measured_runs{nullptr};

/// Writes to every page of the image's samples on the threads of the context. The first write to
/// a page of a new allocation makes the operating system provide it (a page fault); reading the
/// result back from the device would otherwise spend most of its time there (on one thread, 110
/// of 140 ms for 300 MB on the reference system, see preferred_tile_pixels; on the four threads of
/// a transfer, 85 to 115 ms instead of 30 ms for 460 MB, with 20 ms for touching the pages on all
/// threads). The samples are overwritten afterwards.
void touch_pages(Image& image, const ExecutionContext& context) {
    constexpr std::size_t stride = 4096 / sizeof(float);
    const std::span<float> samples = image.samples();
    ExecutionContext quiet;
    quiet.cancel = context.cancel;
    quiet.thread_limit = context.thread_limit;
    parallel_for(ceil_divide(samples.size(), stride), 256, quiet,
                 [&](std::size_t begin, std::size_t end) {
                     for (std::size_t page = begin; page < end; ++page) {
                         samples[page * stride] = 0.0F;
                     }
                 });
}

} // namespace

void measure_tile_runs(TileRunTimes* sink) noexcept { measured_runs.store(sink); }

namespace {

/// The declarations, in alphabetical order (float64_declarations).
constexpr std::array<Float64Declaration, 23> declarations{{
    {"adaptive_histogram_equalisation", Float64Arithmetic::with_division},
    {"arcsinh_stretch", Float64Arithmetic::with_division},
    {"channel_scale", Float64Arithmetic::without_division},
    {"colour_ranges", Float64Arithmetic::with_division},
    {"convolution", Float64Arithmetic::with_division},
    {"curves", Float64Arithmetic::with_division},
    {"disc_median", Float64Arithmetic::without_division},
    {"dynamic_range_compression", Float64Arithmetic::with_division},
    {"dynamic_range_compression_image", Float64Arithmetic::with_division},
    {"equalisation_blocks", Float64Arithmetic::with_division},
    {"equalisation_nodes", Float64Arithmetic::with_division},
    {"equalisation_places", Float64Arithmetic::with_division},
    {"equalisation_sums", Float64Arithmetic::without_division},
    {"equalisation_tables", Float64Arithmetic::with_division},
    {"gaussian_smoothing", Float64Arithmetic::with_division},
    {"green_cast_removal", Float64Arithmetic::with_division},
    {"integration", Float64Arithmetic::without_division},
    {"masked_stretch", Float64Arithmetic::with_division},
    {"resampling", Float64Arithmetic::with_division},
    {"saturation", Float64Arithmetic::with_division},
    {"small_disc_median", Float64Arithmetic::without_division},
    {"star_stretch", Float64Arithmetic::with_division},
    {"unsharp_mask", Float64Arithmetic::with_division},
}};

} // namespace

std::span<const Float64Declaration> float64_declarations() noexcept { return declarations; }

Float64Arithmetic float64_arithmetic(std::string_view kernel) noexcept {
    for (const Float64Declaration& declaration : declarations) {
        if (declaration.kernel == kernel) {
            return declaration.arithmetic;
        }
    }
    return Float64Arithmetic::none;
}

GpuKernel create_tile_kernel(GpuDevice& device, std::string_view name, std::string_view source,
                             std::string_view defines, const GpuMemoryTrace* trace) {
    const Float64Way way = float64_way(device, float64_arithmetic(name));
    if (trace) {
        trace->sample(std::string("shader FP64=") + float64_way_name(way));
    }
    std::string text = tile_kernel_source(source, way);
    if (!defines.empty()) {
        const std::size_t version = text.find("#version");
        const std::size_t line_end = text.find('\n', version);
        text.insert(line_end + 1, defines);
    }
    return create_kernel(
        device, name, text,
        KernelCompilation{.exact_float_controls = way != Float64Way::emulation, .trace = trace});
}

std::string tile_kernel_source(std::string_view source, Float64Way way) {
    // #version must come before anything but comments and white space, so the prelude follows it.
    std::size_t position = 0;
    std::size_t line = 1;
    while (position < source.size()) {
        const std::size_t end = std::min(source.find('\n', position), source.size());
        std::string_view text = source.substr(position, end - position);
        while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
            text.remove_prefix(1);
        }
        if (text.starts_with("#version")) {
            const std::size_t after = std::min(end + 1, source.size());
            std::string result(source.substr(0, after));
            if (end == source.size()) {
                result += '\n';
            }
            result += kernels::tile_header;
            result += '\n';
            result += kernels::float64_bits;
            result += way == Float64Way::native_without_division ? "\n#define F64_DIVISION 0\n"
                                                                 : "\n#define F64_DIVISION 1\n";
            result += way == Float64Way::emulation ? kernels::float64 : kernels::float64_native;
            result += '\n';
            result += kernels::tone_range;
            // GLSL numbers the line after "#line n" as n.
            result += "\n#line " + std::to_string(line + 1) + "\n";
            result += source.substr(after);
            return result;
        }
        position = end + 1;
        ++line;
    }
    throw std::invalid_argument("tile kernel: the source has no #version line");
}

std::size_t tile_pixel_limit(const GpuDeviceInfo& device, std::uint64_t memory_allowance,
                             std::size_t channels, std::size_t requested,
                             std::size_t scratch_planes) {
    const std::uint64_t bytes_per_pixel = std::uint64_t{std::max<std::size_t>(channels, 1)} * 4;
    // The input buffer is larger than the output; it and the scratch buffer must fit the largest
    // buffer.
    const std::uint64_t largest_planes = std::max<std::uint64_t>(scratch_planes, 1);
    const std::uint64_t buffer_limit = device.max_buffer_size / (bytes_per_pixel * largest_planes);
    // All buffers together within what a process may take of the device's memory, so that other
    // users of the device keep room.
    const std::uint64_t memory_limit =
        memory_allowance / ((2 + std::uint64_t{scratch_planes}) * bytes_per_pixel);
    std::uint64_t limit = std::min(buffer_limit, memory_limit);
    limit = std::min<std::uint64_t>(limit, requested != 0 ? requested : preferred_tile_pixels);
    limit = std::min<std::uint64_t>(limit, std::numeric_limits<std::size_t>::max());
    return static_cast<std::size_t>(std::max<std::uint64_t>(limit, 1));
}

namespace {

/// Bytes of the buffers of a run whose tiles hold at most padded pixels (margins included) and
/// cores of at most core pixels, as run_tile_kernel makes them.
std::uint64_t tile_run_bytes(std::size_t channels, const TileKernel& kernel, std::uint64_t padded,
                             std::uint64_t core) {
    const std::uint64_t per_pixel = std::uint64_t{channels} * sizeof(float);
    return per_pixel * (padded * (1 + std::uint64_t{kernel.scratch_planes}) + core) +
           std::uint64_t{kernel.constants.size()} * sizeof(float);
}

} // namespace

TileMemory reserve_tile_memory(const ExecutionContext& context, std::size_t width,
                               std::size_t height, std::size_t channels, const TileKernel& kernel) {
    if (context.gpu.device == nullptr) {
        throw std::invalid_argument("reserve_tile_memory: the context has no GPU device");
    }
    const GpuDeviceInfo& info = context.gpu.device->info();
    const std::string what = "kernel '" + std::string(kernel.name) + "'";
    const std::uint64_t needed = smallest_tile_limit(width, height, kernel.margin);
    // What the tiles would be without a limit of memory: the most the run wants.
    const std::size_t largest =
        tile_pixel_limit(info, std::numeric_limits<std::uint64_t>::max(), channels,
                         context.gpu.max_tile_pixels, kernel.scratch_planes);
    const auto refusal = [&](std::size_t limit) {
        return info.name + ": " + what + " needs " + std::to_string(kernel.margin) +
               " pixels of the image on every side of each tile, so even a tile with a single "
               "pixel needs " +
               std::to_string(needed) + " pixels, but tiles may have at most " +
               std::to_string(limit) + " pixels (";
    };
    if (largest < needed) {
        const bool requested =
            context.gpu.max_tile_pixels != 0 && largest == context.gpu.max_tile_pixels;
        if (requested) {
            throw GpuError(refusal(largest) + "the tile size set for this run)");
        }
        throw GpuError(refusal(largest) + "what the device's buffers allow for " +
                       std::to_string(channels) + " channel(s))");
    }
    const TilePlan whole = plan_tiles({width, height, kernel.margin, largest});
    const std::uint64_t constants = std::uint64_t{kernel.constants.size()} * sizeof(float);
    // tile_pixel_limit keeps every buffer within (2 + scratch planes) planes of the tile limit.
    const std::uint64_t least =
        needed * (2 + std::uint64_t{kernel.scratch_planes}) * channels * sizeof(float) + constants;
    const std::uint64_t wanted = tile_run_bytes(channels, kernel, whole.largest_padded_pixels(),
                                                whole.tile(0).core.pixel_count());
    TileMemory memory{.reservation = reserve_gpu_memory(context, least, wanted), .limit = 0};
    const GpuMemoryReservation& reservation = memory.reservation;
    if (!reservation.granted()) {
        // Where the memory is what limits the tiles, the device is too full now: the process
        // runs on the CPU (Process::apply).
        const std::uint64_t bytes = reservation.allowance().bytes;
        throw GpuMemoryError(
            refusal(tile_pixel_limit(info, bytes > constants ? bytes - constants : 0, channels,
                                     context.gpu.max_tile_pixels, kernel.scratch_planes)) +
            "the device " + gpu_memory_allowance_text(reservation.allowance()) + ")");
    }
    memory.limit = reservation.bytes() >= wanted
                       ? largest
                       : std::max<std::size_t>(
                             tile_pixel_limit(info, reservation.bytes() - constants, channels,
                                              context.gpu.max_tile_pixels, kernel.scratch_planes),
                             static_cast<std::size_t>(needed));
    return memory;
}

namespace {

Image run_tiles(const Image& input, const TileKernel& kernel,
                std::span<const std::vector<std::byte>> parameters, const ExecutionContext& context,
                const TileRunOptions& options, std::span<const TileOperation> following) {
    if (context.gpu.device == nullptr) {
        throw std::invalid_argument("run_tile_kernel: the context has no GPU device");
    }
    GpuDevice& device = *context.gpu.device;
    const GpuDeviceInfo& info = device.info();
    const std::size_t width = input.width();
    const std::size_t height = input.height();
    const std::size_t channels = input.channels();
    const std::string what = "kernel '" + std::string(kernel.name) + "'";

    const auto validate = [&](std::span<const std::vector<std::byte>> blocks) {
        if (blocks.size() != 1 && blocks.size() != channels) {
            throw std::invalid_argument(
                "run_tile_kernel: " + what + " got " + std::to_string(blocks.size()) +
                " parameter blocks for an image of " + std::to_string(channels) + " channel(s)");
        }
        for (const auto& block : blocks) {
            if (block.size() > max_tile_parameter_size) {
                throw std::invalid_argument("run_tile_kernel: " + what +
                                            " got a parameter block of " +
                                            std::to_string(block.size()) + " bytes; at most " +
                                            std::to_string(max_tile_parameter_size) + " fit");
            }
        }
    };
    validate(parameters);
    for (const auto& operation : following) {
        validate(operation.parameters);
    }
    if (kernel.passes == 0) {
        throw std::invalid_argument("run_tile_kernel: " + what + " must have at least one pass");
    }
    const auto variants = kernel.variants;
    if (!variants.empty() && (variants.size() != kernel.passes || parameters.size() != 1)) {
        throw std::invalid_argument("run_tile_kernel: " + what +
                                    " needs one variant per pass and one parameter block");
    }
    GpuMemoryTrace trace(device, options.trace_label);
    if (trace.enabled()) {
        trace.sample("start image=" + std::to_string(width) + "x" + std::to_string(height) + "x" +
                     std::to_string(channels));
    }
    // Reserved once, when the run decides its tiles; held until its buffers are gone.
    const ResidentTileInput* resident = options.resident;
    TileMemory memory;
    if (resident) {
        const std::uint64_t used =
            (std::uint64_t{resident->image.size()} + resident->constants.size()) * sizeof(float);
        if (!following.empty() || kernel.passes != 1 || kernel.margin != 0 ||
            kernel.scratch_planes != 0 || !kernel.constants.empty() ||
            resident->image.size() != input.sample_count() || !resident->reservation.granted() ||
            resident->reservation.bytes() < used + channels * sizeof(float)) {
            throw std::invalid_argument("run_tile_kernel: incompatible resident input");
        }
        // Only the output varies with the tile size. The input already fits one buffer.
        const auto room = (resident->reservation.bytes() - used) / (channels * sizeof(float));
        const auto requested = context.gpu.max_tile_pixels;
        memory.limit = static_cast<std::size_t>(
            std::min<std::uint64_t>(room, requested != 0 ? requested : preferred_tile_pixels));
    } else {
        memory = reserve_tile_memory(context, width, height, channels, kernel);
    }
    const TilePlan plan = plan_tiles({width, height, kernel.margin, memory.limit});

    TileRunTimes local_times;
    TileRunTimes* const sink = options.times != nullptr ? options.times : measured_runs.load();
    const bool measuring = sink != nullptr;
    TileRunTimes& times = measuring ? *sink : local_times;
    Stopwatch stopwatch(measuring);

    if (trace.enabled()) {
        const auto& reservation = resident ? resident->reservation : memory.reservation;
        trace.sample("select FP64 tiles=" + std::to_string(plan.size()) +
                     " runReservation=" + byte_size_text(reservation.bytes()));
    }
    const bool scratch = kernel.scratch_planes != 0;
    const bool constants = resident || !kernel.constants.empty();
    const std::size_t buffer_count = std::size_t{2} + (scratch ? 1U : 0U) + (constants ? 1U : 0U);
    std::vector<GpuKernel> compiled;
    const std::size_t count = variants.empty() ? 1 + following.size() : variants.size();
    for (std::size_t i = 0; i < count; ++i) {
        if (trace.enabled() && !variants.empty()) {
            trace.sample("pass=" + std::to_string(i + 1) + "/" + std::to_string(count));
        }
        const auto defines = variants.empty() ? std::string_view{} : variants[i].defines;
        const auto& step = i == 0 || !variants.empty() ? kernel : following[i - 1].kernel;
        compiled.push_back(create_tile_kernel(device, step.name, step.source, defines,
                                              trace.enabled() ? &trace : nullptr));
        if (compiled.back().local_size()[2] != 1) {
            throw std::invalid_argument("run_tile_kernel: " + what +
                                        " must have a local group size of 1 in z");
        }
        if (compiled.back().buffer_count() != buffer_count) {
            throw std::invalid_argument(
                "run_tile_kernel: " + what + " declares " +
                std::to_string(compiled.back().buffer_count()) +
                " buffers; with its scratch planes and constants it needs " +
                std::to_string(buffer_count));
        }
    }
    // Tiles are numbered row by row, and the larger parts of each axis come first, so tile 0 has
    // the largest core.
    const std::size_t largest_padded = plan.largest_padded_pixels();
    const std::size_t largest_core = plan.tile(0).core.pixel_count();
    trace.sample("allocate buffers");
    std::optional<GpuBuffer> input_buffer;
    if (!resident) {
        input_buffer.emplace(device.create_buffer(channels * largest_padded));
    }
    GpuBuffer output_buffer = device.create_buffer(channels * largest_core);
    std::vector<GpuBuffer*> buffers{resident ? &resident->image : &*input_buffer, &output_buffer};
    std::optional<GpuBuffer> scratch_buffer;
    if (scratch) {
        scratch_buffer.emplace(
            device.create_buffer(kernel.scratch_planes * channels * largest_padded));
        buffers.push_back(&*scratch_buffer);
    }
    std::optional<GpuBuffer> constant_buffer;
    if (resident) {
        buffers.push_back(&resident->constants);
    } else if (constants) {
        // Copy the words straight into each transfer block, preserving every bit even where
        // a word would be a signalling NaN as a float.
        constant_buffer.emplace(device.create_buffer(kernel.constants.size()));
        trace.sample("upload constants");
        write_buffer(*constant_buffer, 0, kernel.constants.size(),
                     [&](std::size_t first, std::span<float> part) {
                         std::memcpy(part.data(), kernel.constants.data() + first,
                                     part.size_bytes());
                     });
        buffers.push_back(&*constant_buffer);
    }
    trace.sample("allocate host output");
    Image output = Image::uninitialized(width, height, channels);
    output.metadata() = input.metadata();
    touch_pages(output, context);
    stopwatch.add_to(times.buffers);

    std::array<std::uint32_t, 3> group_limit = info.max_work_groups;
    if (options.max_work_groups != 0) {
        for (std::uint32_t& value : group_limit) {
            value = std::min(value, options.max_work_groups);
        }
    }
    const auto write_tile = [&](const Tile& tile) {
        write_buffer(*buffers[0], 0, channels * tile.padded.pixel_count(),
                     [&](std::size_t first, std::span<float> part) {
                         gather_tile_part(input, tile.padded, first, part);
                     });
    };
    // The parameter blocks of the runs of one tile, header and kernel's own parameters, and the
    // runs; the header differs from run to run.
    std::vector<std::array<std::byte, sizeof(TileHeader) + max_tile_parameter_size>> blocks;
    std::vector<std::size_t> sizes;
    std::vector<GpuWorkGroups> groups_of_runs;
    std::vector<GpuDispatch> dispatches;
    std::vector<std::size_t> first_dispatch(count);

    // The tiles overlap in one way: while the device computes a tile, the next one is copied into
    // the staging memory, and the device copies it into the input buffer once the kernel has
    // finished (every operation is ordered after the work submitted before it).
    if (context.cancel_requested()) {
        throw ProcessCancelled();
    }
    if (!resident) {
        trace.sample("upload");
        write_tile(plan.tile(0));
    }
    stopwatch.add_to(times.write);
    for (std::size_t index = 0; index < plan.size(); ++index) {
        if (context.cancel_requested()) {
            throw ProcessCancelled();
        }
        Tile tile = plan.tile(index);
        if (resident) {
            tile.padded = {0, 0, width, height};
        }
        const std::size_t core_pixels = tile.core.pixel_count();

        TileHeader header;
        header.tile_width = to_uint32(tile.padded.width);
        header.tile_height = to_uint32(tile.padded.height);
        header.tile_channels = to_uint32(channels);
        header.tile_x = to_uint32(tile.padded.x);
        header.tile_y = to_uint32(tile.padded.y);
        header.core_x = to_uint32(tile.core.x - tile.padded.x);
        header.core_y = to_uint32(tile.core.y - tile.padded.y);
        header.core_width = to_uint32(tile.core.width);
        header.core_height = to_uint32(tile.core.height);
        header.image_width = to_uint32(width);
        header.image_height = to_uint32(height);
        // One run for all channels, or one per channel with its own parameters.
        blocks.clear();
        sizes.clear();
        groups_of_runs.clear();
        for (std::size_t step = 0; step <= following.size(); ++step) {
            first_dispatch[step] = blocks.size();
            const auto settings =
                step == 0 ? parameters
                          : std::span<const std::vector<std::byte>>(following[step - 1].parameters);
            const std::size_t channels_per_run = settings.size() == 1 ? channels : 1;
            for (std::size_t block = 0; block < settings.size(); ++block) {
                const std::vector<std::byte>& own = settings[block];
                for (std::size_t pass = 0; pass < kernel.passes; ++pass) {
                    if (!variants.empty()) {
                        first_dispatch[pass] = blocks.size();
                    }
                    const auto local = compiled[variants.empty() ? step : pass].local_size();
                    const std::size_t planes = !variants.empty() && variants[pass].planes != 0
                                                   ? variants[pass].planes
                                                   : channels_per_run;
                    // Passes before the last cover the padded tile, the last one the core.
                    const bool last = pass + 1 == kernel.passes;
                    const std::size_t width_groups =
                        ceil_divide(last ? tile.core.width : tile.padded.width, local[0]);
                    const std::size_t height_groups =
                        ceil_divide(last ? tile.core.height : tile.padded.height, local[1]);
                    header.pass = to_uint32(pass);
                    // Runs whose groups would exceed the device's limits are split.
                    for (std::size_t z = 0; z < planes; z += group_limit[2]) {
                        for (std::size_t y = 0; y < height_groups; y += group_limit[1]) {
                            for (std::size_t x = 0; x < width_groups; x += group_limit[0]) {
                                header.dispatch_x = to_uint32(x * local[0]);
                                header.dispatch_y = to_uint32(y * local[1]);
                                header.dispatch_channel = to_uint32(block * channels_per_run + z);
                                auto& bytes = blocks.emplace_back();
                                std::memcpy(bytes.data(), &header, sizeof(TileHeader));
                                std::memcpy(bytes.data() + sizeof(TileHeader), own.data(),
                                            own.size());
                                sizes.push_back(sizeof(TileHeader) + own.size());
                                groups_of_runs.push_back(GpuWorkGroups{
                                    to_uint32(
                                        std::min<std::size_t>(group_limit[0], width_groups - x)),
                                    to_uint32(
                                        std::min<std::size_t>(group_limit[1], height_groups - y)),
                                    to_uint32(std::min<std::size_t>(group_limit[2], planes - z))});
                            }
                        }
                    }
                }
            }
        }
        // The blocks no longer move, so the dispatches can refer to them.
        dispatches.clear();
        for (std::size_t run = 0; run < blocks.size(); ++run) {
            dispatches.push_back(GpuDispatch{
                .parameters = std::span<const std::byte>(blocks[run].data(), sizes[run]),
                .groups = groups_of_runs[run]});
        }
        if (index == 0) {
            trace.sample("dispatch");
        }
        // The barrier at the start of each sequence also covers earlier submissions.
        for (std::size_t i = 0; i < count; ++i) {
            if (i != 0 && !following.empty()) {
                if (context.cancel_requested()) {
                    throw ProcessCancelled();
                }
                // The previous output becomes the input. After the last dispatch binding
                // zero is free for the next upload, even for an even number of steps.
                std::swap(buffers[0], buffers[1]);
            }
            const auto first = first_dispatch[i];
            const auto end = i + 1 == count ? dispatches.size() : first_dispatch[i + 1];
            submit_kernel_sequence(compiled[i], buffers,
                                   std::span(dispatches).subspan(first, end - first));
        }
        times.runs += dispatches.size();
        if (measuring) {
            // Measurements wait for the kernel, so that its time is not counted as copying.
            finish_device_work(device);
        }
        stopwatch.add_to(times.kernel);

        // Cancellation is polled before each tile is copied to the device. (A buffer is destroyed
        // only once the kernel that uses it has finished.)
        if (!resident && index + 1 < plan.size()) {
            if (context.cancel_requested()) {
                throw ProcessCancelled();
            }
            if (index == 0) {
                trace.sample("upload next tile");
            }
            write_tile(plan.tile(index + 1));
            stopwatch.add_to(times.write);
        }

        if (index == 0) {
            trace.sample("readback");
        }
        read_buffer(*buffers[1], 0, channels * core_pixels,
                    [&](std::size_t first, std::span<const float> part) {
                        scatter_tile_part(part, first, tile.core, output);
                    });
        stopwatch.add_to(times.read);
        if (trace.enabled() && (index == 0 || index + 1 == plan.size())) {
            trace.sample("completed tile=" + std::to_string(index + 1));
        }
        ++times.tiles;
        context.report_progress(static_cast<double>(index + 1) / static_cast<double>(plan.size()));
    }
    return output;
}

} // namespace

Image run_tile_kernel(const Image& input, const TileKernel& kernel,
                      std::span<const std::vector<std::byte>> parameters,
                      const ExecutionContext& context, const TileRunOptions& options) {
    return run_tiles(input, kernel, parameters, context, options, {});
}

Image run_tile_chain(const Image& input, std::span<const TileOperation> operations,
                     const ExecutionContext& context) {
    if (operations.empty()) {
        throw std::invalid_argument("run_tile_chain: missing operation");
    }
    for (const auto& step : operations) {
        const auto& kernel = step.kernel;
        if (kernel.margin != 0 || kernel.passes != 1 || kernel.scratch_planes != 0 ||
            !kernel.constants.empty() || !kernel.variants.empty()) {
            throw std::invalid_argument("run_tile_chain: incompatible kernel");
        }
    }
    return run_tiles(input, operations.front().kernel, operations.front().parameters, context, {},
                     operations.subspan(1));
}

} // namespace starbench::detail
