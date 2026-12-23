// SPDX-License-Identifier: GPL-3.0-or-later

// Running a GPU kernel over an image tile by tile: the loop that every GPU implementation of a
// process uses.
//
// Main memory stays authoritative. For each tile of a plan (tiling/tile_plan.h), the padded
// rectangle of the input image is copied to the device, a tile kernel computes the core, and the
// core is copied back into the result image. Tiles are copied bit-exactly, on several threads,
// straight between the image and the memory the device copies from and into
// (gather_tile_part, scatter_tile_part), without a host buffer of their own.
//
// The tile kernel convention, on top of the kernel rules of starbench/gpu.h:
//
// - Binding 0 is the input: the padded rectangle of all channels of the tile, planar as
//   gather_tile writes it (channel after channel, each row by row from the top, each row from left
//   to right), tile_width x tile_height samples per channel. Binding 1 is the output: the core of
//   all channels, planar in the same way, core_width x core_height samples per channel. Each is an
//   array of float or, for kernels that decide on the bits of samples, of uint. The buffers may be
//   longer than the tile; the kernel uses the sizes of the header, not length().
// - The push constant block starts with STARBENCH_TILE_HEADER, which the prelude
//   (gpu/tile_header.glsl, inserted after the #version line by tile_kernel_source) defines and
//   which TileHeader below mirrors: the size of the padded tile, its position in the image, the
//   position and size of the core in it, the size of the image, and the origin of the run. The
//   kernel's own parameters follow, at most max_tile_parameter_size bytes.
// - The local group size has z = 1 and at most 128 invocations, the least every device allows.
//   The invocation with global id (i, j, k) computes the core pixel (dispatch_x + i,
//   dispatch_y + j) of channel dispatch_channel + k, if that pixel lies inside the core
//   (core_width x core_height); the others do nothing. The pixel's position in the padded tile is
//   (core_x + x, core_y + y), in the image (tile_x + core_x + x, tile_y + core_y + y).
// - A kernel may run in several passes over each tile (TileKernel::passes), for computations in
//   stages such as a separable filter: the header's pass says which, from 0. Every pass but the
//   last covers the padded tile rather than the core: its invocation (i, j, k) stands for the
//   padded tile's pixel (dispatch_x + i, dispatch_y + j) of channel dispatch_channel + k, if that
//   pixel lies inside the padded tile (tile_width x tile_height). The last pass covers the core as
//   above. A pass starts when the one before has finished, and sees all of its writes.
// - Binding 2 and on are optional, in this order: the scratch buffer, if the kernel asks for
//   scratch planes (TileKernel::scratch_planes), which holds scratch_planes x tile_channels planes
//   of the padded tile's size, plane (p, c) at sample (p * tile_channels + c) * tile_width *
//   tile_height, for the passes to hand results to each other (its contents are undefined at the
//   start of each tile); then the constant buffer, if the kernel has constants
//   (TileKernel::constants), which holds them as 32-bit words from sample 0 for every tile. A
//   kernel declares exactly the buffers it asks for.
// - The prelude also defines the 64-bit floating-point arithmetic (gpu/float64_bits.glsl, then
//   gpu/float64.glsl or gpu/float64_native.glsl) in 32-bit integers (the emulation) or in the
//   device's own 64-bit floating point (the native way), as gpu/float64_way.h chooses per device
//   from what the kernel declares (float64_arithmetic). After it come the value, the weight and the
//   mix of the limit by tone of process/tone_range.glsl, which a pointwise kernel can use to limit
//   itself to a range of values (the Range of Curves).
// - A kernel that needs neighbours declares a margin: the padded rectangle then holds every pixel
//   of the image within the margin of the core. At the edges of the image the padded rectangle is
//   clipped to the image, and the kernel decides what lies beyond the edge (for example by
//   clamping image coordinates to 0..image_width - 1), from the header's image position and size.
//
// A kernel runs once per tile with the same parameters for all channels, or once per channel of
// each tile with parameters for that channel. A run whose work groups would exceed the device's
// limit in a dimension is split into several runs with different dispatch origins. Results do not
// depend on the tiling, as long as the kernel computes each output sample from the input and its
// parameters alone.

#pragma once

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace starbench::detail {

/// The start of a tile kernel's parameter block; mirrors STARBENCH_TILE_HEADER of
/// gpu/tile_header.glsl, member for member.
struct TileHeader {
    std::uint32_t tile_width = 0;
    std::uint32_t tile_height = 0;
    std::uint32_t tile_channels = 0;
    std::uint32_t tile_x = 0;
    std::uint32_t tile_y = 0;
    std::uint32_t core_x = 0;
    std::uint32_t core_y = 0;
    std::uint32_t core_width = 0;
    std::uint32_t core_height = 0;
    std::uint32_t image_width = 0;
    std::uint32_t image_height = 0;
    std::uint32_t dispatch_x = 0;
    std::uint32_t dispatch_y = 0;
    std::uint32_t dispatch_channel = 0;
    std::uint32_t pass = 0;
};
static_assert(sizeof(TileHeader) == 15 * sizeof(std::uint32_t));

/// Most bytes of a tile kernel's own parameters: what the smallest push constant block every
/// device allows (128 bytes) leaves after the header.
inline constexpr std::size_t max_tile_parameter_size = 128 - sizeof(TileHeader);

/// A separately compiled pass sharing the tile buffers and parameter layout with the others.
struct TilePass {
    std::string_view defines;
    /// Number of planes to dispatch in z, or zero for the image's channel count.
    std::size_t planes = 0;
};

/// A tile kernel of a process.
struct TileKernel {
    /// Name for messages, such as "midtone_transfer".
    std::string_view name;
    /// The GLSL source as it is written, without the prelude.
    std::string_view source;
    /// Pixels of input the kernel needs on every side of a pixel it computes.
    std::size_t margin = 0;
    /// Runs of the kernel per tile and parameter block, one after the other (see the convention
    /// above); at least 1.
    std::size_t passes = 1;
    /// Planes of the padded tile's size per channel in the scratch buffer; 0 for none.
    std::size_t scratch_planes = 0;
    /// Words of the constant buffer, the same for every tile; empty for none. They must stay
    /// valid during the run.
    std::span<const std::uint32_t> constants{};
    /// If given, one variant per pass, with one parameter block for all channels.
    std::span<const TilePass> variants{};
};

/// A pointwise reference step with no neighbourhood, scratch planes or external inputs.
/// The kernel reads only binding 0 and writes all samples of binding 1.
struct TileOperation {
    TileKernel kernel;
    std::vector<std::vector<std::byte>> parameters;
};

/// Opt-in for adjustment layers that depend only on samples and parameters, have no
/// reports or measurements and can run in a single pass without inspecting the input.
/// A composite does not need the unit range check of a standalone process.
class PointwiseAdjustment : public Process {
  public:
    using Process::Process;

    [[nodiscard]] std::optional<TileOperation> prepare(const ImageSize& size,
                                                       const ParameterSet& parameters) const {
        if (check_for(parameters, size) || check_available()) {
            return std::nullopt;
        }
        return operation(size.channels, parameters);
    }

  private:
    [[nodiscard]] virtual std::optional<TileOperation>
    operation(std::size_t channels, const ParameterSet& parameters) const = 0;
};

/// The source of a tile kernel as it is compiled: the prelude (gpu/tile_header.glsl,
/// gpu/float64_bits.glsl, the 64-bit arithmetic of the way, and process/tone_range.glsl)
/// inserted after the #version line, followed by a #line directive, so that compiler messages
/// give the line numbers of the kernel's own file. The arithmetic of the way is gpu/float64.glsl
/// for the emulation, gpu/float64_native.glsl for the native ways, after a line that defines
/// F64_DIVISION as 0 for native_without_division and 1 otherwise. A source of a native way must
/// be compiled with KernelCompilation::exact_float_controls (create_tile_kernel does so). Throws
/// std::invalid_argument if the source has no #version line.
[[nodiscard]] std::string tile_kernel_source(std::string_view source,
                                             Float64Way way = Float64Way::emulation);

/// A kernel's requirements for the native prelude.
struct Float64Declaration {
    std::string_view kernel;
    Float64Arithmetic arithmetic;
};

/// Kernels eligible for the native prelude, in alphabetical order by file name without extension.
/// Division includes f64_div and f64_div_by_three, also through process/tone_range.glsl.
/// Unlisted kernels take the emulation, including curves_fast for its tone range.
[[nodiscard]] std::span<const Float64Declaration> float64_declarations() noexcept;

/// The declaration of the kernel of that name; Float64Arithmetic::none for a kernel without one.
[[nodiscard]] Float64Arithmetic float64_arithmetic(std::string_view kernel) noexcept;

/// Compiles a kernel with the prelude for the device: in the way float64_way chooses for its
/// declaration (float64_arithmetic of name), with the float controls of a native way. defines,
/// if not empty, are lines inserted after the #version line, before the prelude. Throws as
/// GpuDevice::create_kernel and tile_kernel_source.
[[nodiscard]] GpuKernel create_tile_kernel(GpuDevice& device, std::string_view name,
                                           std::string_view source, std::string_view defines = {},
                                           const GpuMemoryTrace* trace = nullptr);

/// A double as the kernels take it for the 64-bit arithmetic of the prelude: its bits as two
/// 32-bit words, low word first, which the kernel reads as uvec2(low, high).
struct Float64Words {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};
static_assert(sizeof(Float64Words) == 2 * sizeof(std::uint32_t));

[[nodiscard]] inline Float64Words float64_words(double value) noexcept {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    return Float64Words{.low = static_cast<std::uint32_t>(bits),
                        .high = static_cast<std::uint32_t>(bits >> 32U)};
}

/// The bytes of a kernel's own parameters, for run_tile_kernel.
template <typename Parameters>
    requires std::is_trivially_copyable_v<Parameters>
[[nodiscard]] std::vector<std::byte> tile_parameters(const Parameters& parameters) {
    std::vector<std::byte> bytes(sizeof(Parameters));
    std::memcpy(bytes.data(), &parameters, sizeof(Parameters));
    return bytes;
}

/// The most pixels per tile (counted per channel, margins included) for an image with the given
/// number of channels on a device: the largest for which the input buffer and the scratch buffer
/// (scratch_planes planes per channel) fit the device's largest buffer and the buffers of a run
/// (input, output and scratch) stay within memory_allowance bytes, at most preferred_tile_pixels.
/// A requested limit above 0 replaces preferred_tile_pixels but is still reduced to what the
/// device allows. Never 0.
[[nodiscard]] std::size_t tile_pixel_limit(const GpuDeviceInfo& device,
                                           std::uint64_t memory_allowance, std::size_t channels,
                                           std::size_t requested, std::size_t scratch_planes = 0);

/// The device memory of a run of the tile loop (reserve_tile_memory).
struct TileMemory {
    /// What was reserved for the run, or drawn from the reservation of the run it is part of.
    GpuMemoryReservation reservation;
    /// The most pixels per tile within it (tile_pixel_limit), at least what a tile with a
    /// one-pixel core needs.
    std::size_t limit = 0;
};

/// Reserves the device memory for running a kernel of that name, margin, scratch planes and
/// constants over an image of width x height pixels and channels channels on
/// context.gpu.device (reserve_gpu_memory in gpu_common.h): at least what a tile with a one-pixel
/// core needs, at most what the tiles of tile_pixel_limit without a memory limit need. Waits
/// while other runs of this program hold the memory. run_tile_kernel calls it; a process that
/// sizes its work by the tiles calls it first and runs run_tile_kernel within the reservation
/// (within in gpu_common.h, with the limit as GpuExecution::max_tile_pixels). Throws GpuError
/// where the tile limit cannot hold a one-pixel core with the margins (the message says so; a
/// GpuMemoryError where the device's memory is what limits it), and ProcessCancelled.
[[nodiscard]] TileMemory reserve_tile_memory(const ExecutionContext& context, std::size_t width,
                                             std::size_t height, std::size_t channels,
                                             const TileKernel& kernel);

/// The tile size chosen when the context does not request one, in pixels per channel; how it was
/// chosen is described in tiled_kernel.cpp.
inline constexpr std::size_t preferred_tile_pixels = std::size_t{1} << 24U;

/// Durations of the steps of run_tile_kernel in seconds, summed over all tiles.
struct TileRunTimes {
    double buffers = 0.0; ///< creating the kernel, the device buffers and the result
    double write = 0.0;   ///< copying padded rectangles of the image to the device
    double kernel = 0.0;  ///< kernel runs
    double read = 0.0;    ///< copying results from the device into the result
    std::size_t tiles = 0;
    std::size_t runs = 0;
};

/// A single-pass kernel may take its whole input and constants from an earlier device pass.
/// The caller holds the reservation for both buffers and at least one pixel of output. The tile
/// header describes the whole image as the padded rectangle and the output tile as the core.
struct ResidentTileInput {
    GpuBuffer& image;
    GpuBuffer& constants;
    const GpuMemoryReservation& reservation;
};

/// Optional settings of run_tile_kernel.
struct TileRunOptions {
    /// Most work groups per dimension of one kernel run, at most the device's limit; 0 uses the
    /// device's limit. Tests lower it to exercise runs split by their dispatch origin.
    std::uint32_t max_work_groups = 0;
    /// Receives the durations of the steps, if not null. The run then waits for the kernel of
    /// each tile before it copies the next one, so that the kernel's time is told apart from the
    /// copies'; the result is the same.
    TileRunTimes* times = nullptr;
    /// A fixed process name for memory diagnostics. Empty leaves tracing off.
    std::string_view trace_label = {};
    /// Already on the device. Requires a single pass without margins, scratch or host constants.
    const ResidentTileInput* resident = nullptr;
};

/// For measurements of whole processes (tests/engine_benchmark.cpp): while sink is not null,
/// every run_tile_kernel without TileRunOptions::times adds its durations to *sink, as with
/// TileRunOptions::times. Not for use while runs take place on several threads.
void measure_tile_runs(TileRunTimes* sink) noexcept;

/// Runs a tile kernel over an image on the device context.gpu.device, which must not be null,
/// and returns the result: an image of the input's size and channels, with its metadata.
///
/// parameters holds the kernel's own parameters: one block for all channels, or one block per
/// channel. Each block has at most max_tile_parameter_size bytes, and the kernel's push constant
/// block must be exactly the header and a block long. The tiles are planned with the margin of
/// the kernel and tile_pixel_limit(device, channels, context.gpu.max_tile_pixels,
/// kernel.scratch_planes). For each tile, the passes of each parameter block run one after the
/// other.
///
/// The memory of the run is reserved first (reserve_tile_memory), which may wait while other
/// runs of this program hold it. Progress is reported after each tile; cancellation is polled
/// before each tile is copied to the device and throws ProcessCancelled. The device buffers are
/// created once and reused for every tile. Each tile takes one submission per compiled variant
/// (one by default). The next tile is copied towards the device while it computes.
///
/// The kernel is compiled with create_tile_kernel, so an exact kernel computes its doubles in the
/// way the device allows.
///
/// Throws GpuError if the device fails or the tile limit cannot hold a one-pixel core with the
/// kernel's margins (the message says so; a GpuMemoryError where the device's memory allowance
/// is what limits it), std::invalid_argument for a kernel that breaks the
/// tile kernel convention or parameter blocks of the wrong number or size, and what the copying
/// throws (std::bad_alloc).
[[nodiscard]] Image run_tile_kernel(const Image& input, const TileKernel& kernel,
                                    std::span<const std::vector<std::byte>> parameters,
                                    const ExecutionContext& context,
                                    const TileRunOptions& options = {});

/// Consecutive pointwise operations on one pair of buffers, with a single upload and
/// readback per tile. The original image remains untouched on failure or cancellation.
[[nodiscard]] Image run_tile_chain(const Image& input, std::span<const TileOperation> operations,
                                   const ExecutionContext& context);

} // namespace starbench::detail
