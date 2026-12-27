// SPDX-License-Identifier: GPL-3.0-or-later

// Running tile kernels over images (gpu/tiled_kernel.h), and the kernels the engine ships. The
// tests with a device run on every usable device with validation (see test_support.h).
//
// Margins are tested with a kernel written here: the sum over a square of radius r around each
// pixel, with image coordinates clamped to the image, compared with the same sum on the CPU. The
// samples are small whole numbers, so every float sum is exact and the results must be
// bit-identical, whatever the tiling.

#include "test_support.h"

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "gpu/tiled_kernel.h"
#include "kernels/kernel_list.h"
#include "tiling/tile_plan.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::GpuDeviceInfo;
using starbench::GpuError;
using starbench::Image;
using starbench::detail::run_tile_kernel;
using starbench::detail::tile_parameters;
using starbench::detail::TileKernel;
using starbench::detail::TileRunOptions;
using starbench::detail::TileRunTimes;
using starbench::test::identical;
using starbench::test::on_each_device;

namespace {

/// The sum over the square of the given radius around each pixel, the image coordinates of the
/// neighbours clamped to the image, times a factor per run.
constexpr std::string_view box_sum_source = R"(#version 450
layout(local_size_x = 8, local_size_y = 4) in;
layout(std430, set = 0, binding = 0) readonly buffer Input { float tile[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Output { float core[]; };
layout(push_constant) uniform Parameters { STARBENCH_TILE_HEADER int radius; float factor; } p;

void main() {
    uint x = p.dispatch_x + gl_GlobalInvocationID.x;
    uint y = p.dispatch_y + gl_GlobalInvocationID.y;
    uint c = p.dispatch_channel + gl_GlobalInvocationID.z;
    if (x >= p.core_width || y >= p.core_height) {
        return;
    }
    int image_x = int(p.tile_x + p.core_x + x);
    int image_y = int(p.tile_y + p.core_y + y);
    float sum = 0.0;
    for (int dy = -p.radius; dy <= p.radius; ++dy) {
        for (int dx = -p.radius; dx <= p.radius; ++dx) {
            uint tile_x = uint(clamp(image_x + dx, 0, int(p.image_width) - 1)) - p.tile_x;
            uint tile_y = uint(clamp(image_y + dy, 0, int(p.image_height) - 1)) - p.tile_y;
            sum += tile[(c * p.tile_height + tile_y) * p.tile_width + tile_x];
        }
    }
    core[(c * p.core_height + y) * p.core_width + x] = sum * p.factor;
}
)";

struct BoxSumParameters {
    std::int32_t radius;
    float factor;
};

/// An image of whole numbers 0 to 15 that differ from pixel to pixel and channel to channel.
Image whole_numbers(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = static_cast<float>((x * 7 + y * 13 + c * 5 + x * y) % 16);
            }
        }
    }
    image.metadata().keywords = {{"OBJECT", std::string("box"), ""}};
    return image;
}

/// The box sum on the CPU; factors has one entry per channel.
Image box_sum(const Image& image, int radius, const std::vector<float>& factors) {
    Image result(image.width(), image.height(), image.channels());
    result.metadata() = image.metadata();
    const auto clamp = [](long value, std::size_t size) {
        return static_cast<std::size_t>(std::clamp<long>(value, 0, static_cast<long>(size) - 1));
    };
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                float sum = 0.0F;
                for (int dy = -radius; dy <= radius; ++dy) {
                    for (int dx = -radius; dx <= radius; ++dx) {
                        sum += image.at(clamp(static_cast<long>(x) + dx, image.width()),
                                        clamp(static_cast<long>(y) + dy, image.height()), c);
                    }
                }
                result.at(x, y, c) = sum * factors[c];
            }
        }
    }
    return result;
}

/// Runs the box sum on the device with one parameter block for all channels (factor 1) or one per
/// channel (factor 2^c).
Image box_sum_on_device(GpuDevice& device, const Image& image, int radius, bool per_channel,
                        std::size_t max_tile_pixels, const TileRunOptions& options = {}) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    std::vector<std::vector<std::byte>> blocks;
    if (per_channel) {
        for (std::size_t c = 0; c < image.channels(); ++c) {
            blocks.push_back(
                tile_parameters(BoxSumParameters{radius, static_cast<float>(std::size_t{1} << c)}));
        }
    } else {
        blocks.push_back(tile_parameters(BoxSumParameters{radius, 1.0F}));
    }
    const TileKernel kernel{
        .name = "box_sum", .source = box_sum_source, .margin = static_cast<std::size_t>(radius)};
    return run_tile_kernel(image, kernel, blocks, context, options);
}

std::vector<float> factors(std::size_t channels, bool per_channel) {
    std::vector<float> result;
    for (std::size_t c = 0; c < channels; ++c) {
        result.push_back(per_channel ? static_cast<float>(std::size_t{1} << c) : 1.0F);
    }
    return result;
}

} // namespace

TEST_CASE("the tile limit follows the device's buffers and memory allowance", "[gpu][tiles]") {
    GpuDeviceInfo device;
    device.max_buffer_size = std::uint64_t{128} << 20U; // as lavapipe
    const std::uint64_t allowance = std::uint64_t{32} << 30U;
    using starbench::detail::preferred_tile_pixels;
    using starbench::detail::tile_pixel_limit;
    // One buffer of three channels must fit 128 MiB.
    CHECK(tile_pixel_limit(device, allowance, 3, 0) ==
          std::min<std::size_t>(preferred_tile_pixels, (std::size_t{128} << 20U) / 12));
    CHECK(tile_pixel_limit(device, allowance, 3, 1000) == 1000);
    CHECK(tile_pixel_limit(device, allowance, 3, std::numeric_limits<std::size_t>::max()) ==
          (std::size_t{128} << 20U) / 12);
    CHECK(tile_pixel_limit(device, allowance, 1, std::numeric_limits<std::size_t>::max()) ==
          (std::size_t{128} << 20U) / 4);
    // Two buffers within a small allowance, and two scratch planes more.
    device.max_buffer_size = std::uint64_t{4} << 30U;
    const std::uint64_t small = std::uint64_t{64} << 20U;
    CHECK(tile_pixel_limit(device, small, 1, std::numeric_limits<std::size_t>::max()) ==
          (std::size_t{64} << 20U) / 8);
    CHECK(tile_pixel_limit(device, small, 1, std::numeric_limits<std::size_t>::max(), 2) ==
          (std::size_t{64} << 20U) / 16);
    // Never 0.
    CHECK(tile_pixel_limit(device, 0, 1, 0) == 1);
}

TEST_CASE("a process may take what is free on the device less a reserve, or half of its memory",
          "[gpu][tiles]") {
    using starbench::detail::gpu_memory_allowance;
    using starbench::detail::gpu_memory_allowance_text;
    using starbench::detail::gpu_memory_reserve;
    const std::uint64_t mib = std::uint64_t{1} << 20U;
    const std::uint64_t gib = std::uint64_t{1} << 30U;
    // The reserve: 10 % of the device's memory, at least 512 MiB.
    CHECK(gpu_memory_reserve(20 * gib) == 2 * gib);
    CHECK(gpu_memory_reserve(4 * gib) == 512 * mib);
    CHECK(gpu_memory_reserve(0) == 512 * mib);
    // A card of 20 GiB with 6.3 GiB free: 4.3 GiB.
    const std::uint64_t free = 6 * gib + 300 * mib;
    const auto reported = gpu_memory_allowance(20 * gib, free);
    CHECK(reported.bytes == free - 2 * gib);
    CHECK(reported.device_memory == 20 * gib);
    CHECK(reported.free == free);
    CHECK(gpu_memory_allowance_text(reported) ==
          "had 6.3 GiB of memory free, of which a process may take 4.3 GiB");
    // Less free than the reserve: nothing.
    CHECK(gpu_memory_allowance(20 * gib, gib).bytes == 0);
    CHECK(gpu_memory_allowance(4 * gib, 512 * mib).bytes == 0);
    CHECK(gpu_memory_allowance(4 * gib, 600 * mib).bytes == 88 * mib);
    // Without a report of what is free: half of the device's memory.
    const auto unreported = gpu_memory_allowance(20 * gib, std::nullopt);
    CHECK(unreported.bytes == 10 * gib);
    CHECK_FALSE(unreported.free.has_value());
    CHECK(gpu_memory_allowance_text(unreported) ==
          "has 20.0 GiB of memory and does not report how much is free, so a process may take "
          "half of it, 10.0 GiB");
}

TEST_CASE("a device's memory allowance is asked from its driver or fixed for tests",
          "[gpu][tiles]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::gpu_memory_allowance;
    on_each_device([](GpuDevice& device) {
        const std::uint64_t memory = device.info().device_local_memory;
        const auto asked = gpu_memory_allowance(device);
        CHECK(asked.device_memory == memory);
        // The rule applied to what the driver reported, or half without a report.
        CHECK(asked.bytes == gpu_memory_allowance(memory, asked.free).bytes);
        if (!asked.free) {
            CHECK(asked.bytes == memory / 2);
        }
        const auto fixed = gpu_memory_allowance(memory, std::uint64_t{3} << 30U);
        fix_gpu_memory_allowance(device, fixed);
        CHECK(gpu_memory_allowance(device).bytes == fixed.bytes);
        CHECK(gpu_memory_allowance(device).free == fixed.free);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(gpu_memory_allowance(device).device_memory == memory);
    });
}

TEST_CASE("the prelude of tile kernels follows the #version line", "[gpu][tiles]") {
    const std::string source = starbench::detail::tile_kernel_source(
        "// comment\n  #version 450\nlayout(local_size_x = 1) in;\nvoid main() {}\n");
    CHECK(source.starts_with("// comment\n  #version 450\n"));
    CHECK_THAT(source, ContainsSubstring("#define STARBENCH_TILE_HEADER"));
    CHECK_THAT(source, ContainsSubstring("\n#line 3\nlayout(local_size_x = 1) in;\n"));
    CHECK_THROWS_AS(starbench::detail::tile_kernel_source("void main() {}\n"),
                    std::invalid_argument);
}

TEST_CASE("every kernel the engine ships compiles on every device", "[gpu][tiles]") {
    REQUIRE_FALSE(starbench::kernels::shipped.empty());
    // Kernels that work on whole planes rather than on tiles: those in 64-bit floating point take
    // the prelude for its 64-bit arithmetic and need GpuDeviceInfo::float64 (so does the
    // rejection and combination of integration, which works on stacks of frames); the resampling
    // of frames and the medians of discs take the prelude in either way; the median works on the
    // bits of the samples; the self-test of the 64-bit arithmetic on pairs.
    const auto needs_float64 = [](std::string_view name) {
        return name == "dynamic_range_compression" || name == "dynamic_range_compression_image" ||
               name == "integration";
    };
    const auto whole_planes = [&needs_float64](std::string_view name) {
        return needs_float64(name) || name == "resampling" || name == "disc_median" ||
               name == "small_disc_median" || name == "median" || name == "float64_check";
    };
    on_each_device([&](GpuDevice& device) {
        // Each kernel in the way the device chooses for it and with the emulation forced, which
        // is another kernel where the device chose the native way.
        std::set<std::pair<std::string_view, starbench::detail::Float64Way>> compiled_kernels;
        for (const bool forced : {false, true}) {
            starbench::detail::force_float64_emulation(device, forced);
            for (const auto& kernel : starbench::kernels::shipped) {
                INFO(kernel.name << (forced ? ", emulation forced" : ""));
                CHECK(kernel.source.starts_with("// SPDX-License-Identifier: GPL-3.0-or-later\n"));
                // Tile kernels in native 64-bit floating point need it too; the self-test is
                // compiled by float64_way alone.
                if (((needs_float64(kernel.name) || kernel.name == "arcsinh_stretch" ||
                      kernel.name == "star_stretch") &&
                     !device.info().float64) ||
                    kernel.name == "float64_check") {
                    continue;
                }
                // The medians of discs ask for larger groups than every device allows.
                if (kernel.name == "disc_median" && (device.info().max_group_invocations < 256 ||
                                                     device.info().max_shared_memory < 30 * 1024)) {
                    continue;
                }
                const starbench::GpuKernel compiled =
                    starbench::detail::create_tile_kernel(device, kernel.name, kernel.source);
                compiled_kernels.emplace(
                    kernel.name, starbench::detail::float64_way(
                                     device, starbench::detail::float64_arithmetic(kernel.name)));
                CHECK(compiled.local_size()[2] == 1);
                const auto local = compiled.local_size();
                // What every device allows; the medians of discs ask the device for more.
                CHECK(local[0] * local[1] <= (kernel.name == "disc_median" ? 256U : 128U));
                // Equalisation prepares the whole grid before tiling. Check its five distinct
                // interfaces explicitly, including the sizes of their push constants.
                if (kernel.name == "equalisation_blocks" || kernel.name == "equalisation_nodes") {
                    CHECK(compiled.buffer_count() ==
                          (kernel.name == "equalisation_blocks" ? 2 : 3));
                    CHECK(compiled.parameter_size() == 8 * sizeof(std::uint32_t));
                    continue;
                }
                if (kernel.name == "equalisation_places" || kernel.name == "equalisation_sums" ||
                    kernel.name == "equalisation_tables") {
                    CHECK(compiled.buffer_count() ==
                          (kernel.name == "equalisation_places" ? 1 : 2));
                    CHECK(compiled.parameter_size() == 4 * sizeof(std::uint32_t));
                    continue;
                }
                if (whole_planes(kernel.name)) {
                    continue;
                }
                // Input and output, and possibly a scratch buffer and a constant buffer.
                CHECK(compiled.buffer_count() >= 2);
                CHECK(compiled.buffer_count() <= 4);
                CHECK(compiled.parameter_size() >= sizeof(starbench::detail::TileHeader));
            }
        }
        starbench::detail::force_float64_emulation(device, false);
        CHECK(device.compiled_kernel_count() == compiled_kernels.size());
    });
}

TEST_CASE("every variant of the kernels compiled for their settings compiles on every device",
          "[gpu][tiles]") {
    // The test above compiles these kernels without the lines that the processes put before
    // them. Here is each operation, and each setting that changes the source of one.
    struct Variant {
        std::string_view kernel;
        std::string defines;
    };
    const auto lines = [](std::initializer_list<std::pair<const char*, int>> values) {
        std::string result;
        for (const auto& [name, value] : values) {
            result += std::string("#define ") + name + " " + std::to_string(value) + "\n";
        }
        return result;
    };
    std::vector<Variant> variants;
    for (int operation = 0; operation <= 12; ++operation) {
        // Only the final steps, 10 and 11, depend on the rules: deringing, star protection, both.
        const bool takes_rules = operation == 10 || operation == 11;
        for (int rules = takes_rules ? 1 : 3; rules <= 3; ++rules) {
            variants.push_back(
                {"unsharp_mask",
                 lines({{"UNSHARP_OPERATION", operation}, {"UNSHARP_RULES", rules}})});
        }
    }
    for (int bits = 0; bits < 16; ++bits) {
        const int falloff = bits >> 2 & 1;
        const int mixes = bits >> 3 & 1;
        // A shadow falloff always mixes.
        if (falloff <= mixes) {
            variants.push_back({"star_stretch", lines({{"STAR_COLOUR", bits & 1},
                                                       {"STAR_HARDNESS", bits >> 1 & 1},
                                                       {"STAR_FALLOFF", falloff},
                                                       {"STAR_MIXES", mixes}})});
        }
    }
    for (int bits = 0; bits < 32; ++bits) {
        const int falloff = bits >> 3 & 1;
        const int mixes = bits >> 4 & 1;
        if (falloff <= mixes) {
            variants.push_back({"arcsinh_stretch", lines({{"ARCSINH_COLOUR", bits & 1},
                                                          {"ARCSINH_WEIGHTED", bits >> 1 & 1},
                                                          {"ARCSINH_WHITENING", bits >> 2 & 1},
                                                          {"ARCSINH_FALLOFF", falloff},
                                                          {"ARCSINH_MIXES", mixes}})});
        }
    }
    for (int operation = 0; operation <= 12; ++operation) {
        // Mode, lightness mask, preserved hue and power, each value of each at least once.
        for (const auto& [mode, mask, hue, power] :
             {std::array{0, 0, 0, 1}, std::array{0, 1, 0, 0}, std::array{0, 2, 1, 1},
              std::array{1, 1, 0, 1}, std::array{2, 0, 0, 0}}) {
            variants.push_back({"dynamic_range_compression_image",
                                lines({{"DRC_OPERATION", operation},
                                       {"DRC_MODE", mode},
                                       {"DRC_LIGHTNESS_MASK", mask},
                                       {"DRC_PRESERVE_HUE", hue},
                                       {"DRC_POWER", power}})});
        }
    }
    on_each_device([&](GpuDevice& device) {
        for (const bool forced : {false, true}) {
            starbench::detail::force_float64_emulation(device, forced);
            for (const auto& [name, defines] : variants) {
                // The others compute with doubles of their own and have no emulation.
                const bool emulated = name == "unsharp_mask";
                if (!emulated && (forced || !device.info().float64)) {
                    continue;
                }
                INFO(name << (forced ? ", emulation forced" : "") << "\n" << defines);
                const auto shipped = std::find_if(
                    starbench::kernels::shipped.begin(), starbench::kernels::shipped.end(),
                    [&](const auto& kernel) { return kernel.name == name; });
                REQUIRE(shipped != starbench::kernels::shipped.end());
                const starbench::GpuKernel compiled = starbench::detail::create_tile_kernel(
                    device, name, shipped->source, defines);
                CHECK(compiled.buffer_count() >= 2);
                CHECK(compiled.parameter_size() > 0);
            }
        }
        starbench::detail::force_float64_emulation(device, false);
    });
}

TEST_CASE("compiler messages of tile kernels give the lines of the kernel's file", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const std::string source = "// first line\n"
                                   "#version 450\n"
                                   "layout(local_size_x = 8) in;\n"
                                   "void main() {\n"
                                   "    undeclared_name = 1.0;\n"
                                   "}\n";
        CHECK_THROWS_MATCHES(
            device.create_kernel("broken", starbench::detail::tile_kernel_source(source)), GpuError,
            Catch::Matchers::MessageMatches(
                ContainsSubstring("line 5: 'undeclared_name' : undeclared")));
    });
}

TEST_CASE("a kernel with margins gives the same result for every tiling", "[gpu][tiles]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        std::size_t channels;
        int radius;
    };
    // Odd sizes; margins larger than some tiles' cores and, in the last case, than the image.
    const std::vector<Case> cases{{37, 23, 1, 2}, {29, 17, 3, 1}, {41, 9, 3, 3}, {5, 4, 1, 6}};
    on_each_device([&](GpuDevice& device) {
        for (const Case& test : cases) {
            CAPTURE(test.width, test.height, test.channels, test.radius);
            const Image image = whole_numbers(test.width, test.height, test.channels);
            const auto margin = static_cast<std::size_t>(test.radius);
            const std::size_t pixels = test.width * test.height;
            const auto smallest = static_cast<std::size_t>(
                starbench::detail::smallest_tile_limit(test.width, test.height, margin));
            // One tile, strips, grids and the smallest tiles, which have one-pixel cores and put
            // seams and image corners everywhere.
            const std::vector<std::size_t> limits{0,
                                                  pixels,
                                                  test.width * (2 * margin + 3),
                                                  (2 * margin + 4) * (2 * margin + 5),
                                                  (2 * margin + 2) * (2 * margin + 7),
                                                  smallest + 1,
                                                  smallest};
            for (const bool per_channel : {false, true}) {
                CAPTURE(per_channel);
                const Image expected =
                    box_sum(image, test.radius, factors(test.channels, per_channel));
                for (const std::size_t limit : limits) {
                    CAPTURE(limit);
                    const starbench::detail::TilePlan plan = starbench::detail::plan_tiles(
                        {test.width, test.height, margin, limit == 0 ? pixels : limit});
                    CAPTURE(plan.columns(), plan.rows());
                    CHECK(
                        identical(box_sum_on_device(device, image, test.radius, per_channel, limit),
                                  expected));
                }
            }
        }
    });
}

TEST_CASE("tiled runs preserve constant words across transfer blocks", "[gpu][tiles]") {
    // Cross both the mapped and staging block boundaries, ending with a short block. The
    // indices and the words are integers even when their bits represent signalling NaNs.
    constexpr std::string_view source = R"(#version 450
layout(local_size_x = 8) in;
layout(std430, set = 0, binding = 0) readonly buffer Input { uint indices[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Output { uint samples[]; };
layout(std430, set = 0, binding = 2) readonly buffer Constants { uint words[]; };
layout(push_constant) uniform Parameters { STARBENCH_TILE_HEADER uint offset; } p;
void main() {
    uint x = p.dispatch_x + gl_GlobalInvocationID.x;
    if (x < p.core_width) {
        samples[x] = words[indices[x] + p.offset];
    }
}
)";
    constexpr std::uint32_t block = 1U << 20U;
    const std::vector<std::uint32_t> indices{0, block - 1, block, 2 * block - 1, 2 * block,
                                             3 * block, 4 * block - 1, 4 * block, 4 * block + 6};
    std::vector<std::uint32_t> words(indices.back() + 1);
    Image input(indices.size(), 1, 1);
    for (std::size_t i = 0; i < indices.size(); ++i) {
        input.samples()[i] = std::bit_cast<float>(indices[i]);
        words[indices[i]] = 0x7F800001U + static_cast<std::uint32_t>(i);
    }
    words[0] = 0x80000000U;
    words.back() = 0xFFC12345U;
    on_each_device([&](GpuDevice& device) {
        ExecutionContext context;
        context.gpu.device = &device;
        context.gpu.max_tile_pixels = 4;
        const TileKernel kernel{.name = "constant_words", .source = source, .constants = words};
        const std::vector<std::vector<std::byte>> blocks{tile_parameters(std::uint32_t{0})};
        const Image output = run_tile_kernel(input, kernel, blocks, context);
        for (std::size_t i = 0; i < indices.size(); ++i) {
            CAPTURE(i);
            CHECK(std::bit_cast<std::uint32_t>(output.samples()[i]) == words[indices[i]]);
        }
    });
}

/// The box sum in two passes: the sums along the rows of the core's columns into the scratch
/// buffer, over the padded tile, then the sums of those along the columns; the radius comes from
/// the constant buffer.
constexpr std::string_view two_pass_box_sum_source = R"(#version 450
layout(local_size_x = 8, local_size_y = 4) in;
layout(std430, set = 0, binding = 0) readonly buffer Input { float tile[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Output { float core[]; };
layout(std430, set = 0, binding = 2) buffer Scratch { float rows[]; };
layout(std430, set = 0, binding = 3) readonly buffer Constants { int constants[]; };
layout(push_constant) uniform Parameters { STARBENCH_TILE_HEADER float factor; } p;

void main() {
    uint x = p.dispatch_x + gl_GlobalInvocationID.x;
    uint y = p.dispatch_y + gl_GlobalInvocationID.y;
    uint c = p.dispatch_channel + gl_GlobalInvocationID.z;
    int radius = constants[0];
    if (p.pass == 0u) {
        if (x < p.core_x || x >= p.core_x + p.core_width || y >= p.tile_height) {
            return;
        }
        int image_x = int(p.tile_x + x);
        float sum = 0.0;
        for (int dx = -radius; dx <= radius; ++dx) {
            uint tile_x = uint(clamp(image_x + dx, 0, int(p.image_width) - 1)) - p.tile_x;
            sum += tile[(c * p.tile_height + y) * p.tile_width + tile_x];
        }
        rows[(c * p.tile_height + y) * p.tile_width + x] = sum;
        return;
    }
    if (x >= p.core_width || y >= p.core_height) {
        return;
    }
    int image_y = int(p.tile_y + p.core_y + y);
    float sum = 0.0;
    for (int dy = -radius; dy <= radius; ++dy) {
        uint tile_y = uint(clamp(image_y + dy, 0, int(p.image_height) - 1)) - p.tile_y;
        sum += rows[(c * p.tile_height + tile_y) * p.tile_width + p.core_x + x];
    }
    core[(c * p.core_height + y) * p.core_width + x] = sum * p.factor;
}
)";

TEST_CASE("a kernel in two passes with scratch planes and constants gives the same result for "
          "every tiling",
          "[gpu][tiles]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        std::size_t channels;
        int radius;
    };
    const std::vector<Case> cases{{37, 23, 1, 2}, {29, 17, 3, 1}, {41, 9, 3, 3}, {5, 4, 1, 6}};
    on_each_device([&](GpuDevice& device) {
        for (const Case& test : cases) {
            CAPTURE(test.width, test.height, test.channels, test.radius);
            const Image image = whole_numbers(test.width, test.height, test.channels);
            const auto margin = static_cast<std::size_t>(test.radius);
            const auto smallest = static_cast<std::size_t>(
                starbench::detail::smallest_tile_limit(test.width, test.height, margin));
            const std::vector<std::uint32_t> constants{static_cast<std::uint32_t>(test.radius)};
            const TileKernel kernel{.name = "two_pass_box_sum",
                                    .source = two_pass_box_sum_source,
                                    .margin = margin,
                                    .passes = 2,
                                    .scratch_planes = 1,
                                    .constants = constants};
            for (const bool per_channel : {false, true}) {
                CAPTURE(per_channel);
                std::vector<std::vector<std::byte>> blocks;
                for (std::size_t c = 0; c < (per_channel ? test.channels : 1); ++c) {
                    blocks.push_back(tile_parameters(
                        per_channel ? static_cast<float>(std::size_t{1} << c) : 1.0F));
                }
                const Image expected =
                    box_sum(image, test.radius, factors(test.channels, per_channel));
                for (const std::size_t limit :
                     {std::size_t{0}, test.width * (2 * margin + 3),
                      (2 * margin + 4) * (2 * margin + 5), smallest + 1, smallest}) {
                    CAPTURE(limit);
                    ExecutionContext context;
                    context.gpu.device = &device;
                    context.gpu.max_tile_pixels = limit;
                    CHECK(identical(run_tile_kernel(image, kernel, blocks, context), expected));
                }
            }
        }
    });
}

TEST_CASE("a kernel must declare the scratch and constant buffers it asks for", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(10, 10, 1);
        ExecutionContext context;
        context.gpu.device = &device;
        const std::vector<std::uint32_t> constants{1};
        const std::vector<std::vector<std::byte>> blocks(1, tile_parameters(1.0F));
        // Without scratch planes the kernel would need three buffers, not four.
        const TileKernel without_scratch{.name = "two_pass_box_sum",
                                         .source = two_pass_box_sum_source,
                                         .margin = 1,
                                         .passes = 2,
                                         .scratch_planes = 0,
                                         .constants = constants};
        CHECK_THROWS_MATCHES(run_tile_kernel(image, without_scratch, blocks, context),
                             std::invalid_argument,
                             Catch::Matchers::MessageMatches(ContainsSubstring(
                                 "declares 4 buffers; with its scratch planes and constants it "
                                 "needs 3")));
        const TileKernel no_passes{.name = "two_pass_box_sum",
                                   .source = two_pass_box_sum_source,
                                   .margin = 1,
                                   .passes = 0,
                                   .scratch_planes = 1,
                                   .constants = constants};
        CHECK_THROWS_AS(run_tile_kernel(image, no_passes, blocks, context), std::invalid_argument);
    });
}

TEST_CASE("runs are split when their work groups exceed the device's limit", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(67, 45, 3);
        for (const std::uint32_t groups : {1U, 2U, 3U}) {
            CAPTURE(groups);
            for (const bool per_channel : {false, true}) {
                TileRunTimes times;
                TileRunOptions options;
                options.max_work_groups = groups;
                options.times = &times;
                const Image result =
                    box_sum_on_device(device, image, 2, per_channel, 30 * 20, options);
                CHECK(identical(result, box_sum(image, 2, factors(3, per_channel))));
                // A tile core of at most 30 x 20 pixels needs 4 x 5 groups of 8 x 4.
                CHECK(times.runs > times.tiles * (per_channel ? 3U : 1U));
            }
        }
    });
}

TEST_CASE("a tile limit that cannot hold the margins is explained", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(20, 20, 1);
        // A one-pixel core with a margin of 3 needs 7 x 7 pixels.
        CHECK_THROWS_MATCHES(
            box_sum_on_device(device, image, 3, false, 48), GpuError,
            Catch::Matchers::MessageMatches(
                ContainsSubstring(device.info().name) && ContainsSubstring("kernel 'box_sum'") &&
                ContainsSubstring("needs 3 pixels of the image on every side of each tile") &&
                ContainsSubstring("a single pixel needs 49 pixels") &&
                ContainsSubstring("at most 48 pixels (the tile size set for this run)")));
        CHECK(identical(box_sum_on_device(device, image, 3, false, 49),
                        box_sum(image, 3, factors(1, false))));
    });
}

TEST_CASE("tiled runs size their tiles by the memory allowance, with the same result",
          "[gpu][tiles]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        const Image expected = box_sum(image, 2, factors(1, false));
        TileRunTimes whole;
        CHECK(identical(
            box_sum_on_device(device, image, 2, false, 0, {.max_work_groups = 0, .times = &whole}),
            expected));
        CHECK(whole.tiles == 1);
        // Room for the two buffers of 256 pixels: tiles of at most 256 pixels, margins included.
        const std::uint64_t memory = device.info().device_local_memory;
        fix_gpu_memory_allowance(
            device,
            GpuMemoryAllowance{.bytes = 256 * 8, .device_memory = memory, .free = std::nullopt});
        TileRunTimes small;
        CHECK(identical(
            box_sum_on_device(device, image, 2, false, 0, {.max_work_groups = 0, .times = &small}),
            expected));
        CHECK(small.tiles > 4);
        // Too little for a one-pixel core with its margins: the device has not enough memory
        // free, which Process::apply answers by computing on the CPU.
        fix_gpu_memory_allowance(
            device, starbench::detail::gpu_memory_allowance(memory, std::uint64_t{1} << 20U));
        CHECK_THROWS_MATCHES(box_sum_on_device(device, image, 2, false, 0),
                             starbench::GpuMemoryError,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("a single pixel needs 25 pixels") &&
                                 ContainsSubstring("had 1.0 MiB of memory free, of which a "
                                                   "process may take 0 bytes")));
        fix_gpu_memory_allowance(device, std::nullopt);
    });
}

TEST_CASE("a process whose device refuses memory runs on the CPU", "[gpu][tiles]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    const starbench::Process* process = starbench::find_process("gaussian_blur");
    REQUIRE(process != nullptr);
    REQUIRE(process->declaration().gpu);
    const starbench::ParameterSet parameters = process->default_parameters();
    const Image image = whole_numbers(40, 30, 3);
    Image on_cpu = image;
    process->apply(on_cpu, parameters);
    on_each_device([&](GpuDevice& device) {
        const auto run = [&](std::vector<std::string>& messages) {
            ExecutionContext context;
            context.gpu.device = &device;
            context.messages = [&messages](std::string_view message) {
                messages.emplace_back(message);
            };
            // Where the CPU takes over, its progress goes on from what the device reported.
            std::vector<double> fractions;
            context.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
            Image result = image;
            process->apply(result, parameters, context);
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK((!fractions.empty() && fractions.back() == 1.0));
            return result;
        };
        // The driver refuses a buffer after the process asked what is free.
        fail_gpu_buffer_allocations(device, true);
        std::vector<std::string> refused;
        const Image after_refusal = run(refused);
        fail_gpu_buffer_allocations(device, false);
        CHECK(identical(after_refusal, on_cpu));
        REQUIRE(refused.size() == 1);
        CHECK_THAT(refused.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(refused.front(), ContainsSubstring("not enough free memory for a buffer"));
        // Nothing free on the device when the process asks.
        fix_gpu_memory_allowance(
            device, starbench::detail::gpu_memory_allowance(device.info().device_local_memory, 0));
        std::vector<std::string> full;
        const Image on_full = run(full);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(identical(on_full, on_cpu));
        REQUIRE(full.size() == 1);
        CHECK_THAT(full.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(full.front(), ContainsSubstring("had 0 bytes of memory free"));
        // The device works on afterwards.
        std::vector<std::string> none;
        (void)run(none);
        CHECK(none.empty());
    });
}

TEST_CASE("tile kernels and their parameters are checked", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(10, 10, 3);
        ExecutionContext context;
        context.gpu.device = &device;
        const TileKernel kernel{.name = "box_sum", .source = box_sum_source, .margin = 1};
        const std::vector<std::vector<std::byte>> two(2, tile_parameters(BoxSumParameters{1, 1}));
        CHECK_THROWS_MATCHES(run_tile_kernel(image, kernel, two, context), std::invalid_argument,
                             Catch::Matchers::MessageMatches(ContainsSubstring(
                                 "got 2 parameter blocks for an image of 3 channel(s)")));
        const std::vector<std::vector<std::byte>> large(1, std::vector<std::byte>(72));
        CHECK_THROWS_MATCHES(run_tile_kernel(image, kernel, large, context), std::invalid_argument,
                             Catch::Matchers::MessageMatches(ContainsSubstring("at most 68 fit")));
        // The kernel's parameter block is 8 bytes long.
        const std::vector<std::vector<std::byte>> short_block(1, std::vector<std::byte>(4));
        CHECK_THROWS_AS(run_tile_kernel(image, kernel, short_block, context),
                        std::invalid_argument);

        const TileKernel deep{.name = "deep",
                              .source = R"(#version 450
layout(local_size_x = 8, local_size_z = 2) in;
layout(std430, set = 0, binding = 0) readonly buffer Input { float tile[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Output { float core[]; };
layout(push_constant) uniform Parameters { STARBENCH_TILE_HEADER } p;
void main() {}
)",
                              .margin = 0};
        const std::vector<std::vector<std::byte>> none(1);
        CHECK_THROWS_MATCHES(run_tile_kernel(image, deep, none, context), std::invalid_argument,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("must have a local group size of 1 in z")));

        ExecutionContext without_device;
        CHECK_THROWS_AS(run_tile_kernel(image, kernel, none, without_device),
                        std::invalid_argument);
    });
}

TEST_CASE("tiled runs compile their kernel once and send each tile's runs at once",
          "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(67, 45, 3);
        const Image expected = box_sum(image, 2, factors(3, true));
        TileRunTimes times;
        TileRunOptions options;
        options.times = &times;
        CHECK(identical(box_sum_on_device(device, image, 2, true, 30 * 20, options), expected));
        const std::size_t compiled = device.compiled_kernel_count();
        CHECK(times.tiles > 1);
        // One run per channel and tile.
        CHECK(times.runs == 3 * times.tiles);
        CHECK(times.kernel > 0.0);
        // Again, without waiting for each kernel: the same result, and nothing compiled anew.
        CHECK(identical(box_sum_on_device(device, image, 2, true, 30 * 20), expected));
        CHECK(identical(box_sum_on_device(device, image, 2, false, 30 * 20),
                        box_sum(image, 2, factors(3, false))));
        CHECK(device.compiled_kernel_count() == compiled);

        // While measurements are made, runs without options report to the measurement.
        TileRunTimes measured;
        starbench::detail::measure_tile_runs(&measured);
        const Image result = box_sum_on_device(device, image, 2, false, 30 * 20);
        starbench::detail::measure_tile_runs(nullptr);
        CHECK(identical(result, box_sum(image, 2, factors(3, false))));
        CHECK(measured.tiles == times.tiles);
        CHECK(measured.runs == times.tiles);
    });
}

TEST_CASE("tiled runs report progress per tile and stop between tiles", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(30, 20, 3);
        const std::vector<std::vector<std::byte>> blocks{tile_parameters(BoxSumParameters{1, 1})};
        const TileKernel kernel{.name = "box_sum", .source = box_sum_source, .margin = 1};

        std::vector<double> fractions;
        ExecutionContext context;
        context.gpu.device = &device;
        context.gpu.max_tile_pixels = 100; // 8 x 8 cores and smaller, 12 tiles
        context.progress = [&](double fraction) { fractions.push_back(fraction); };
        TileRunTimes times;
        TileRunOptions options;
        options.times = &times;
        (void)run_tile_kernel(image, kernel, blocks, context, options);
        REQUIRE(fractions.size() == times.tiles);
        CHECK(times.tiles > 1);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        CHECK(fractions.front() > 0.0);
        CHECK(fractions.back() == 1.0);

        std::atomic<bool> cancel{false};
        std::size_t reports = 0;
        context.cancel = &cancel;
        context.progress = [&](double /*fraction*/) {
            ++reports;
            if (reports == 3) {
                cancel = true;
            }
        };
        CHECK_THROWS_AS(run_tile_kernel(image, kernel, blocks, context),
                        starbench::ProcessCancelled);
        CHECK(reports == 3);
    });
}

namespace {

/// The box sum of radius 2 on the device of the context, with factor 1.
Image box_sum_with(const ExecutionContext& context, const Image& image) {
    const std::vector<std::vector<std::byte>> blocks{tile_parameters(BoxSumParameters{2, 1.0F})};
    const TileKernel kernel{.name = "box_sum", .source = box_sum_source, .margin = 2};
    return run_tile_kernel(image, kernel, blocks, context);
}

/// What a run says about waiting for device memory (ExecutionContext::waiting), for the test's
/// thread to wait on.
class WaitWatch {
  public:
    [[nodiscard]] std::function<void(const std::optional<starbench::ExecutionWait>&)> reporter() {
        return [this](const std::optional<starbench::ExecutionWait>& run) {
            {
                const std::lock_guard lock(mutex_);
                waiting_ = run.has_value();
                if (run) {
                    ++waits_;
                    for_memory_ = for_memory_ && run->device_memory;
                }
            }
            changed_.notify_all();
        };
    }

    /// Returns once the run waits.
    void until_waiting() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [this] { return waiting_; });
    }

    [[nodiscard]] bool waiting() {
        const std::lock_guard lock(mutex_);
        return waiting_;
    }
    [[nodiscard]] int waits() {
        const std::lock_guard lock(mutex_);
        return waits_;
    }
    [[nodiscard]] bool for_memory() {
        const std::lock_guard lock(mutex_);
        return for_memory_;
    }

  private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool waiting_ = false;
    int waits_ = 0;
    bool for_memory_ = true;
};

/// An allowance of bytes for runs on the device, as the tests fix it.
starbench::detail::GpuMemoryAllowance allowance_of(const GpuDevice& device, std::uint64_t bytes) {
    return starbench::detail::GpuMemoryAllowance{.bytes = bytes,
                                                 .device_memory = device.info().device_local_memory,
                                                 .free = bytes,
                                                 .held = 0};
}

} // namespace

// The box sum of 40 x 30 pixels with radius 2 needs at least 200 bytes (a one-pixel core with its
// margins, 25 pixels, in two buffers) and would like 9600 (the whole image in one tile). An
// allowance of 2048 bytes holds one run: the first takes all of it.

TEST_CASE("a run waits for the device memory another run of the program holds",
          "[gpu][tiles][reservation]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::gpu_memory_reserved;
    using starbench::detail::reserve_gpu_memory;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        const Image expected = box_sum(image, 2, factors(1, false));
        fix_gpu_memory_allowance(device, allowance_of(device, 2048));
        ExecutionContext holder;
        holder.gpu.device = &device;
        auto held = reserve_gpu_memory(holder, 2048, 2048);
        REQUIRE(held.granted());
        CHECK(held.bytes() == 2048);
        CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{2048, 1});

        WaitWatch watch;
        starbench::GpuUse use;
        Image result;
        std::thread run([&] {
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.use = &use;
            context.waiting = watch.reporter();
            result = box_sum_with(context, image);
        });
        // It waits instead of leaving the device, and runs once the memory is given back.
        watch.until_waiting();
        held.release();
        run.join();
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(identical(result, expected));
        CHECK(use.device.load());
        CHECK(watch.waits() == 1);
        CHECK(watch.for_memory());
        CHECK_FALSE(watch.waiting());
        CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{0, 0});
    });
}

TEST_CASE("two runs at once within an allowance for one both run on the device",
          "[gpu][tiles][reservation]") {
    using starbench::detail::fix_gpu_memory_allowance;
    on_each_device([](GpuDevice& device) {
        const Image first = whole_numbers(40, 30, 1);
        const Image second = whole_numbers(30, 40, 1);
        const Image expected_first = box_sum(first, 2, factors(1, false));
        const Image expected_second = box_sum(second, 2, factors(1, false));
        fix_gpu_memory_allowance(device, allowance_of(device, 2048));
        for (int round = 0; round < 4; ++round) {
            // Each would leave the device with a GpuMemoryError if it counted the memory the
            // other has reserved; one waits for the other instead.
            Image result_first;
            Image result_second;
            std::thread other([&] {
                ExecutionContext context;
                context.gpu.device = &device;
                result_second = box_sum_with(context, second);
            });
            ExecutionContext context;
            context.gpu.device = &device;
            result_first = box_sum_with(context, first);
            other.join();
            CHECK(identical(result_first, expected_first));
            CHECK(identical(result_second, expected_second));
        }
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
    });
}

TEST_CASE("a run that the device's memory cannot hold even alone leaves the device at once",
          "[gpu][tiles][reservation]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::reserve_gpu_memory;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        // 150 bytes: less than the 200 the smallest tile needs, also with no other run.
        fix_gpu_memory_allowance(device, allowance_of(device, 150));
        ExecutionContext holder;
        holder.gpu.device = &device;
        const auto held = reserve_gpu_memory(holder, 100, 100);
        REQUIRE(held.granted());
        WaitWatch watch;
        ExecutionContext context;
        context.gpu.device = &device;
        context.waiting = watch.reporter();
        // On this thread: a run that waited here would never end.
        CHECK_THROWS_MATCHES(box_sum_with(context, image), starbench::GpuMemoryError,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("a single pixel needs 25 pixels") &&
                                 ContainsSubstring("of which a process may take 150 bytes")));
        CHECK(watch.waits() == 0);
        fix_gpu_memory_allowance(device, std::nullopt);
    });
}

TEST_CASE("a run cancelled while it waits for device memory ends", "[gpu][tiles][reservation]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::gpu_memory_reserved;
    using starbench::detail::reserve_gpu_memory;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        fix_gpu_memory_allowance(device, allowance_of(device, 2048));
        ExecutionContext holder;
        holder.gpu.device = &device;
        const auto held = reserve_gpu_memory(holder, 2048, 2048);
        REQUIRE(held.granted());
        WaitWatch watch;
        std::atomic<bool> cancel{false};
        bool cancelled = false;
        std::thread run([&] {
            ExecutionContext context;
            context.gpu.device = &device;
            context.cancel = &cancel;
            context.waiting = watch.reporter();
            try {
                (void)box_sum_with(context, image);
            } catch (const starbench::ProcessCancelled&) {
                cancelled = true;
            }
        });
        watch.until_waiting();
        cancel = true;
        run.join();
        CHECK(cancelled);
        CHECK_FALSE(watch.waiting());
        // Only the holder's reservation is left.
        CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{2048, 1});
        fix_gpu_memory_allowance(device, std::nullopt);
    });
}

TEST_CASE("a run within a reservation draws from it without waiting", "[gpu][tiles][reservation]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::gpu_memory_reserved;
    using starbench::detail::reserve_gpu_memory;
    using starbench::detail::within;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        const Image expected = box_sum(image, 2, factors(1, false));
        fix_gpu_memory_allowance(device, allowance_of(device, 2048));
        ExecutionContext outer;
        outer.gpu.device = &device;
        {
            // The whole allowance: a request of its own on this thread would wait for it.
            const auto held = reserve_gpu_memory(outer, 2048, 2048);
            REQUIRE(held.granted());
            CHECK(identical(box_sum_with(within(outer, held), image), expected));
            // The tile loop drew from it: no reservation of its own.
            CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{2048, 1});
        }
        {
            // Less than the least the tile loop needs: the rest comes from what a run may take
            // now apart from it, still without waiting.
            const auto held = reserve_gpu_memory(outer, 100, 100);
            REQUIRE(held.granted());
            auto drawn = reserve_gpu_memory(within(outer, held), 200, 9600);
            CHECK(drawn.granted());
            CHECK_FALSE(drawn.own());
            CHECK(drawn.bytes() == 2048);
            // What it takes beyond the run's reservation is entered in the ledger while it
            // holds it, without counting as a reservation of its own.
            CHECK(drawn.entered() == 1948);
            CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{2048, 1});

            // Another run on the device finds nothing free and waits until the drawn part ends.
            std::mutex mutex;
            std::condition_variable changed;
            bool waiting = false;
            bool done = false;
            bool competing_granted = false;
            std::thread competing([&] {
                ExecutionContext other;
                other.gpu.device = &device;
                other.waiting = [&](const std::optional<starbench::ExecutionWait>& run) {
                    {
                        const std::lock_guard lock(mutex);
                        waiting = run.has_value();
                    }
                    changed.notify_all();
                };
                const auto taken = reserve_gpu_memory(other, 200, 200);
                {
                    const std::lock_guard lock(mutex);
                    done = true;
                    competing_granted = taken.granted();
                }
                changed.notify_all();
            });
            {
                std::unique_lock lock(mutex);
                changed.wait(lock, [&] { return waiting || done; });
                CHECK(waiting);
                CHECK_FALSE(done);
            }
            drawn.release();
            CHECK(drawn.entered() == 0);
            competing.join();
            CHECK(competing_granted);
            CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{100, 1});
            CHECK(identical(box_sum_with(within(outer, held), image), expected));
        }
        CHECK(gpu_memory_reserved(device) == std::pair<std::uint64_t, std::size_t>{0, 0});
        fix_gpu_memory_allowance(device, std::nullopt);
    });
}

TEST_CASE("the memory of a buffer enters and leaves the ledger in one step with it",
          "[gpu][tiles][reservation]") {
    using starbench::detail::memory_ledger;
    using starbench::detail::watch_gpu_buffer_memory;
    on_each_device([](GpuDevice& device) {
        const Image image = whole_numbers(40, 30, 1);
        const Image expected = box_sum(image, 2, factors(1, false));
        const std::shared_ptr<starbench::detail::GpuMemoryLedger> ledger = memory_ledger(device);
        int steps = 0;
        int open_steps = 0;
        std::uint64_t most = 0;
        watch_gpu_buffer_memory(device, [&] {
            // The step runs with the ledger's mutex held: a run deciding on another thread
            // meanwhile cannot take it, and sees the memory only together with its count.
            ++steps;
            most = std::max(most, ledger->allocated);
            bool taken = false;
            std::thread decider([&] {
                taken = ledger->mutex.try_lock();
                if (taken) {
                    ledger->mutex.unlock();
                }
            });
            decider.join();
            if (taken) {
                ++open_steps;
            }
        });
        ExecutionContext context;
        context.gpu.device = &device;
        const Image result = box_sum_with(context, image);
        watch_gpu_buffer_memory(device, {});
        CHECK(identical(result, expected));
        // Buffers were made and freed.
        CHECK(steps >= 2);
        CHECK(most > 0);
        CHECK(open_steps == 0);
    });
}

TEST_CASE("Process::apply says whether a process given a device computed there",
          "[gpu][tiles][reservation]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    const starbench::Process* process = starbench::find_process("gaussian_blur");
    REQUIRE(process != nullptr);
    const starbench::ParameterSet parameters = process->default_parameters();
    REQUIRE(process->computes_on_gpu(parameters));
    const Image image = whole_numbers(40, 30, 3);
    on_each_device([&](GpuDevice& device) {
        const auto where = [&] {
            starbench::GpuUse use;
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.use = &use;
            Image result = image;
            process->apply(result, parameters, context);
            return std::pair<bool, bool>{use.device.load(), use.processor.load()};
        };
        CHECK(where() == std::pair<bool, bool>{true, false});
        // Too little memory from the start, and memory refused while it runs.
        fix_gpu_memory_allowance(device, allowance_of(device, 0));
        CHECK(where() == std::pair<bool, bool>{false, true});
        fix_gpu_memory_allowance(device, std::nullopt);
        fail_gpu_buffer_allocations(device, true);
        CHECK(where() == std::pair<bool, bool>{false, true});
        fail_gpu_buffer_allocations(device, false);
        CHECK(where() == std::pair<bool, bool>{true, false});
    });
}

TEST_CASE("pointwise adjustment chains keep intermediate tiles on the GPU", "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const auto* invert = starbench::find_process("invert");
        const auto* stretch = starbench::find_process("midtone_stretch");
        REQUIRE(invert);
        REQUIRE(stretch);
        auto points = stretch->default_parameters();
        points.set("channels_apart", true);
        points.set("midtone", 0.23);
        points.set("green_midtone", 0.41);
        points.set("blue_midtone", 0.77);
        for (const std::size_t channels : {1U, 3U}) {
            auto image = starbench::test::varied_image(37, 29, channels, 19);
            starbench::test::add_special_values(image, 3);
            starbench::Document document(image);
            document.set_render_cache_limit(0);
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.max_tile_pixels = 147;
            context.composite = true;
            const auto tiles = starbench::detail::plan_tiles({37, 29, 0, 147}).size();
            for (std::size_t i = 0; i < 4; ++i) {
                CAPTURE(i, channels);
                const auto* process = i % 2 == 0 ? invert : stretch;
                const auto parameters = i % 2 == 0 ? invert->default_parameters() : points;
                document.add_adjustment_layer(*process, parameters, "Adjustment", i + 1);
                process->apply(image, parameters, context);
                const auto before = document.history_position();
                starbench::GpuUse use;
                auto watched = context;
                watched.gpu.use = &use;
                TileRunTimes times;
                const auto actual = [&] {
                    struct Reset {
                        ~Reset() { starbench::detail::measure_tile_runs(nullptr); }
                    } reset;
                    starbench::detail::measure_tile_runs(&times);
                    return document.render(watched);
                }();
                CHECK(times.tiles == tiles);
                CHECK(times.runs == (i + 1) * channels * tiles);
                CHECK(use.device.load());
                CHECK_FALSE(use.processor.load());
                auto reference = image;
                reference.metadata() = {};
                CHECK(identical(*actual, reference));
                CHECK(document.history_position() == before);
                CHECK(document.last_render_statistics().device_layers == i + 1);
                CHECK(document.last_render_statistics().dropped_composites == i + 1);
                CHECK(document.render_cache_memory() == 0);
                CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
            }
        }
    });
}

TEST_CASE("pointwise adjustment chains stop at retained composites and recover from refusal",
          "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const auto& invert = *starbench::find_process("invert");
        const auto& stretch = *starbench::find_process("midtone_stretch");
        auto parameters = stretch.default_parameters();
        parameters.set("midtone", 0.28);
        starbench::Document stack(starbench::test::varied_image(41, 31, 3, 10));
        const auto bottom = stack.add_adjustment_layer(invert, invert.default_parameters(), "A", 1);
        const auto middle = stack.add_adjustment_layer(stretch, parameters, "B", 2);
        const auto top = stack.add_adjustment_layer(invert, invert.default_parameters(), "C", 3);
        stack.set_active_layer(top);
        ExecutionContext gpu;
        gpu.gpu.device = &device;
        gpu.gpu.max_tile_pixels = 200;
        auto expected = stack;
        const auto reference = expected.render(gpu);
        stack.set_render_cache_limit(reference->samples().size_bytes());
        CHECK(identical(*stack.render(gpu), *reference));
        CHECK(stack.last_render_statistics().dropped_composites == 2);
        stack.set_layer_visible(top, false);
        static_cast<void>(stack.render(gpu));
        CHECK(stack.last_render_statistics().reused_layers == 2);
        stack.set_layer_visible(top, true);
        stack.set_render_cache_limit(0);
        stack.set_layer_opacity(middle, 0.5);
        expected.set_layer_opacity(middle, 0.5);
        CHECK(identical(*stack.render(gpu), *expected.render(gpu)));
        stack.set_layer_opacity(middle, 1.0);
        stack.set_layer_mask(bottom, Image(41, 31, 1));
        expected.set_layer_opacity(middle, 1.0);
        expected.set_layer_mask(bottom, Image(41, 31, 1));
        CHECK(identical(*stack.render(gpu), *expected.render(gpu)));
        stack.set_layer_mask_enabled(bottom, false);

        auto cpu = stack;
        const auto on_cpu = cpu.render();
        starbench::GpuUse use;
        gpu.gpu.use = &use;
        starbench::detail::fix_gpu_memory_allowance(device,
                                                    starbench::detail::GpuMemoryAllowance{});
        const auto fallback = stack.render(gpu);
        starbench::detail::fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(identical(*fallback, *on_cpu));
        CHECK(use.processor.load());
        CHECK_FALSE(use.device.load());
        CHECK(stack.last_render_statistics().device_layers == 0);

        std::atomic<bool> cancel{false};
        gpu.cancel = &cancel;
        gpu.progress = [&](double fraction) { cancel.store(fraction > 0.0); };
        CHECK_THROWS_AS(stack.render(gpu), starbench::ProcessCancelled);
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
        CHECK(stack.render_cache_memory() == 0);
        gpu.cancel = nullptr;
        gpu.progress = {};
        CHECK(identical(*stack.render(gpu), *reference));
    });
}

TEST_CASE("pointwise adjustment chains use current parameters and preserve a channel prepass",
          "[gpu][tiles]") {
    on_each_device([](GpuDevice& device) {
        const auto& balance = *starbench::find_process("colour_balance");
        const auto& stretch = *starbench::find_process("midtone_stretch");
        auto colour = balance.default_parameters();
        auto tone = stretch.default_parameters();
        tone.set("midtone", 0.31);
        auto input = starbench::test::varied_image(43, 29, 3, 780);
        starbench::Document document(input);
        document.set_render_cache_limit(0);
        const auto lower = document.add_adjustment_layer(balance, colour, "Colour", 1);
        const auto upper = document.add_adjustment_layer(stretch, tone, "Tone", 2);
        ExecutionContext gpu;
        gpu.gpu.device = &device;
        gpu.composite = true;
        gpu.gpu.max_tile_pixels = 231;
        const auto compare = [&] {
            auto expected = input;
            balance.apply(expected, colour, gpu);
            stretch.apply(expected, tone, gpu);
            CHECK(identical(document.flattened_image(gpu), expected));
        };
        compare();
        colour.set("red", 1.25);
        document.set_adjustment_parameters(lower, colour);
        compare();
        tone.set("midtone_red", 0.21);
        document.set_adjustment_parameters(upper, tone);
        compare();
    });
}
