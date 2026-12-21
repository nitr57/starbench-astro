// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU interface. Every test that needs a device runs once on each usable device, with
// validation (see the rules in test_support.h).

#include "test_support.h"

#include "gpu/gpu_common.h"

#include <starbench/gpu.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#ifndef STARBENCH_TEST_GPU_SUPPORT
#error "STARBENCH_TEST_GPU_SUPPORT must say whether the engine is built with GPU support"
#endif

using Catch::Matchers::ContainsSubstring;
using starbench::GpuBuffer;
using starbench::GpuDevice;
using starbench::GpuDeviceKind;
using starbench::GpuDeviceList;
using starbench::GpuDeviceOptions;
using starbench::GpuError;
using starbench::GpuKernel;
using starbench::GpuValidation;
using starbench::GpuWorkGroups;
using starbench::test::device_list;
using starbench::test::on_each_device;
using starbench::test::open_test_device;
using starbench::test::require_gpu;
using starbench::test::ValidationMessages;

namespace {

float from_bits(std::uint32_t bits) { return std::bit_cast<float>(bits); }
std::uint32_t to_bits(float value) { return std::bit_cast<std::uint32_t>(value); }

/// Whether two sample sequences are bit-identical.
bool same_bits(std::span<const float> a, std::span<const float> b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

/// Samples whose bits are those of their index, mixed so that neighbours differ in every byte.
std::vector<float> pattern(std::size_t count, std::uint32_t seed) {
    std::vector<float> samples(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto bits = static_cast<std::uint32_t>(i) * 2654435761U + seed;
        bits ^= bits >> 15U;
        samples[i] = from_bits(bits);
    }
    return samples;
}

/// out[i] = a * x[i] + b * y[i] + c for i < count.
constexpr std::string_view linear_source = R"(#version 450
layout(local_size_x = 256) in;
layout(std430, set = 0, binding = 0) readonly buffer X { float x[]; };
layout(std430, set = 0, binding = 1) readonly buffer Y { float y[]; };
layout(std430, set = 0, binding = 2) writeonly buffer Out { float result[]; };
layout(push_constant) uniform Parameters { float a; float b; float c; uint count; } p;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < p.count) {
        result[i] = p.a * x[i] + p.b * y[i] + p.c;
    }
}
)";

struct LinearParameters {
    float a;
    float b;
    float c;
    std::uint32_t count;
};

/// samples[i] = samples[i] * gain + offset for every sample of the buffer, in place.
constexpr std::string_view scale_source = R"(#version 450
layout(local_size_x = 64) in;
layout(std430, set = 0, binding = 0) buffer Samples { float samples[]; };
layout(push_constant) uniform Parameters { float gain; float offset; } p;

void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < samples.length()) {
        samples[i] = samples[i] * p.gain + p.offset;
    }
}
)";

struct ScaleParameters {
    float gain;
    float offset;
};

/// Runs scale_source over a whole buffer.
void scale(const GpuKernel& kernel, GpuBuffer& buffer, float gain, float offset) {
    const ScaleParameters parameters{gain, offset};
    kernel.run({&buffer}, starbench::gpu_parameter_bytes(parameters),
               {starbench::gpu_group_count(buffer.size(), kernel.local_size()[0])});
}

/// A small exact test value: a multiple of 1/8 between -64 and 64.
float eighths(std::size_t i) { return static_cast<float>(static_cast<int>(i % 1024) - 512) / 8.0F; }

} // namespace

TEST_CASE("the number of work groups is the count divided by the group size, rounded up", "[gpu]") {
    CHECK(starbench::gpu_group_count(0, 256) == 0);
    CHECK(starbench::gpu_group_count(1, 256) == 1);
    CHECK(starbench::gpu_group_count(256, 256) == 1);
    CHECK(starbench::gpu_group_count(257, 256) == 2);
    CHECK(starbench::gpu_group_count(1000003, 256) == 3907);
    CHECK_THROWS_AS(starbench::gpu_group_count(10, 0), std::invalid_argument);
    if constexpr (sizeof(std::size_t) > sizeof(std::uint32_t)) {
        const std::size_t too_many = std::size_t{std::numeric_limits<std::uint32_t>::max()} + 1;
        CHECK_THROWS_AS(starbench::gpu_group_count(too_many, 1), std::length_error);
        CHECK(starbench::gpu_group_count(too_many, 2) == std::uint32_t{1} << 31U);
    }
}

TEST_CASE("listing GPU devices never throws and explains an empty list", "[gpu]") {
    const GpuDeviceList list = starbench::list_gpu_devices();
    if (list.devices.empty()) {
        CHECK_FALSE(list.problem.empty());
        CHECK_FALSE(list.automatic_choice.has_value());
    } else {
        CHECK(list.problem.empty());
        CHECK(list.automatic_choice.has_value());
    }
    for (const std::string& unusable : list.unusable) {
        CHECK_THAT(unusable, ContainsSubstring(": "));
    }
}

#if STARBENCH_TEST_GPU_SUPPORT == 0

TEST_CASE("a build without GPU support has no devices", "[gpu]") {
    const GpuDeviceList list = starbench::list_gpu_devices();
    CHECK(list.devices.empty());
    CHECK(list.unusable.empty());
    CHECK_THAT(list.problem, ContainsSubstring("has no GPU support"));
    CHECK_THROWS_MATCHES(starbench::open_gpu_device(), GpuError,
                         Catch::Matchers::MessageMatches(ContainsSubstring("has no GPU support")));
    CHECK_THROWS_MATCHES(starbench::open_gpu_device(0), GpuError,
                         Catch::Matchers::MessageMatches(ContainsSubstring("has no GPU support")));
}

#endif

TEST_CASE("GPU devices are described completely and chosen by kind", "[gpu]") {
    const GpuDeviceList& list = device_list();
    if (list.devices.empty()) {
        if (require_gpu()) {
            FAIL("STARBENCH_REQUIRE_GPU=1, but there is no usable GPU device: " << list.problem);
        }
        SKIP("no usable GPU device: " << list.problem);
    }
    for (std::size_t i = 0; i < list.devices.size(); ++i) {
        const auto& device = list.devices[i];
        INFO("device " << i << ": " << device.name);
        CHECK(device.index == i);
        CHECK_FALSE(device.name.empty());
        CHECK_FALSE(device.driver_name.empty());
        CHECK_FALSE(device.driver_version.empty());
        CHECK_THAT(device.api_version, Catch::Matchers::Matches(R"(1\.[2-9][0-9]*\.[0-9]+)"));
        CHECK(device.device_local_memory > 0);
        CHECK(device.max_buffer_size >= std::uint64_t{1} << 27U);
        CHECK(device.max_buffer_size % sizeof(float) == 0);
        for (const std::uint32_t groups : device.max_work_groups) {
            CHECK(groups >= 65535);
        }
    }

    // Automatic choice: the first device of the most preferred kind.
    std::size_t expected = 0;
    for (const GpuDeviceKind kind :
         {GpuDeviceKind::other, GpuDeviceKind::software, GpuDeviceKind::virtual_gpu,
          GpuDeviceKind::integrated, GpuDeviceKind::discrete}) {
        for (std::size_t i = list.devices.size(); i-- > 0;) {
            if (list.devices[i].kind == kind) {
                expected = i;
            }
        }
    }
    REQUIRE(list.automatic_choice == expected);
    {
        const GpuDevice device = starbench::open_gpu_device();
        CHECK(device.info().name == list.devices[expected].name);
        CHECK(device.info().index == expected);
        CHECK_FALSE(device.validation_enabled());
        CHECK(device.validation_messages().empty());
    }

    CHECK_THROWS_MATCHES(
        starbench::open_gpu_device(list.devices.size()), GpuError,
        Catch::Matchers::MessageMatches(ContainsSubstring("There is no GPU device with index " +
                                                          std::to_string(list.devices.size()))));
}

TEST_CASE("buffers keep every bit of every sample", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        std::vector<float> samples = {
            from_bits(0x7FC00000U), // quiet NaN
            from_bits(0xFFC00001U), // negative quiet NaN with a payload
            from_bits(0x7F800001U), // signalling NaN
            from_bits(0x7FBFFFFFU), // signalling NaN with the largest payload
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            0.0F,
            -0.0F,
            from_bits(0x00000001U), // smallest subnormal
            from_bits(0x807FFFFFU), // largest negative subnormal
            std::numeric_limits<float>::min(),
            std::numeric_limits<float>::max(),
            -std::numeric_limits<float>::max(),
            1.0F,
        };
        // And many arbitrary bit patterns.
        std::mt19937 generator(7);
        for (int i = 0; i < 100000; ++i) {
            samples.push_back(from_bits(static_cast<std::uint32_t>(generator())));
        }

        GpuBuffer buffer = device.create_buffer(samples.size());
        CHECK(buffer.size() == samples.size());
        buffer.write(0, samples);
        std::vector<float> back(samples.size(), 1.0F);
        buffer.read(0, back);
        CHECK(same_bits(samples, back));

        // The same values survive a kernel that only copies them through a run.
        const GpuKernel copy = device.create_kernel("copy", R"(#version 450
layout(local_size_x = 128) in;
layout(std430, set = 0, binding = 0) readonly buffer In { float source[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Out { float target[]; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < source.length()) {
        target[i] = source[i];
    }
}
)");
        GpuBuffer target = device.create_buffer(samples.size());
        copy.run({&buffer, &target}, {}, {starbench::gpu_group_count(samples.size(), 128)});
        std::fill(back.begin(), back.end(), 1.0F);
        target.read(0, back);
        // A shader copy may quieten signalling NaNs or flush subnormals on some devices, so only
        // the values that every device copies exactly are compared here.
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const float value = samples[i];
            if (std::isfinite(value) && std::fpclassify(value) != FP_SUBNORMAL) {
                if (to_bits(back[i]) != to_bits(value)) {
                    FAIL("sample " << i << " changed from " << to_bits(value) << " to "
                                   << to_bits(back[i]));
                }
            }
        }
    });
}

TEST_CASE("kernels may see the samples of a buffer as uint or int bits", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        // Flips the sign bit through uint, and adds 1 to the bits through int; a float operation
        // could quieten or change the NaNs among the samples, integer operations cannot.
        const GpuKernel kernel = device.create_kernel("bits", R"(#version 450
layout(local_size_x = 64) in;
layout(std430, set = 0, binding = 0) readonly buffer In { uint source[]; };
layout(std430, set = 0, binding = 1) writeonly buffer Signs { uint signs[]; };
layout(std430, set = 0, binding = 2) writeonly buffer Next { int next[]; };
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i < source.length()) {
        signs[i] = source[i] ^ 0x80000000u;
        next[i] = int(source[i]) + 1;
    }
}
)");
        CHECK(kernel.buffer_count() == 3);
        const std::vector<float> samples = pattern(10'000, 3);
        GpuBuffer source = device.create_buffer(samples.size());
        GpuBuffer signs = device.create_buffer(samples.size());
        GpuBuffer next = device.create_buffer(samples.size());
        source.write(0, samples);
        kernel.run({&source, &signs, &next}, {}, {starbench::gpu_group_count(samples.size(), 64)});
        std::vector<float> flipped(samples.size());
        std::vector<float> incremented(samples.size());
        signs.read(0, flipped);
        next.read(0, incremented);
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const std::uint32_t bits = to_bits(samples[i]);
            if (to_bits(flipped[i]) != (bits ^ 0x80000000U) ||
                to_bits(incremented[i]) != bits + 1) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);
    });
}

TEST_CASE("buffers are written and read in parts at offsets", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        GpuBuffer buffer = device.create_buffer(1000);
        const std::vector<float> first = pattern(1000, 1);
        const std::vector<float> second = pattern(50, 2);
        buffer.write(0, first);
        buffer.write(100, second);

        std::vector<float> expected = first;
        std::copy(second.begin(), second.end(), expected.begin() + 100);
        std::vector<float> part(80);
        buffer.read(90, part);
        CHECK(same_bits(part, std::span(expected).subspan(90, 80)));
        std::vector<float> all(1000);
        buffer.read(0, all);
        CHECK(same_bits(all, expected));

        // Empty transfers at the end are allowed; anything beyond the end is not.
        buffer.write(1000, {});
        buffer.read(1000, std::span<float>());
        std::vector<float> one(1);
        CHECK_THROWS_AS(buffer.read(1000, one), std::out_of_range);
        CHECK_THROWS_AS(buffer.write(999, std::vector<float>(2)), std::out_of_range);
        CHECK_THROWS_AS(buffer.read(1001, std::span<float>()), std::out_of_range);
        CHECK_THROWS_AS(buffer.write(std::numeric_limits<std::size_t>::max(), one),
                        std::out_of_range);
        buffer.read(0, all);
        CHECK(same_bits(all, expected));
    });
}

TEST_CASE("transfers larger than the staging buffers keep every sample in place", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        // 40 MB: more than two staging buffers of 16 MiB, at offsets that are not multiples of
        // their size.
        constexpr std::size_t size = 10'000'000;
        GpuBuffer buffer = device.create_buffer(size);
        const std::vector<float> samples = pattern(size - 3, 5);
        buffer.write(3, samples);
        std::vector<float> back(size - 10);
        buffer.read(7, back);
        CHECK(same_bits(back, std::span(samples).subspan(4, size - 10)));
    });
}

TEST_CASE("a buffer of several hundred megabytes", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        // 78 million samples (312 MB), the size of a large colour image, or the largest buffer
        // the device allows if that is smaller (lavapipe allows 128 MiB).
        const auto size = static_cast<std::size_t>(
            std::min<std::uint64_t>(78'000'000, device.info().max_buffer_size / sizeof(float)));
        INFO(size << " samples");
        GpuBuffer buffer = device.create_buffer(size);
        const std::vector<float> samples = pattern(size, 11);
        buffer.write(0, samples);
        std::vector<float> back(size);
        buffer.read(0, back);
        CHECK(same_bits(back, samples));
    });
}

TEST_CASE("buffer sizes outside the device's limits are refused", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        CHECK_THROWS_AS(device.create_buffer(0), std::invalid_argument);
        const std::uint64_t limit = device.info().max_buffer_size / sizeof(float);
        for (const std::uint64_t size :
             {limit + 1, std::uint64_t{std::numeric_limits<std::size_t>::max()}}) {
            CAPTURE(size);
            CHECK_THROWS_MATCHES(
                device.create_buffer(static_cast<std::size_t>(size)), GpuError,
                Catch::Matchers::MessageMatches(
                    ContainsSubstring(device.info().name) &&
                    ContainsSubstring("is larger than the largest buffer the device allows")));
        }
    });
}

TEST_CASE("a kernel that does not compile names the kernel and the line", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        const std::string source = "#version 450\n"
                                   "layout(local_size_x = 64) in;\n"
                                   "layout(std430, set = 0, binding = 0) buffer B { float b[]; };\n"
                                   "void main() {\n"
                                   "    b[gl_GlobalInvocationID.x] = undeclared_name;\n"
                                   "}\n";
        try {
            (void)device.create_kernel("broken", source);
            FAIL("the kernel compiled");
        } catch (const GpuError& error) {
            const std::string message = error.what();
            INFO(message);
            CHECK_THAT(message, ContainsSubstring(device.info().name));
            CHECK_THAT(message, ContainsSubstring("kernel 'broken'"));
            CHECK_THAT(message, ContainsSubstring("line 5: 'undeclared_name' : undeclared"));
        }
        CHECK(device.compiled_kernel_count() == 0);
    });
}

TEST_CASE("kernels that break the rules for kernel sources are refused", "[gpu]") {
    struct Case {
        std::string_view declarations;
        std::string_view problem;
    };
    const std::array cases{
        Case{"layout(std140, set = 0, binding = 0) uniform U { float u; };", "is a uniform block"},
        Case{"layout(std430, set = 0, binding = 1) buffer B { float b[]; };",
             "binding 0 is not used"},
        Case{"layout(std430, set = 1, binding = 0) buffer B { float b[]; };", "is in set 1"},
        Case{"layout(std430, set = 0, binding = 0) buffer B { vec2 b[]; };",
             "must hold exactly one array of float, uint or int"},
        Case{"layout(std430, set = 0, binding = 0) buffer B { double b[]; };",
             "must hold exactly one array of float, uint or int"},
        Case{"layout(std430, set = 0, binding = 0) buffer B { float n; float b[]; };",
             "must hold exactly one array of float, uint or int"},
        Case{"layout(std430, set = 0, binding = 0) buffer B { float b[]; } bs[2];",
             "is an array of blocks"},
        Case{"layout(push_constant) uniform P { float v[33]; } p;", "has 132 bytes"},
        Case{"layout(push_constant) uniform P { mat4 m; } p;", "may hold only 32-bit numbers"},
        Case{"layout(set = 0, binding = 0) uniform sampler2D image;", "opaque resource"},
        Case{"layout(constant_id = 0) const uint size = 4;", "specialisation constants"},
    };
    on_each_device([&](GpuDevice& device) {
        for (const Case& test : cases) {
            const std::string source = "#version 450\nlayout(local_size_x = 64) in;\n" +
                                       std::string(test.declarations) + "\nvoid main() {}\n";
            INFO(source);
            CHECK_THROWS_MATCHES(
                device.create_kernel("rule", source), GpuError,
                Catch::Matchers::MessageMatches(ContainsSubstring("kernel 'rule'") &&
                                                ContainsSubstring(std::string(test.problem))));
        }
        // Larger than any device allows (Vulkan devices allow at most a few thousand).
        CHECK_THROWS_MATCHES(device.create_kernel("wide", "#version 450\n"
                                                          "layout(local_size_x = 65536) in;\n"
                                                          "void main() {}\n"),
                             GpuError,
                             Catch::Matchers::MessageMatches(ContainsSubstring("kernel 'wide'")));
        CHECK(device.compiled_kernel_count() == 0);
    });
}

TEST_CASE("a kernel with parameters and several buffers gives exact results", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        const GpuKernel kernel = device.create_kernel("linear", linear_source);
        CHECK(kernel.name() == "linear");
        CHECK(kernel.buffer_count() == 3);
        CHECK(kernel.parameter_size() == sizeof(LinearParameters));
        CHECK(kernel.local_size() == std::array<std::uint32_t, 3>{256, 1, 1});

        // A count that no group size divides; the buffers are longer, and the samples beyond the
        // count must stay as they were.
        constexpr std::size_t count = 1'000'003;
        constexpr std::size_t size = count + 100;
        std::vector<float> x(size);
        std::vector<float> y(size);
        for (std::size_t i = 0; i < size; ++i) {
            x[i] = eighths(i);
            y[i] = eighths(i * 7 + 3);
        }
        GpuBuffer x_buffer = device.create_buffer(size);
        GpuBuffer y_buffer = device.create_buffer(size);
        GpuBuffer result = device.create_buffer(size);
        x_buffer.write(0, x);
        y_buffer.write(0, y);
        const std::vector<float> sentinel(size, -1.5F);
        result.write(0, sentinel);

        // Multiples of 1/8 up to 64 times 2, 0.5 and 0.25 are exact in float, and so are their
        // sums, whether or not the device fuses the operations.
        const LinearParameters parameters{2.0F, 0.5F, 0.25F, static_cast<std::uint32_t>(count)};
        kernel.run({&x_buffer, &y_buffer, &result}, starbench::gpu_parameter_bytes(parameters),
                   {starbench::gpu_group_count(count, 256)});
        std::vector<float> back(size);
        result.read(0, back);
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const float expected = i < count ? 2.0F * x[i] + 0.5F * y[i] + 0.25F : -1.5F;
            if (to_bits(back[i]) != to_bits(expected)) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);

        // In place: the result is the input of the next run, and runs see each other's writes.
        const GpuKernel in_place = device.create_kernel("scale", scale_source);
        scale(in_place, result, 2.0F, -1.0F);
        scale(in_place, result, 0.5F, 0.5F);
        result.read(0, back);
        wrong = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const float first = i < count ? 2.0F * x[i] + 0.5F * y[i] + 0.25F : -1.5F;
            const float expected = (first * 2.0F - 1.0F) * 0.5F + 0.5F;
            if (to_bits(back[i]) != to_bits(expected)) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);

        // The same buffer bound twice: x and y are both x.
        kernel.run({&x_buffer, &x_buffer, &result}, starbench::gpu_parameter_bytes(parameters),
                   {starbench::gpu_group_count(count, 256)});
        result.read(0, back);
        wrong = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (to_bits(back[i]) != to_bits(2.5F * x[i] + 0.25F)) {
                ++wrong;
            }
        }
        CHECK(wrong == 0);
    });
}

TEST_CASE("a kernel runs over two dimensions of work groups", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        // An image of width x height samples; each sample becomes x + 1000 * y.
        const GpuKernel kernel = device.create_kernel("coordinates", R"(#version 450
layout(local_size_x = 16, local_size_y = 16) in;
layout(std430, set = 0, binding = 0) writeonly buffer Image { float image[]; };
layout(push_constant) uniform Size { uint width; uint height; } size;
void main() {
    uvec2 position = gl_GlobalInvocationID.xy;
    if (position.x < size.width && position.y < size.height) {
        image[position.y * size.width + position.x] = float(position.x + 1000u * position.y);
    }
}
)");
        constexpr std::uint32_t width = 1001;
        constexpr std::uint32_t height = 37;
        GpuBuffer image = device.create_buffer(std::size_t{width} * height);
        const std::array<std::uint32_t, 2> size{width, height};
        kernel.run({&image}, starbench::gpu_parameter_bytes(size),
                   {starbench::gpu_group_count(width, 16), starbench::gpu_group_count(height, 16)});
        std::vector<float> back(image.size());
        image.read(0, back);
        std::size_t wrong = 0;
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                if (back[std::size_t{y} * width + x] != static_cast<float>(x + 1000 * y)) {
                    ++wrong;
                }
            }
        }
        CHECK(wrong == 0);
    });
}

TEST_CASE("identical kernel sources are compiled once per device", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        CHECK(device.compiled_kernel_count() == 0);
        const GpuKernel first = device.create_kernel("first", scale_source);
        CHECK(device.compiled_kernel_count() == 1);
        const GpuKernel second = device.create_kernel("second", scale_source);
        CHECK(device.compiled_kernel_count() == 1);
        CHECK(first.name() == "first");
        CHECK(second.name() == "second");
        const GpuKernel other = device.create_kernel("other", linear_source);
        CHECK(device.compiled_kernel_count() == 2);

        GpuBuffer buffer = device.create_buffer(10);
        buffer.write(0, std::vector<float>(10, 1.0F));
        scale(first, buffer, 2.0F, 0.0F);
        scale(second, buffer, 3.0F, 0.0F);
        GpuKernel copy = first;
        scale(copy, buffer, 1.0F, 1.0F);
        std::vector<float> back(10);
        buffer.read(0, back);
        CHECK(back == std::vector<float>(10, 7.0F));
    });
}

TEST_CASE("kernel runs check their buffers, parameters and work groups", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        const GpuKernel kernel = device.create_kernel("linear", linear_source);
        GpuBuffer a = device.create_buffer(16);
        GpuBuffer b = device.create_buffer(16);
        GpuBuffer c = device.create_buffer(16);
        const LinearParameters parameters{1.0F, 1.0F, 0.0F, 16};
        const auto bytes = starbench::gpu_parameter_bytes(parameters);

        CHECK_THROWS_MATCHES(kernel.run({&a, &b}, bytes, {1}), std::invalid_argument,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("kernel 'linear' declares 3 buffers, but 2")));
        CHECK_THROWS_MATCHES(kernel.run({&a, &b, &c}, bytes.first(12), {1}), std::invalid_argument,
                             Catch::Matchers::MessageMatches(ContainsSubstring(
                                 "parameter block of 16 bytes, but 12 bytes were given")));
        CHECK_THROWS_AS(kernel.run({&a, nullptr, &c}, bytes, {1}), std::invalid_argument);
        GpuBuffer moved = std::move(c);
        CHECK(c.size() == 0); // NOLINT(bugprone-use-after-move): a moved-from buffer is empty.
        CHECK_THROWS_AS(kernel.run({&a, &b, &c}, bytes, {1}), std::invalid_argument);
        CHECK_THROWS_AS(c.write(0, std::vector<float>(1)), std::logic_error);

        const std::uint32_t limit = device.info().max_work_groups[1];
        if (limit < std::numeric_limits<std::uint32_t>::max()) {
            CHECK_THROWS_MATCHES(kernel.run({&a, &b, &moved}, bytes, {1, limit + 1, 1}), GpuError,
                                 Catch::Matchers::MessageMatches(ContainsSubstring(
                                     "work groups in y exceed the device's limit")));
        }

        // Zero work groups do nothing.
        moved.write(0, std::vector<float>(16, 5.0F));
        kernel.run({&a, &b, &moved}, bytes, {0});
        std::vector<float> back(16);
        moved.read(0, back);
        CHECK(back == std::vector<float>(16, 5.0F));
    });
}

TEST_CASE("buffers and kernels from another device are refused", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        ValidationMessages other_messages;
        {
            GpuDevice other = open_test_device(device.info().index, other_messages);
            const GpuKernel kernel = device.create_kernel("scale", scale_source);
            GpuBuffer foreign = other.create_buffer(4);
            const ScaleParameters parameters{1.0F, 0.0F};
            CHECK_THROWS_MATCHES(
                kernel.run({&foreign}, starbench::gpu_parameter_bytes(parameters), {1}),
                std::invalid_argument,
                Catch::Matchers::MessageMatches(ContainsSubstring("belongs to another device")));
        }
        other_messages.check_none();
    });
}

TEST_CASE("buffers and kernels keep their device alive", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        std::optional<GpuBuffer> buffer;
        std::optional<GpuKernel> kernel;
        {
            // A second device for this test alone, destroyed before its buffer and kernel.
            GpuDevice own = starbench::open_gpu_device(device.info().index);
            buffer.emplace(own.create_buffer(100));
            kernel.emplace(own.create_kernel("scale", scale_source));
            GpuDevice moved = std::move(own);
        }
        buffer->write(0, std::vector<float>(100, 3.0F));
        scale(*kernel, *buffer, 2.0F, 1.0F);
        std::vector<float> back(100);
        buffer->read(0, back);
        CHECK(back == std::vector<float>(100, 7.0F));
        kernel.reset();
        buffer.reset();
    });
}

TEST_CASE("one device is used from two threads at once", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        const GpuKernel shared = device.create_kernel("scale", scale_source);
        std::atomic<int> failures{0};
        const auto work = [&](int thread) {
            try {
                // Each thread also creates a kernel of its own while the other one runs.
                const std::string own_source =
                    std::string(scale_source) + "// thread " + std::to_string(thread) + "\n";
                const GpuKernel own = device.create_kernel("own", own_source);
                const std::size_t size = 100'000 + static_cast<std::size_t>(thread) * 777;
                for (int round = 0; round < 20; ++round) {
                    GpuBuffer buffer = device.create_buffer(size);
                    std::vector<float> samples(size);
                    for (std::size_t i = 0; i < size; ++i) {
                        samples[i] = eighths(i + static_cast<std::size_t>(round));
                    }
                    buffer.write(0, samples);
                    scale(round % 2 == 0 ? shared : own, buffer, 2.0F, static_cast<float>(thread));
                    std::vector<float> back(size);
                    buffer.read(0, back);
                    for (std::size_t i = 0; i < size; ++i) {
                        if (back[i] != samples[i] * 2.0F + static_cast<float>(thread)) {
                            ++failures;
                            return;
                        }
                    }
                }
            } catch (...) {
                ++failures;
            }
        };
        std::thread first(work, 1);
        std::thread second(work, 2);
        first.join();
        second.join();
        CHECK(failures == 0);
        CHECK(device.compiled_kernel_count() == 3);
    });
}

TEST_CASE("a kernel sequence runs in order and the operations after it wait for it", "[gpu]") {
    using starbench::detail::GpuDispatch;
    on_each_device([](GpuDevice& device) {
        const GpuKernel kernel = device.create_kernel("scale", scale_source);
        constexpr std::size_t size = 3'000'000;
        const GpuWorkGroups groups{starbench::gpu_group_count(size, kernel.local_size()[0])};
        // ((x * 2) + 1) * 3: each run must see the writes of the one before.
        const std::array<ScaleParameters, 3> steps{
            ScaleParameters{2.0F, 0.0F}, ScaleParameters{1.0F, 1.0F}, ScaleParameters{3.0F, 0.0F}};
        std::vector<GpuDispatch> dispatches;
        for (const ScaleParameters& step : steps) {
            dispatches.push_back(
                GpuDispatch{.parameters = starbench::gpu_parameter_bytes(step), .groups = groups});
        }
        // A run with no work groups in the sequence does nothing.
        dispatches.push_back(GpuDispatch{.parameters = starbench::gpu_parameter_bytes(steps[0]),
                                         .groups = GpuWorkGroups{0, 1, 1}});
        std::vector<float> samples(size);
        for (std::size_t i = 0; i < size; ++i) {
            samples[i] = eighths(i);
        }
        GpuBuffer buffer = device.create_buffer(size);
        GpuBuffer other = device.create_buffer(size);
        buffer.write(0, samples);
        std::array<GpuBuffer*, 1> bound{&buffer};
        starbench::detail::submit_kernel_sequence(kernel, bound, dispatches);
        // Written while the sequence may still run on the first buffer.
        const std::vector<float> other_samples = pattern(size, 3);
        other.write(0, other_samples);
        std::vector<float> back(size);
        buffer.read(0, back);
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < size; ++i) {
            wrong += back[i] == (samples[i] * 2.0F + 1.0F) * 3.0F ? 0U : 1U;
        }
        CHECK(wrong == 0);
        other.read(0, back);
        CHECK(same_bits(back, other_samples));

        // Twice in a row without waiting, then a buffer that the second sequence uses is
        // destroyed before anything waits for it.
        starbench::detail::submit_kernel_sequence(kernel, bound, dispatches);
        {
            GpuBuffer temporary = device.create_buffer(size);
            std::array<GpuBuffer*, 1> temporary_bound{&temporary};
            starbench::detail::submit_kernel_sequence(kernel, temporary_bound, dispatches);
        }
        starbench::detail::finish_device_work(device);
        buffer.read(0, back);
        wrong = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const float once = (samples[i] * 2.0F + 1.0F) * 3.0F;
            wrong += back[i] == (once * 2.0F + 1.0F) * 3.0F ? 0U : 1U;
        }
        CHECK(wrong == 0);

        // Parameter blocks are checked before anything is submitted.
        const std::array<GpuDispatch, 1> short_block{GpuDispatch{
            .parameters = starbench::gpu_parameter_bytes(steps[0]).first(4), .groups = groups}};
        CHECK_THROWS_AS(starbench::detail::submit_kernel_sequence(kernel, bound, short_block),
                        std::invalid_argument);
    });
}

TEST_CASE("transfers hand their parts to the caller on several threads", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        // Several staging buffers' worth, at an offset that is not a multiple of their size.
        constexpr std::size_t size = 9'000'000;
        constexpr std::size_t offset = 12'345;
        constexpr std::size_t count = size - offset - 7;
        GpuBuffer buffer = device.create_buffer(size);
        const std::vector<float> samples = pattern(count, 21);
        std::vector<std::atomic<int>> written(count);
        starbench::detail::write_buffer(
            buffer, offset, count, [&](std::size_t first, std::span<float> part) {
                std::memcpy(part.data(), samples.data() + first, part.size_bytes());
                for (std::size_t i = first; i < first + part.size(); ++i) {
                    ++written[i];
                }
            });
        CHECK(std::all_of(written.begin(), written.end(), [](const auto& n) { return n == 1; }));
        std::vector<float> back(count);
        std::vector<std::atomic<int>> read(count);
        starbench::detail::read_buffer(
            buffer, offset, count, [&](std::size_t first, std::span<const float> part) {
                std::memcpy(back.data() + first, part.data(), part.size_bytes());
                for (std::size_t i = first; i < first + part.size(); ++i) {
                    ++read[i];
                }
            });
        CHECK(std::all_of(read.begin(), read.end(), [](const auto& n) { return n == 1; }));
        CHECK(same_bits(back, samples));

        // An exception of the source or the sink reaches the caller, and the device stays usable.
        const auto failing = [](std::size_t first, std::span<float> /*part*/) {
            if (first > 0) {
                throw std::runtime_error("source failed");
            }
        };
        CHECK_THROWS_AS(starbench::detail::write_buffer(buffer, 0, size, failing),
                        std::runtime_error);
        CHECK_THROWS_AS(starbench::detail::write_buffer(buffer, 1, size, failing),
                        std::out_of_range);
        buffer.write(0, std::vector<float>(size, 2.0F));
        std::vector<float> all(size);
        buffer.read(0, all);
        CHECK(all == std::vector<float>(size, 2.0F));
    });
}

TEST_CASE("buffers, kernels and devices are created and destroyed many times", "[gpu]") {
    on_each_device([](GpuDevice& device) {
        std::mt19937 generator(3);
        std::uniform_int_distribution<std::size_t> sizes(1, 300'000);
        for (int round = 0; round < 200; ++round) {
            const std::size_t size = sizes(generator);
            GpuBuffer buffer = device.create_buffer(size);
            const std::vector<float> samples = pattern(size, static_cast<std::uint32_t>(round));
            buffer.write(0, samples);
            std::vector<float> back(size);
            buffer.read(0, back);
            if (!same_bits(back, samples)) {
                FAIL("round " << round << ": the samples changed");
            }
            const GpuKernel kernel = device.create_kernel("scale", scale_source);
        }
        CHECK(device.compiled_kernel_count() == 1);

        for (int round = 0; round < 5; ++round) {
            ValidationMessages messages;
            {
                GpuDevice again = open_test_device(device.info().index, messages);
                GpuBuffer buffer = again.create_buffer(1000);
                const GpuKernel kernel = again.create_kernel("scale", scale_source);
                buffer.write(0, std::vector<float>(1000, 1.0F));
                scale(kernel, buffer, 1.0F, 1.0F);
            }
            messages.check_none();
        }
    });
}
