// SPDX-License-Identifier: GPL-3.0-or-later

// dynamic_range_compression on a GPU device against the CPU reference. With the whole image on
// the device, everything but the power y^(1 - overdrive), the cube root and the transfer
// function of sRGB (Lightness, Preserve hue, the lightness mask in RGB, which weights by the
// pixel's L*) and the hue of Preserve hue is computed with the
// CPU's operations in the CPU's order: without them the result must have the CPU's bits (any NaN
// for NaN); with them it must lie within the declared tolerance of 2e-7. Plane by plane, only
// the sums J are computed on the device, bit for bit, and the result must always be the CPU's.
// The tests run every case of the NumPy reference (tests/dynamic_range_compression_test.cpp) and
// harder images: large areas close to white, pure white cores, steep stars, faint gradients with
// little noise, 8 and 10 layers, several iterations with and without inverting, overdrive, the
// lightness mask, both midtones balances, the amount, both ringing corrections (within and beyond
// 0..1), every colour mode, NaN and infinities, and images smaller than the reach of the
// smoothing. The medians found on the device must be those of range_statistics, and the upper
// middle values those of finite_sample_at_rank, on awkward samples. The choice between the two
// ways and the CPU follows
// the memory of the device; a device without 64-bit floating point (faked with
// GpuDeviceOptions::float64) and a device whose largest buffer cannot hold a plane give the CPU
// result and say so in a message. With the median smoothing the result must have the CPU's bits
// with every setting, along both ways and where the planes stay on the CPU and the device
// computes single medians (multiscale/median_device.h); its last tests cover the settings, special
// values, memory, cancellation and a device that cannot take the medians. They run on every usable
// device with validation (see test_support.h).

#include "dynamic_range_compression_reference.h"
#include "near_grey_images.h"
#include "test_support.h"

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "gpu/median.h"
#include "multiscale/median_device.h"
#include "processes/dynamic_range_compression_device.h"
#include "statistics_range.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuBuffer;
using starbench::GpuDevice;
using starbench::GpuDeviceInfo;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::DynamicRangeCompressionPath;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;
namespace reference = starbench::test::compression_reference;

namespace {

/// The declared tolerance, which the cases with the power, the cube root or the hue must meet.
constexpr double tolerance = 2e-7;

const Process& compression() {
    const Process* process = starbench::find_process("dynamic_range_compression");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters_with(const std::vector<std::pair<std::string, std::string>>& values) {
    ParameterSet set = compression().default_parameters();
    for (const auto& [identifier, text] : values) {
        set.set_from_text(identifier, text);
    }
    return set;
}

Image reference_image(std::string_view name) {
    for (const reference::Input& input : reference::inputs) {
        if (input.name == name) {
            Image image(input.width, input.height, input.channels);
            for (std::size_t i = 0; i < input.codes.size(); ++i) {
                image.samples()[i] = static_cast<float>(input.codes[i]) / 65536.0F;
            }
            return image;
        }
    }
    FAIL("no reference image " << name);
    return {};
}

ParameterSet case_parameters(const reference::Case& test) {
    ParameterSet set = compression().default_parameters();
    set.set("layers", test.layers);
    set.set("iterations", test.iterations);
    set.set("inverted_iterations", test.inverted_iterations);
    set.set("overdrive", test.overdrive);
    set.set("lightness_mask", test.lightness_mask);
    set.set("midtones", std::string(test.midtones));
    set.set("midtones_balance", test.midtones_balance);
    set.set("fine_ringing", test.fine_ringing);
    set.set("broad_ringing", test.broad_ringing);
    set.set("amount", test.amount);
    set.set("colour", std::string(test.colour));
    set.set("preserve_hue", test.preserve_hue);
    set.set("smoothing", std::string(test.smoothing));
    return set;
}

/// How two results differ: the samples whose bits differ (NaN matches any NaN), and the largest
/// difference; a NaN against a number counts as infinitely different.
struct Comparison {
    std::size_t differing = 0;
    double largest = 0.0;
};

Comparison compare(const Image& cpu, const Image& gpu) {
    REQUIRE(cpu.width() == gpu.width());
    REQUIRE(cpu.height() == gpu.height());
    REQUIRE(cpu.channels() == gpu.channels());
    CHECK(cpu.metadata() == gpu.metadata());
    Comparison result;
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        const bool same = std::isnan(a)
                              ? std::isnan(b)
                              : std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
        if (same) {
            continue;
        }
        if (result.differing < 5) {
            UNSCOPED_INFO("sample " << i << ": CPU " << a << ", GPU " << b);
        }
        ++result.differing;
        const double difference = std::isnan(a) || std::isnan(b)
                                      ? std::numeric_limits<double>::infinity()
                                      : std::abs(static_cast<double>(a) - static_cast<double>(b));
        result.largest = std::max(result.largest, difference);
    }
    return result;
}

/// The context of a run on the device that collects the messages.
ExecutionContext device_context(GpuDevice& device, std::vector<std::string>* messages,
                                std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    if (messages != nullptr) {
        context.messages = [messages](std::string_view message) {
            messages->emplace_back(message);
        };
    }
    return context;
}

/// The result on the device as the process chooses its way, with the messages it reported.
Image on_gpu(const Image& input, const ParameterSet& parameters, GpuDevice& device,
             std::vector<std::string>* messages = nullptr, std::size_t max_tile_pixels = 0) {
    Image result = input;
    compression().apply(result, parameters, device_context(device, messages, max_tile_pixels));
    return result;
}

/// The result on the device along a way.
Image on_path(const Image& input, const ParameterSet& parameters, GpuDevice& device,
              DynamicRangeCompressionPath path) {
    std::vector<std::string> messages;
    Image result = starbench::detail::dynamic_range_compression_on_device(
        input, parameters, device_context(device, &messages), path);
    CHECK(messages.empty());
    return result;
}

Image on_cpu(const Image& input, const ParameterSet& parameters) {
    Image result = input;
    compression().apply(result, parameters);
    return result;
}

/// Whether the device computes everything of these settings for this image with the CPU's
/// operations: no power other than y^1 and y^0, no Lightness, no Preserve hue and no lightness
/// mask in RGB (whose weights are L* of the pixel).
bool exact_on_device(const Image& input, const ParameterSet& parameters) {
    const double overdrive = parameters.real("overdrive");
    if (overdrive != 0.0 && overdrive != 1.0) {
        return false;
    }
    if (input.channels() != 3) {
        return true;
    }
    const std::string& colour = parameters.choice("colour");
    return colour == "intensity" || (colour == "rgb" && !parameters.boolean("preserve_hue") &&
                                     !parameters.boolean("lightness_mask"));
}

/// What the process says about its median smoothing on the device: nothing where the device
/// computes medians, or where the settings have none for it, and otherwise why it does not.
std::vector<std::string> median_messages(const Image& input, const ParameterSet& parameters,
                                         GpuDevice& device) {
    if (!compression().computes_on_gpu(parameters)) {
        return {};
    }
    const starbench::detail::DeviceMedian medians(
        device_context(device, nullptr), {.width = input.width(), .height = input.height()});
    if (medians.refusal().empty()) {
        return {};
    }
    return {"Dynamic Range Compression ran on the processor: " + medians.refusal()};
}

/// Checks the result on the device against the CPU's: as the process chooses its way (the whole
/// image for the images of these tests), bit for bit or within the tolerance, without a
/// message; and plane by plane, bit for bit. With the median smoothing always bit for bit.
void check(const Image& input, const ParameterSet& parameters, GpuDevice& device) {
    const Image cpu = on_cpu(input, parameters);
    std::vector<std::string> messages;
    if (parameters.choice("smoothing") == "median") {
        const std::vector<std::string> expected = median_messages(input, parameters, device);
        CHECK(compare(cpu, on_gpu(input, parameters, device, &messages)).differing == 0);
        CHECK(messages == expected);
        for (const auto path : {DynamicRangeCompressionPath::whole_image,
                                DynamicRangeCompressionPath::plane_by_plane}) {
            messages.clear();
            CHECK(compare(cpu, starbench::detail::dynamic_range_compression_on_device(
                                   input, parameters, device_context(device, &messages), path))
                      .differing == 0);
            CHECK(messages == expected);
        }
        return;
    }
    const Comparison whole = compare(cpu, on_gpu(input, parameters, device, &messages));
    CHECK(messages.empty());
    if (exact_on_device(input, parameters)) {
        CHECK(whole.differing == 0);
    } else {
        CHECK(whole.largest <= tolerance);
    }
    INFO("plane by plane");
    CHECK(compare(cpu,
                  on_path(input, parameters, device, DynamicRangeCompressionPath::plane_by_plane))
              .differing == 0);
}

double gaussian(double x, double y, double cx, double cy, double sx, double sy) {
    const double dx = (x - cx) / sx;
    const double dy = (y - cy) / sy;
    return std::exp(-0.5 * (dx * dx + dy * dy));
}

/// Coloured blobs on a dark sky, 96 x 80 pixels, with grey pixels among them: every fourth pixel
/// of every fourth row is grey, one in seven of these pure white. The pixels two further on are
/// grey but for red, which is one step of a 16-bit image brighter.
Image greys_in_colour() {
    Image image(96, 80, 3);
    std::mt19937 generator(21);
    std::uniform_real_distribution<float> level(0.02F, 0.98F);
    const auto blob = [](double x, double y, double cx, double cy, double s) {
        return std::exp(-0.5 * ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (s * s));
    };
    std::size_t greys = 0;
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const auto fx = static_cast<double>(x);
            const auto fy = static_cast<double>(y);
            image.at(x, y, 0) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 25.0, 30.0, 12.0));
            image.at(x, y, 1) = static_cast<float>(0.1 + 0.7 * blob(fx, fy, 60.0, 25.0, 10.0));
            image.at(x, y, 2) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 50.0, 58.0, 14.0));
            const bool grey = x % 4 == 0 && y % 4 == 0;
            if (grey || (x % 4 == 2 && y % 4 == 2)) {
                const float value = grey && ++greys % 7 == 0 ? 1.0F : level(generator);
                for (std::size_t c = 0; c < 3; ++c) {
                    image.at(x, y, c) = value;
                }
                if (!grey) {
                    image.at(x, y, 0) += 1.0F / 65535.0F;
                }
            }
        }
    }
    return image;
}

/// A large galaxy core close to white, flat at 0.9995 with little noise where it is brightest,
/// with a pure white nucleus, on a faint gradient with little noise, with steep stars, one of
/// them clipped to white. Colour: the channels differ a little.
Image hard_image(std::size_t channels) {
    constexpr std::size_t width = 211;
    constexpr std::size_t height = 157;
    std::mt19937 generator(31);
    std::normal_distribution<double> noise(0.0, 1.0);
    Image image(width, height, channels);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            const double core = gaussian(fx, fy, 105.0, 78.0, 32.0, 24.0);
            double v = 0.05 + 0.1 * fx / 210.0 + 1e-4 * noise(generator) + 0.94 * core;
            if (core > 0.9) {
                v = 0.9995 + 1e-5 * noise(generator);
            }
            if (x >= 100 && x < 106 && y >= 74 && y < 80) {
                v = 1.0;
            }
            for (const auto& [cx, cy] : {std::pair{20.0, 15.0}, std::pair{180.0, 130.0},
                                         std::pair{45.0, 120.0}, std::pair{170.0, 30.0}}) {
                v += 1.2 * gaussian(fx, fy, cx, cy, 0.6, 0.6);
            }
            for (std::size_t c = 0; c < channels; ++c) {
                const double tint =
                    c == 0 ? v : (c == 1 ? 0.97 * v + 0.02 : 0.9 * std::pow(v, 1.3));
                image.plane(c)[y * width + x] = static_cast<float>(std::clamp(tint, 0.0, 1.0));
            }
        }
    }
    return image;
}

/// A device description for the choice of the way, with memory and largest buffer in bytes.
GpuDeviceInfo device_with(std::uint64_t memory, std::uint64_t largest_buffer, bool float64 = true) {
    GpuDeviceInfo info;
    info.name = "Test Device";
    info.device_local_memory = memory;
    info.max_buffer_size = largest_buffer;
    info.max_work_groups = {65535, 65535, 65535};
    info.float64 = float64;
    return info;
}

/// The median that device_median finds for the planes, put into buffers of the device, or with
/// upper the value of device_upper_median. Checks what device_finite_count counts there.
double median_on(GpuDevice& device, const std::vector<std::vector<float>>& planes,
                 bool upper = false) {
    std::vector<GpuBuffer> buffers;
    for (const auto& plane : planes) {
        buffers.push_back(device.create_buffer(plane.size()));
        buffers.back().write(0, plane);
    }
    std::vector<GpuBuffer*> pointers;
    for (GpuBuffer& buffer : buffers) {
        pointers.push_back(&buffer);
    }
    std::uint64_t finite = 0;
    for (const auto& plane : planes) {
        finite += static_cast<std::uint64_t>(
            std::count_if(plane.begin(), plane.end(), [](float v) { return std::isfinite(v); }));
    }
    CHECK(starbench::detail::device_finite_count(device, pointers, planes.front().size(), {}) ==
          finite);
    return upper
               ? starbench::detail::device_upper_median(device, pointers, planes.front().size(), {})
               : starbench::detail::device_median(device, pointers, planes.front().size(), {});
}

/// The median of range_statistics for all samples of the planes together, or with upper the
/// finite sample at rank n / 2 of the n finite samples.
double reference_median(const std::vector<std::vector<float>>& planes, bool upper = false) {
    std::vector<float> all;
    for (const auto& plane : planes) {
        all.insert(all.end(), plane.begin(), plane.end());
    }
    if (upper) {
        const std::size_t n = starbench::detail::finite_count(all, {});
        return n == 0 ? std::numeric_limits<double>::quiet_NaN()
                      : starbench::detail::finite_sample_at_rank(all, n, n / 2, {});
    }
    return starbench::detail::range_statistics(all, -std::numeric_limits<float>::max(),
                                               std::numeric_limits<float>::max(), {})
        .median;
}

/// 48 x 48 pixels with a white area in the middle wider than the first discs and kernels, which
/// keeps the greatest sum, on a falling slope; only the first of three channels is white. In a pass
/// the midtones balance can put its 1 a rounding error above 1 (the manual midtone 0.078 does);
/// inverted that is below 0, which has no power between 0 and 1.
Image white_core(std::size_t channels) {
    Image image(48, 48, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const double height = 0.8 - 0.1 * static_cast<double>(c);
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                const double dx = static_cast<double>(x) - 24.0;
                const double dy = static_cast<double>(y) - 24.0;
                const double square = dx * dx + dy * dy;
                const bool white = c == 0 && square < 324.0;
                image.at(x, y, c) =
                    white ? 1.0F : static_cast<float>(0.1 + height * std::exp(-square / 300.0));
            }
        }
    }
    return image;
}

/// The settings under which an iteration loses the white samples of white_core.
std::vector<std::pair<std::string, std::string>> losing_white() {
    return {{"layers", "4"},
            {"iterations", "3"},
            {"overdrive", "0.5"},
            {"midtones", "manual"},
            {"midtones_balance", "0.078"}};
}

} // namespace

TEST_CASE("dynamic_range_compression declares its GPU tolerance",
          "[dynamic_range_compression][gpu]") {
    REQUIRE(compression().declaration().gpu.has_value());
    CHECK(compression().declaration().gpu->tolerance == tolerance);
    CHECK_FALSE(compression().declaration().fast_gpu.has_value());
}

TEST_CASE("dynamic_range_compression on the GPU matches the CPU on the reference cases",
          "[dynamic_range_compression][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        REQUIRE(device.info().float64);
        for (const reference::Case& test : reference::cases) {
            CAPTURE(std::string(test.name));
            check(reference_image(test.input), case_parameters(test), device);
        }
    });
}

TEST_CASE("dynamic_range_compression on the GPU matches the CPU on hard images",
          "[dynamic_range_compression][gpu]") {
    const std::vector<std::vector<std::pair<std::string, std::string>>> mono_settings{
        {},
        {{"layers", "2"}, {"midtones", "none"}},
        {{"layers", "8"}},
        {{"layers", "10"}, {"midtones", "none"}},
        {{"layers", "10"}, {"iterations", "3"}},
        {{"iterations", "3"}, {"inverted_iterations", "false"}},
        {{"iterations", "4"}, {"lightness_mask", "true"}, {"overdrive", "0.37"}},
        {{"overdrive", "0.5"}},
        {{"overdrive", "1"}, {"midtones", "manual"}, {"midtones_balance", "0.2"}},
        {{"lightness_mask", "true"}, {"amount", "0.6"}},
        {{"iterations", "2"},
         {"lightness_mask", "true"},
         {"midtones", "manual"},
         {"midtones_balance", "0.35"}},
        {{"fine_ringing", "0.02"}, {"broad_ringing", "0.3"}},
        {{"fine_ringing", "0.4"}, {"layers", "4"}, {"midtones", "none"}},
        {{"broad_ringing", "1"}, {"iterations", "2"}, {"midtones", "manual"}},
        {{"broad_ringing", "0.5"}, {"layers", "7"}, {"overdrive", "0.3"}},
    };
    const std::vector<std::vector<std::pair<std::string, std::string>>> colour_settings{
        {},
        {{"midtones", "none"}, {"layers", "9"}},
        {{"overdrive", "0.6"}, {"iterations", "2"}},
        {{"preserve_hue", "true"}, {"layers", "10"}, {"iterations", "2"}},
        {{"preserve_hue", "true"}, {"overdrive", "0.3"}, {"midtones", "manual"}},
        {{"colour", "lightness"}},
        {{"colour", "lightness"}, {"iterations", "3"}, {"overdrive", "0.25"}},
        {{"colour", "lightness"}, {"lightness_mask", "true"}, {"amount", "0.7"}},
        {{"colour", "intensity"}, {"lightness_mask", "true"}},
        {{"colour", "intensity"}, {"layers", "8"}, {"midtones", "manual"}},
        {{"colour", "intensity"}, {"overdrive", "0.45"}, {"iterations", "2"}},
        {{"fine_ringing", "0.03"}, {"broad_ringing", "0.25"}, {"layers", "5"}},
        {{"preserve_hue", "true"}, {"fine_ringing", "0.01"}, {"broad_ringing", "0.6"}},
        {{"colour", "lightness"}, {"fine_ringing", "0.02"}, {"broad_ringing", "0.4"}},
        {{"colour", "intensity"}, {"fine_ringing", "0.3"}, {"broad_ringing", "1"}},
        // The lightness mask of red, green and blue, weighted by the pixel's L*.
        {{"lightness_mask", "true"}, {"iterations", "3"}},
        {{"lightness_mask", "true"}, {"iterations", "2"}, {"midtones", "manual"}},
        {{"lightness_mask", "true"},
         {"overdrive", "1"},
         {"inverted_iterations", "false"},
         {"iterations", "2"}},
        {{"lightness_mask", "true"},
         {"preserve_hue", "true"},
         {"fine_ringing", "0.02"},
         {"broad_ringing", "0.3"}},
    };
    const Image mono = hard_image(1);
    const Image colour = hard_image(3);
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& values : mono_settings) {
            const ParameterSet set = parameters_with(values);
            CAPTURE(set.to_text("layers"), set.to_text("iterations"), set.to_text("overdrive"));
            check(mono, set, device);
        }
        for (const auto& values : colour_settings) {
            const ParameterSet set = parameters_with(values);
            CAPTURE(set.to_text("colour"), set.to_text("preserve_hue"), set.to_text("layers"),
                    set.to_text("iterations"), set.to_text("overdrive"));
            check(colour, set, device);
        }
    });
}

TEST_CASE("dynamic_range_compression on the GPU keeps greys grey as the CPU does",
          "[dynamic_range_compression][gpu]") {
    // Grey, white and next to grey pixels, whose hue is nothing but rounding or little more, and
    // pixels whose colour fades with their distance from grey.
    const std::array<Image, 3> images{greys_in_colour(), starbench::test::off_grey_pixels(),
                                      starbench::test::near_grey_core()};
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& values : std::vector<std::vector<std::pair<std::string, std::string>>>{
                 {{"preserve_hue", "true"}},
                 {{"preserve_hue", "true"}, {"layers", "4"}, {"iterations", "2"}},
                 {{"preserve_hue", "true"}, {"overdrive", "0.3"}, {"amount", "0.7"}}}) {
            const ParameterSet set = parameters_with(values);
            for (const Image& image : images) {
                CAPTURE(image.width(), image.height(), set.to_text("layers"),
                        set.to_text("overdrive"));
                check(image, set, device);
            }
        }
    });
}

TEST_CASE("dynamic_range_compression on the GPU keeps special values as the CPU does",
          "[dynamic_range_compression][gpu]") {
    Image colour = reference_image("colour");
    colour.plane(1)[100] = std::numeric_limits<float>::quiet_NaN();
    colour.plane(0)[300] = std::numeric_limits<float>::infinity();
    colour.plane(2)[301] = -std::numeric_limits<float>::infinity();
    colour.plane(0)[40] = 1.7F;
    colour.plane(2)[200] = -0.3F;
    colour.plane(1)[220] = -0.0F;
    colour.plane(0)[221] = 1e-40F;
    Image varied = starbench::test::varied_image(301, 257, 3, 9);
    starbench::test::add_special_values(varied, 4);
    Image mono = hard_image(1);
    starbench::test::add_special_values(mono, 7);
    Image four = starbench::test::varied_image(67, 45, 4, 2);
    starbench::test::add_special_values(four, 3);
    // More planes than the smoothing leaves free for the results of the automatic balance.
    Image six = starbench::test::varied_image(140, 133, 6, 5);
    starbench::test::add_special_values(six, 6);
    on_each_float64_way([&](GpuDevice& device) {
        for (const char* mode : {"rgb", "lightness", "intensity"}) {
            CAPTURE(mode);
            for (const auto& set :
                 {parameters_with({{"colour", mode}}),
                  parameters_with({{"colour", mode}, {"iterations", "2"}, {"layers", "7"}}),
                  parameters_with({{"colour", mode}, {"preserve_hue", "true"}}),
                  parameters_with({{"colour", mode}, {"overdrive", "0.4"}}),
                  parameters_with(
                      {{"colour", mode}, {"lightness_mask", "true"}, {"iterations", "2"}}),
                  parameters_with(
                      {{"colour", mode}, {"fine_ringing", "0.05"}, {"broad_ringing", "0.5"}})}) {
                CAPTURE(set.to_text("preserve_hue"), set.to_text("overdrive"));
                check(colour, set, device);
                check(varied, set, device);
            }
        }
        check(mono, parameters_with({{"layers", "10"}, {"iterations", "3"}}), device);
        check(mono, parameters_with({{"fine_ringing", "0.02"}, {"broad_ringing", "0.4"}}), device);
        check(four, parameters_with({{"iterations", "2"}}), device);
        check(four, parameters_with({{"fine_ringing", "0.1"}, {"broad_ringing", "0.2"}}), device);
        check(six, parameters_with({{"layers", "5"}, {"iterations", "3"}}), device);
        check(six, parameters_with({{"iterations", "2"}, {"lightness_mask", "true"}}), device);
    });
}

TEST_CASE("dynamic_range_compression on the GPU handles images smaller than the reach",
          "[dynamic_range_compression][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        for (const auto& [width, height, channels] :
             {std::tuple{1, 1, 1}, std::tuple{5, 7, 1}, std::tuple{2, 3, 3}, std::tuple{3, 129, 1},
              std::tuple{130, 2, 3}, std::tuple{65, 64, 1}, std::tuple{1, 1, 3}}) {
            CAPTURE(width, height, channels);
            const Image image = starbench::test::varied_image(
                static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                static_cast<std::size_t>(channels), 3);
            for (const char* layers : {"2", "6", "10"}) {
                check(image, parameters_with({{"layers", layers}, {"iterations", "2"}}), device);
                check(image,
                      parameters_with(
                          {{"layers", layers}, {"fine_ringing", "0.05"}, {"broad_ringing", "0.5"}}),
                      device);
            }
            if (channels == 3) {
                check(image, parameters_with({{"colour", "lightness"}}), device);
                check(image, parameters_with({{"colour", "intensity"}}), device);
            }
        }
    });
}

TEST_CASE("dynamic_range_compression on the GPU does not depend on the tile size",
          "[dynamic_range_compression][gpu]") {
    // The process works on whole planes; a tile limit, even one far below the reach of the
    // smoothing, changes nothing.
    const Image image = hard_image(3);
    const ParameterSet set = parameters_with({{"layers", "8"}});
    on_each_float64_way([&](GpuDevice& device) {
        const Image whole = on_gpu(image, set, device);
        for (const std::size_t limit : {std::size_t{1}, std::size_t{4096}}) {
            CAPTURE(limit);
            CHECK(compare(whole, on_gpu(image, set, device, nullptr, limit)).differing == 0);
        }
    });
}

TEST_CASE("the medians of samples on the GPU are those of the CPU",
          "[dynamic_range_compression][gpu]") {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    constexpr float smallest = std::numeric_limits<float>::denorm_min();
    constexpr float largest = std::numeric_limits<float>::max();
    std::vector<std::vector<std::vector<float>>> cases{
        {{0.5F}},
        {{0.25F, 0.75F}},
        {{0.75F, 0.25F, 0.5F}},
        {{nan}},
        {{nan, infinity, -infinity}},
        {{nan, 0.3F, infinity}},
        {{0.0F, -0.0F}},
        {{-0.0F, 0.0F, -0.0F, 0.0F}},
        {{smallest, -smallest, 0.0F, 1e-40F}},
        {{-2.0F, -1.0F, -3.0F, -0.5F}},
        {{0.1F, 0.1F, 0.1F, 0.1F, 0.1F, 0.1F}},
        {{0.1F, 0.1F, 0.1F, 0.2F, 0.2F, 0.2F}},
        {{0.1F, 0.1F, 0.2F}, {0.2F, nan, 0.3F}},
        {{1.0F, 1.0F}, {nan, nan}, {0.0F, 0.0F}},
        {{largest, -largest}},
        // Two middle samples that share all but their last bit.
        {{std::nextafter(0.5F, 1.0F), 0.5F, 0.4F, 0.6F}},
    };
    // Many samples, most of them equal, with NaN and infinities among them, in three planes.
    std::mt19937 generator(12);
    std::uniform_real_distribution<float> uniform(-1.0F, 2.0F);
    std::uniform_int_distribution<int> kind(0, 3);
    std::vector<std::vector<float>> many(3, std::vector<float>(100003));
    for (auto& plane : many) {
        for (float& sample : plane) {
            const int k = kind(generator);
            sample = k == 0 ? 0.25F : (k == 1 ? uniform(generator) : 0.5F);
        }
        plane[17] = nan;
        plane[99] = infinity;
    }
    cases.push_back(many);
    // An even number whose two middle samples differ: half 0.25, half 0.5.
    std::vector<std::vector<float>> halves(2, std::vector<float>(5000, 0.25F));
    std::fill(halves[1].begin(), halves[1].end(), 0.5F);
    cases.push_back(halves);
    on_each_device([&](GpuDevice& device) {
        for (std::size_t i = 0; i < cases.size(); ++i) {
            for (const bool upper : {false, true}) {
                CAPTURE(i, upper);
                const double expected = reference_median(cases[i], upper);
                const double found = median_on(device, cases[i], upper);
                if (std::isnan(expected)) {
                    CHECK(std::isnan(found));
                } else {
                    CHECK(std::bit_cast<std::uint64_t>(found) ==
                          std::bit_cast<std::uint64_t>(expected));
                }
            }
        }
    });
}

TEST_CASE("dynamic_range_compression gives the same result both ways on a GPU device",
          "[dynamic_range_compression][gpu]") {
    const Image mono = hard_image(1);
    Image colour = hard_image(3);
    colour.plane(2)[500] = std::numeric_limits<float>::quiet_NaN();
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& values : std::vector<std::vector<std::pair<std::string, std::string>>>{
                 {}, {{"layers", "9"}, {"iterations", "3"}}, {{"colour", "intensity"}}}) {
            const ParameterSet set = parameters_with(values);
            for (const Image* image : std::array<const Image*, 2>{&mono, &colour}) {
                const Image cpu = on_cpu(*image, set);
                const Image whole =
                    on_path(*image, set, device, DynamicRangeCompressionPath::whole_image);
                const Image planes =
                    on_path(*image, set, device, DynamicRangeCompressionPath::plane_by_plane);
                CHECK(compare(cpu, whole).differing == 0);
                CHECK(compare(cpu, planes).differing == 0);
                CHECK(compare(whole, planes).differing == 0);
            }
        }
    });
}

TEST_CASE("dynamic_range_compression leaves out samples that a pass loses on a GPU device",
          "[dynamic_range_compression][gpu]") {
    const Image mono = white_core(1);
    const Image colour = white_core(3);
    // White in all channels, for the settings that treat one plane made of the three.
    Image grey(mono.width(), mono.height(), 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy_n(mono.samples().begin(), mono.sample_count(), grey.plane(c).begin());
    }
    // Nothing white, and a black border as aligning leaves it: its inverse is white.
    Image border = mono;
    for (std::size_t y = 0; y < border.height(); ++y) {
        for (std::size_t x = 0; x < border.width(); ++x) {
            float& sample = border.plane(0)[y * border.width() + x];
            sample = x < 12 || y < 12 ? 0.0F : 0.8F * sample;
        }
    }
    // With a sample without a value the device has the buffers to leave out others as well.
    Image hole = colour;
    hole.plane(1)[100] = std::numeric_limits<float>::quiet_NaN();
    const auto losing_with = [](const std::vector<std::pair<std::string, std::string>>& more) {
        std::vector<std::pair<std::string, std::string>> values = losing_white();
        values.insert(values.end(), more.begin(), more.end());
        return parameters_with(values);
    };
    on_each_float64_way([&](GpuDevice& device) {
        for (const Image* image : std::array<const Image*, 3>{&mono, &colour, &hole}) {
            check(*image, losing_with({}), device);
            // Lost in the last pass: the image keeps its samples there.
            check(*image, losing_with({{"iterations", "2"}, {"overdrive", "0.95"}}), device);
            check(*image,
                  losing_with(
                      {{"iterations", "4"}, {"fine_ringing", "0.05"}, {"broad_ringing", "0.2"}}),
                  device);
        }
        check(colour, losing_with({{"lightness_mask", "true"}, {"overdrive", "0.1"}}), device);
        check(grey, losing_with({{"colour", "intensity"}}), device);
        check(grey, losing_with({{"colour", "lightness"}}), device);
        check(mono, losing_with({{"midtones", "automatic"}}), device);
        check(border, losing_with({}), device);
    });
}

TEST_CASE("dynamic_range_compression chooses its way on a GPU device by the memory it may take",
          "[dynamic_range_compression][gpu]") {
    using starbench::detail::dynamic_range_compression_device_bytes;
    using starbench::detail::dynamic_range_compression_path;
    constexpr auto whole = DynamicRangeCompressionPath::whole_image;
    constexpr auto planes = DynamicRangeCompressionPath::plane_by_plane;
    // Bytes per pixel with the whole image: the image (4 per channel), x and the floats of each
    // plane treated (12), the smoothing (32, with special values 48); and a few small buffers.
    constexpr std::uint64_t pixels = std::uint64_t{6000} * 4000;
    constexpr std::uint64_t small = 4 * (2 + 2 * 33 + 257);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 1, 1, false, whole) ==
          48 * pixels + small);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, false, whole) ==
          80 * pixels + small);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 1, false, whole) ==
          56 * pixels + small);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, true, whole) ==
          96 * pixels + small);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, false, planes) == 32 * pixels);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, true, planes) == 48 * pixels);

    constexpr std::uint64_t gib = std::uint64_t{1} << 30U;
    using starbench::detail::gpu_memory_allowance;
    // A card of 20 GiB whose driver reports free gib_free GiB (a reserve of 2 GiB stays), or one
    // of memory_gib GiB that does not report it (half of it).
    const auto card = [](double gib_free) {
        return gpu_memory_allowance(20 * gib, static_cast<std::uint64_t>(gib_free * gib));
    };
    const auto unreporting = [](std::uint64_t memory_gib) {
        return gpu_memory_allowance(memory_gib * gib, std::nullopt);
    };
    const auto path = [](const GpuDeviceInfo& info,
                         const starbench::detail::GpuMemoryAllowance& allowance,
                         std::size_t channels, std::size_t treated, bool special) {
        return dynamic_range_compression_path(info, allowance, 6000, 4000, channels, treated,
                                              special);
    };
    const auto way = [](const std::variant<DynamicRangeCompressionPath, std::string>& choice) {
        REQUIRE(std::holds_alternative<DynamicRangeCompressionPath>(choice));
        return std::get<DynamicRangeCompressionPath>(choice);
    };
    const GpuDeviceInfo info = device_with(20 * gib, 4 * gib);
    // 19 GiB free: everything fits.
    CHECK(way(path(info, card(19), 3, 3, true)) == whole);
    // 4 GiB free, 2 GiB for the process: the whole colour image (1.8 GiB) fits; with special
    // values (2.1 GiB) only plane by plane (1.1 GiB); in Lightness with special values (1.6 GiB)
    // whole.
    CHECK(way(path(info, card(4), 3, 3, false)) == whole);
    CHECK(way(path(info, card(4), 3, 3, true)) == planes);
    CHECK(way(path(info, card(4), 3, 1, true)) == whole);
    // 3 GiB free, 1 GiB for the process: the whole mono image (1.07 GiB) does not fit, plane by
    // plane (0.72 GiB) does; with special values (1.07 GiB) neither does.
    CHECK(way(path(info, card(3), 1, 1, false)) == planes);
    const auto too_small = path(info, card(3), 1, 1, true);
    REQUIRE(std::holds_alternative<std::string>(too_small));
    CHECK(std::get<std::string>(too_small) ==
          "Dynamic Range Compression ran on the processor: the GPU device Test Device had 3.0 GiB "
          "of memory free, of which a process may take 1.0 GiB, and an image of 6000 x 4000 "
          "pixels needs 1.1 GiB.");
    // Less free than the reserve: nothing fits.
    CHECK(std::holds_alternative<std::string>(path(info, card(1.5), 1, 1, false)));
    // Without a report of what is free, half of the memory: 4 GiB of 8 GiB hold the whole colour
    // image with special values; 1 GiB of 2 GiB neither way of the mono image with them.
    CHECK(way(path(device_with(8 * gib, 4 * gib), unreporting(8), 3, 3, true)) == whole);
    const auto unreported = path(device_with(2 * gib, 4 * gib), unreporting(2), 1, 1, true);
    REQUIRE(std::holds_alternative<std::string>(unreported));
    CHECK_THAT(std::get<std::string>(unreported),
               ContainsSubstring("has 2.0 GiB of memory and does not report how much is free, so "
                                 "a process may take half of it, 1.0 GiB, and an image of 6000 x "
                                 "4000 pixels needs 1.1 GiB."));
    // With medians what their kernels work in comes on top, along both paths: a colour image of
    // 1.8 GiB in the 2 GiB it may take no longer fits whole with 256 MiB more.
    constexpr std::uint64_t quarter = gib / 4;
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, false, whole, quarter) ==
          80 * pixels + small + quarter);
    CHECK(dynamic_range_compression_device_bytes(6000, 4000, 3, 3, false, planes, quarter) ==
          32 * pixels + quarter);
    CHECK(way(dynamic_range_compression_path(info, card(4), 6000, 4000, 3, 3, false, quarter)) ==
          planes);
    // A largest buffer below a plane of doubles (183 MiB).
    const auto narrow =
        path(device_with(20 * gib, 128 * (std::uint64_t{1} << 20U)), card(19), 3, 3, false);
    REQUIRE(std::holds_alternative<std::string>(narrow));
    CHECK_THAT(std::get<std::string>(narrow), ContainsSubstring("buffers of at most 128.0 MiB"));
    // No 64-bit floating point.
    const auto no_doubles = path(device_with(20 * gib, 4 * gib, false), card(19), 1, 1, false);
    REQUIRE(std::holds_alternative<std::string>(no_doubles));
    CHECK_THAT(std::get<std::string>(no_doubles), ContainsSubstring("64-bit floating point"));
}

TEST_CASE("dynamic_range_compression runs on the CPU where the device has too little memory free",
          "[dynamic_range_compression][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    const Image image = reference_image("colour");
    const ParameterSet set = parameters_with({{"iterations", "2"}});
    const Image cpu = on_cpu(image, set);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // Nothing free when the process decides: it says so and runs on the CPU.
        fix_gpu_memory_allowance(
            device, starbench::detail::gpu_memory_allowance(device.info().device_local_memory, 0));
        std::vector<std::string> full;
        const Image on_full = on_gpu(image, set, device, &full);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(compare(cpu, on_full).differing == 0);
        REQUIRE(full.size() == 1);
        CHECK_THAT(full.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(full.front(), ContainsSubstring(device.info().name));
        CHECK_THAT(full.front(),
                   ContainsSubstring("had 0 bytes of memory free, of which a process may take 0 "
                                     "bytes, and an image of"));
        // Enough free when it decides, but the driver refuses the buffers afterwards (another
        // program took the memory meanwhile): it runs on the CPU all the same.
        fix_gpu_memory_allowance(
            device, starbench::detail::gpu_memory_allowance(device.info().device_local_memory,
                                                            std::uint64_t{64} << 30U));
        fail_gpu_buffer_allocations(device, true);
        std::vector<std::string> refused;
        const Image after_refusal = on_gpu(image, set, device, &refused);
        fail_gpu_buffer_allocations(device, false);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(compare(cpu, after_refusal).differing == 0);
        REQUIRE(refused.size() == 1);
        CHECK_THAT(refused.front(), ContainsSubstring("Dynamic Range Compression ran on the "
                                                      "processor"));
        CHECK_THAT(refused.front(), ContainsSubstring("not enough free memory for a buffer"));
    });
}

TEST_CASE("dynamic_range_compression runs on the CPU on a device without 64-bit floats",
          "[dynamic_range_compression][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const Image image = reference_image("colour");
    const ParameterSet set = parameters_with({{"iterations", "2"}});
    const starbench::test::ValidationMessages validation;
    {
        starbench::GpuDeviceOptions options = validation.options();
        options.float64 = false;
        GpuDevice device = starbench::open_gpu_device(index, options);
        CHECK_FALSE(device.info().float64);
        std::vector<std::string> messages;
        const Image result = on_gpu(image, set, device, &messages);
        CHECK(compare(on_cpu(image, set), result).differing == 0);
        REQUIRE(messages.size() == 1);
        CHECK_THAT(messages.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(messages.front(), ContainsSubstring("64-bit floating point"));
        CHECK_THAT(messages.front(), ContainsSubstring(device.info().name));
        // Nothing was compiled for the device: the kernels need 64-bit floats.
        CHECK(device.compiled_kernel_count() == 0);
    }
    validation.check_none();
}

TEST_CASE("dynamic_range_compression runs on the CPU where a plane does not fit a buffer",
          "[dynamic_range_compression][gpu]") {
    on_each_device([](GpuDevice& device) {
        // A plane of doubles one sample larger than the largest buffer; only devices with small
        // buffers (such as lavapipe, 128 MiB) are tested, so that the image stays small enough.
        const std::uint64_t samples = device.info().max_buffer_size / sizeof(double) + 1;
        if (samples > (std::uint64_t{1} << 25U)) {
            return;
        }
        const std::size_t width = 4096;
        const auto height = static_cast<std::size_t>((samples + width - 1) / width);
        Image image = starbench::test::varied_image(width, height, 1, 5);
        const ParameterSet set = parameters_with({{"layers", "2"}, {"midtones", "none"}});
        std::vector<std::string> messages;
        const Image result = on_gpu(image, set, device, &messages);
        CHECK(compare(on_cpu(image, set), result).differing == 0);
        REQUIRE(messages.size() == 1);
        CHECK_THAT(messages.front(), ContainsSubstring("ran on the processor"));
        CHECK_THAT(messages.front(), ContainsSubstring("buffers of at most"));
    });
}

// --- The median smoothing -----------------------------------------------------------------------

namespace {

/// A run on the device with the record of where it was computed.
struct Run {
    Image image;
    bool device = false;
    bool processor = false;
    bool rising = false;
    std::vector<std::string> messages;
};

Run run_on(GpuDevice& device, const Image& input, const ParameterSet& parameters) {
    Run run;
    run.image = input;
    starbench::GpuUse use;
    ExecutionContext context = device_context(device, &run.messages);
    context.gpu.use = &use;
    std::vector<double> fractions;
    context.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
    compression().apply(run.image, parameters, context);
    run.rising = std::is_sorted(fractions.begin(), fractions.end());
    run.device = use.device.load();
    run.processor = use.processor.load();
    return run;
}

/// The settings with the median smoothing and these values.
ParameterSet medians_with(std::vector<std::pair<std::string, std::string>> values) {
    values.emplace_back("smoothing", "median");
    return parameters_with(values);
}

/// varied_image with a value in every sample: with medians the planes stay on the device then.
Image finite_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, channels, seed);
    std::replace_if(
        image.samples().begin(), image.samples().end(), [](float v) { return std::isnan(v); },
        0.25F);
    return image;
}

/// Whether the device computes the process with medians. One that has only the emulation of 64-bit
/// arithmetic is made to use it, as graphics cards are not; the process itself needs 64-bit floats.
bool takes_medians(GpuDevice& device) {
    if (!device.info().float64) {
        return false;
    }
    if (starbench::detail::float64_way(device,
                                       starbench::detail::Float64Arithmetic::without_division) ==
        starbench::detail::Float64Way::emulation) {
        starbench::detail::force_float64_emulation(device, true);
    }
    const starbench::detail::DeviceMedian medians(device_context(device, nullptr),
                                                  {.width = 40, .height = 40});
    if (!medians.refusal().empty()) {
        WARN("The device takes no medians: " << medians.refusal());
    }
    return medians.refusal().empty();
}

} // namespace

TEST_CASE("dynamic_range_compression with medians runs on the GPU with every setting",
          "[dynamic_range_compression][median][gpu]") {
    CHECK(compression().computes_on_gpu(compression().default_parameters()));
    CHECK(compression().computes_on_gpu(medians_with({})));
    CHECK(compression().computes_on_gpu(medians_with({{"layers", "2"}})));

    const Image mono = hard_image(1);
    const Image colour = hard_image(3);
    const std::vector<std::vector<std::pair<std::string, std::string>>> settings{
        {},
        {{"layers", "2"}},
        {{"layers", "4"}, {"midtones", "none"}},
        {{"layers", "3"}, {"broad_ringing", "0.4"}},
        {{"layers", "8"}},
        {{"layers", "9"}, {"broad_ringing", "0.2"}},
        {{"iterations", "3"}, {"layers", "5"}},
        {{"iterations", "2"}, {"inverted_iterations", "false"}, {"overdrive", "0.4"}},
        {{"fine_ringing", "0.05"}, {"broad_ringing", "0.3"}, {"iterations", "2"}},
        {{"lightness_mask", "true"}, {"amount", "0.7"}},
    };
    on_each_float64_way([&](GpuDevice& device) {
        if (!takes_medians(device)) {
            return;
        }
        const auto same = [&](const Image& image, const ParameterSet& set) {
            CAPTURE(image.channels(), set.to_text("layers"), set.to_text("iterations"),
                    set.to_text("broad_ringing"), set.to_text("colour"));
            const Image cpu = on_cpu(image, set);
            REQUIRE(compare(cpu, image).differing > 0);
            const Run run = run_on(device, image, set);
            CHECK(compare(cpu, run.image).differing == 0);
            CHECK(run.device);
            CHECK_FALSE(run.processor);
            CHECK(run.rising);
            CHECK(run.messages.empty());
        };
        for (const auto& values : settings) {
            same(mono, medians_with(values));
            same(colour, medians_with(values));
        }
        for (const char* mode : {"lightness", "intensity"}) {
            same(colour, medians_with({{"colour", mode}}));
        }
        same(colour, medians_with({{"preserve_hue", "true"}}));
        same(colour, medians_with({{"colour", "intensity"}, {"lightness_mask", "true"}}));
        // Samples without a value keep the planes on the CPU, and the device computes the medians
        // of radius 8 and more; with three layers there are none, and the CPU computes them all.
        Image holes = mono;
        holes.samples()[777] = std::numeric_limits<float>::quiet_NaN();
        same(holes, medians_with({}));
        const ParameterSet small = medians_with({{"layers", "3"}});
        const Run run = run_on(device, holes, small);
        CHECK(compare(on_cpu(holes, small), run.image).differing == 0);
        CHECK(run.processor);
        CHECK_FALSE(run.device);
        CHECK(run.messages.empty());
    });
}

TEST_CASE("dynamic_range_compression's medians on the GPU keep special values and small images",
          "[dynamic_range_compression][median][gpu]") {
    Image colour = hard_image(3);
    starbench::test::add_special_values(colour, 7);
    Image four = starbench::test::varied_image(67, 45, 4, 2);
    starbench::test::add_special_values(four, 3);
    on_each_float64_way([&](GpuDevice& device) {
        for (const char* mode : {"rgb", "lightness"}) {
            CAPTURE(mode);
            check(colour, medians_with({{"colour", mode}, {"iterations", "2"}}), device);
            check(colour,
                  medians_with(
                      {{"colour", mode}, {"fine_ringing", "0.05"}, {"broad_ringing", "0.5"}}),
                  device);
        }
        check(four, medians_with({{"layers", "8"}, {"broad_ringing", "0.2"}}), device);
        for (const auto& [width, height, channels] :
             {std::tuple{1, 1, 1}, std::tuple{5, 7, 1}, std::tuple{2, 3, 3}, std::tuple{3, 129, 1},
              std::tuple{65, 64, 1}}) {
            CAPTURE(width, height, channels);
            for (const auto& image_of : {&starbench::test::varied_image, &finite_image}) {
                check(
                    image_of(static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                             static_cast<std::size_t>(channels), 3),
                    medians_with({{"layers", "7"}, {"iterations", "2"}, {"broad_ringing", "0.5"}}),
                    device);
            }
        }
    });
}

TEST_CASE(
    "dynamic_range_compression's medians on the GPU leave out samples that an iteration loses",
    "[dynamic_range_compression][median][gpu]") {
    const Image white = white_core(1);
    // The sky is far below 1e-7, the greatest sum stands at the 2 x 2 squares a little brighter,
    // and the holes in the bright part have so low a sum that the sky's is next to 1 between
    // the two. The automatic midtone is 1 then, and the curve of the squares' 1 is 0 / 0.
    Image squares(96, 64, 1);
    for (std::size_t y = 0; y < squares.height(); ++y) {
        for (std::size_t x = 0; x < squares.width(); ++x) {
            const bool hole = (x - 60) % 12 == 6 && y % 12 == 6;
            const bool square = x >= 12 && x < 44 && y >= 12 && y < 52 && x % 3 != 0 && y % 3 != 0;
            squares.at(x, y, 0) = x >= 60 && !hole ? 0.9F : square ? 2.7e-6F : 1e-10F;
        }
    }
    const ParameterSet with_power = medians_with(losing_white());
    const ParameterSet without = medians_with({{"layers", "4"},
                                               {"iterations", "2"},
                                               {"overdrive", "1"},
                                               {"inverted_iterations", "false"}});
    // The iteration after the loss inverts the samples, those lost among them.
    const ParameterSet inverted =
        medians_with({{"layers", "4"}, {"iterations", "2"}, {"overdrive", "1"}});
    const ParameterSet weighted = medians_with(
        {{"layers", "4"}, {"iterations", "3"}, {"overdrive", "1"}, {"lightness_mask", "true"}});
    on_each_float64_way([&](GpuDevice& device) {
        if (!takes_medians(device)) {
            return;
        }
        for (const auto& [image, set] :
             {std::pair{&white, &with_power}, std::pair{&std::as_const(squares), &without},
              std::pair{&std::as_const(squares), &inverted},
              std::pair{&std::as_const(squares), &weighted}}) {
            CAPTURE(set->to_text("overdrive"), set->to_text("inverted_iterations"),
                    set->to_text("lightness_mask"));
            const Run run = run_on(device, *image, *set);
            CHECK(compare(on_cpu(*image, *set), run.image).differing == 0);
            CHECK(run.device);
            // The CPU computed the plane with the samples lost.
            CHECK(run.processor);
            CHECK(run.rising);
            CHECK(run.messages.empty());
        }
        // Samples lost in the last iteration: only the ringing corrections meet them, there.
        const ParameterSet corrected = medians_with({{"layers", "4"},
                                                     {"overdrive", "1"},
                                                     {"fine_ringing", "0.05"},
                                                     {"broad_ringing", "0.3"}});
        const Run run = run_on(device, squares, corrected);
        CHECK(compare(on_cpu(squares, corrected), run.image).differing == 0);
        CHECK(run.device);
        CHECK_FALSE(run.processor);
        CHECK(run.messages.empty());
    });
}

TEST_CASE("dynamic_range_compression starts again on the GPU where an iteration loses samples",
          "[dynamic_range_compression][gpu]") {
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    const Image image = white_core(1);
    const ParameterSet losing = parameters_with(losing_white());
    // The same work without a loss: this midtone keeps white at 1.
    ParameterSet keeping = losing;
    keeping.set_from_text("midtones_balance", "0.5");
    const Image cpu = on_cpu(image, losing);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const auto fractions_of = [&](const ParameterSet& set) {
            std::vector<double> fractions;
            ExecutionContext context = device_context(device, nullptr);
            context.progress = [&](double fraction) { fractions.push_back(fraction); };
            Image result = image;
            compression().apply(result, set, context);
            return fractions;
        };
        // The second start reports its progress as well, after that of the first.
        const std::vector<double> fractions = fractions_of(losing);
        CHECK(fractions.size() > fractions_of(keeping).size());
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        REQUIRE_FALSE(fractions.empty());
        CHECK(fractions.back() == 1.0);
        // Cancelled at every report but the last, so in both starts.
        for (std::size_t at = 1; at < fractions.size(); ++at) {
            CAPTURE(at);
            std::atomic<bool> cancel{false};
            std::size_t reports = 0;
            ExecutionContext context = device_context(device, nullptr);
            context.cancel = &cancel;
            context.progress = [&](double) { cancel = cancel || ++reports >= at; };
            Image cancelled = image;
            CHECK_THROWS_AS(compression().apply(cancelled, losing, context),
                            starbench::ProcessCancelled);
            CHECK(compare(image, cancelled).differing == 0);
            CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
        }
        // The second start takes no more memory than the first, whose buffers are gone by then.
        const std::shared_ptr<starbench::detail::GpuMemoryLedger> ledger =
            starbench::detail::memory_ledger(device);
        const auto most_memory = [&](const ParameterSet& set) {
            std::uint64_t most = 0;
            starbench::detail::watch_gpu_buffer_memory(
                device, [&] { most = std::max(most, ledger->allocated); });
            run_on(device, image, set);
            starbench::detail::watch_gpu_buffer_memory(device, {});
            return most;
        };
        const std::uint64_t most_without_loss = most_memory(keeping);
        CHECK(most_without_loss > 0);
        CHECK(most_memory(losing) <= most_without_loss);
        // So an allowance for the whole image alone is enough for the way with both.
        const std::uint64_t whole = starbench::detail::dynamic_range_compression_device_bytes(
            image.width(), image.height(), 1, 1, false, DynamicRangeCompressionPath::whole_image,
            0);
        const auto with_memory = [&](std::uint64_t bytes) {
            fix_gpu_memory_allowance(
                device, GpuMemoryAllowance{.bytes = bytes,
                                           .device_memory = device.info().device_local_memory,
                                           .free = std::nullopt});
            Run run = run_on(device, image, losing);
            fix_gpu_memory_allowance(device, std::nullopt);
            return run;
        };
        const Run fits = with_memory(whole);
        CHECK(compare(cpu, fits.image).differing == 0);
        CHECK(fits.device);
        CHECK_FALSE(fits.processor);
        CHECK(fits.messages.empty());
        // One plane at a time from the start: the CPU computes the sums after the loss.
        const Run planes = with_memory(whole - 1);
        CHECK(compare(cpu, planes.image).differing == 0);
        CHECK(planes.device);
        CHECK(planes.processor);
        CHECK(planes.messages.empty());
    });
}

TEST_CASE("dynamic_range_compression's medians on the GPU keep to the memory they may take",
          "[dynamic_range_compression][median][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    const Image image = finite_image(300, 400, 1, 8);
    const ParameterSet set = medians_with({{"iterations", "2"}, {"broad_ringing", "0.2"}});
    // Without a median of radius 8 or more: the device computes them only if the planes stay there.
    const ParameterSet few = medians_with({{"layers", "3"}});
    const Image cpu = on_cpu(image, set);
    on_each_device([&](GpuDevice& device) {
        if (!takes_medians(device)) {
            return;
        }
        const std::uint64_t memory = device.info().device_local_memory;
        const auto allow = [&](std::uint64_t bytes) {
            fix_gpu_memory_allowance(
                device,
                GpuMemoryAllowance{.bytes = bytes, .device_memory = memory, .free = std::nullopt});
        };
        // As in median_gpu_test.cpp: strips of the plane, no memory for one, and a device that
        // refuses the buffers it had reported free.
        allow(2'500'000);
        const Run strips = run_on(device, image, set);
        // One plane at a time, for which the whole image leaves too little.
        const std::uint64_t for_medians = starbench::detail::DevicePlaneMedian::bytes(
            {.width = image.width(), .height = image.height()}, 64);
        const auto needs = [&](DynamicRangeCompressionPath path, std::uint64_t median_bytes) {
            return starbench::detail::dynamic_range_compression_device_bytes(
                image.width(), image.height(), 1, 1, false, path, median_bytes);
        };
        constexpr auto whole_image = DynamicRangeCompressionPath::whole_image;
        constexpr auto plane_by_plane = DynamicRangeCompressionPath::plane_by_plane;
        allow(needs(whole_image, for_medians) - 1);
        const Run planes = run_on(device, image, set);
        allow(needs(plane_by_plane, for_medians) - 1);
        const Run single = run_on(device, image, set);
        allow(needs(plane_by_plane, 0));
        const Run few_planes = run_on(device, image, few);
        allow(needs(plane_by_plane, 0) - 1);
        const Run nothing = run_on(device, image, few);
        allow(100'000);
        const Run refused = run_on(device, image, set);
        allow(std::uint64_t{1} << 30U);
        fail_gpu_buffer_allocations(device, true);
        const Run failed = run_on(device, image, set);
        fail_gpu_buffer_allocations(device, false);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(compare(cpu, strips.image).differing == 0);
        CHECK(strips.device);
        CHECK_FALSE(strips.processor);
        CHECK(strips.messages.empty());
        for (const Run* run : {&planes, &single}) {
            CHECK(compare(cpu, run->image).differing == 0);
            CHECK(run->device);
            CHECK_FALSE(run->processor);
            CHECK(run->rising);
            CHECK(run->messages.empty());
        }
        const Image few_on_cpu = on_cpu(image, few);
        CHECK(compare(few_on_cpu, few_planes.image).differing == 0);
        CHECK(few_planes.device);
        CHECK_FALSE(few_planes.processor);
        CHECK(few_planes.messages.empty());
        CHECK(compare(few_on_cpu, nothing.image).differing == 0);
        CHECK(nothing.processor);
        CHECK_FALSE(nothing.device);
        REQUIRE(nothing.messages.size() == 1);
        CHECK_THAT(nothing.messages[0], ContainsSubstring("and an image of 300 x 400 pixels"));
        CHECK(compare(cpu, refused.image).differing == 0);
        CHECK(refused.processor);
        REQUIRE(refused.messages.size() == 1);
        CHECK_THAT(refused.messages[0],
                   ContainsSubstring("Dynamic Range Compression ran on the processor: the GPU "
                                     "device " +
                                     device.info().name + " has "));
        CHECK_THAT(refused.messages[0], ContainsSubstring("too little for the medians."));
        CHECK(compare(cpu, failed.image).differing == 0);
        CHECK(failed.processor);
        CHECK_FALSE(failed.device);
        CHECK(failed.rising);
        REQUIRE(failed.messages.size() == 1);
        CHECK_THAT(failed.messages[0],
                   ContainsSubstring("Dynamic Range Compression ran on the processor: "));
        CHECK_THAT(failed.messages[0], ContainsSubstring("not enough free memory for a buffer"));
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
    });
}

TEST_CASE("dynamic_range_compression with medians on the GPU stops when it is cancelled",
          "[dynamic_range_compression][median][gpu]") {
    const std::array<Image, 2> images{finite_image(300, 400, 1, 8),
                                      starbench::test::varied_image(300, 400, 1, 8)};
    const ParameterSet set = medians_with({{"broad_ringing", "0.2"}});
    on_each_device([&](GpuDevice& device) {
        if (!takes_medians(device)) {
            return;
        }
        for (const Image& image : images) {
            // In the sums, in the last median of theirs, and in the broad correction.
            for (const double at : {0.1, 0.5, 0.92}) {
                CAPTURE(at);
                std::atomic<bool> cancel{false};
                ExecutionContext context = device_context(device, nullptr);
                context.cancel = &cancel;
                context.progress = [&](double fraction) { cancel = cancel || fraction >= at; };
                Image cancelled = image;
                CHECK_THROWS_AS(compression().apply(cancelled, set, context),
                                starbench::ProcessCancelled);
                CHECK(compare(image, cancelled).differing == 0);
                CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
            }
        }
    });
}

TEST_CASE("dynamic_range_compression's medians run on the CPU on a device without 64-bit floats",
          "[dynamic_range_compression][median][gpu]") {
    const std::size_t index = starbench::test::device_under_test();
    const Image image = reference_image("colour");
    // With and without a median of radius 8 or more.
    const ParameterSet set = medians_with({{"iterations", "2"}});
    const ParameterSet few = medians_with({{"layers", "2"}});
    const starbench::test::ValidationMessages validation;
    {
        starbench::GpuDeviceOptions options = validation.options();
        options.float64 = false;
        GpuDevice device = starbench::open_gpu_device(index, options);
        for (const ParameterSet* parameters : {&set, &few}) {
            const Run run = run_on(device, image, *parameters);
            CHECK(compare(on_cpu(image, *parameters), run.image).differing == 0);
            CHECK(run.processor);
            CHECK_FALSE(run.device);
            REQUIRE(run.messages.size() == 1);
            CHECK(run.messages[0] ==
                  "Dynamic Range Compression ran on the processor: the GPU device " +
                      device.info().name +
                      " has no 64-bit floating point with rounding to nearest in its kernels, "
                      "which the medians need.");
        }
    }
    validation.check_none();
}
