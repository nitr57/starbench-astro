// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU implementation of the arcsinh stretch (processes/arcsinh_stretch.comp) against the CPU
// reference: the declared tolerance must hold for every setting of the colour treatment, for
// settings found from the image, for 1 to 4 channels, for small tiles and for special values.
// Images of more channels run on the processor and say so. Each test reports the largest
// difference it found. They run on every usable device with validation (see test_support.h).

#include "test_support.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::ParameterValue;
using starbench::Process;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;

namespace {

const Process& stretch() {
    const Process* process = starbench::find_process("arcsinh_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

double tolerance() {
    REQUIRE(stretch().declaration().gpu.has_value());
    return stretch().declaration().gpu->tolerance;
}

ParameterSet options(std::initializer_list<std::pair<const char*, ParameterValue>> values) {
    ParameterSet set = stretch().default_parameters();
    for (const auto& [identifier, value] : values) {
        set.set(identifier, value);
    }
    return set;
}

ParameterValue text(const char* value) { return ParameterValue{std::string(value)}; }

/// Settings that reach every branch of the kernel.
std::vector<ParameterSet> settings() {
    std::vector<ParameterSet> sets;
    for (const double strength : {0.001, 1.0, 100.0, 5000.0, 100000.0}) {
        for (const double black : {0.0, 0.01, 0.5, 0.99}) {
            for (const bool colour : {true, false}) {
                sets.push_back(options({{"strength", ParameterValue{strength}},
                                        {"black_point", ParameterValue{black}},
                                        {"keep_colour", ParameterValue{colour}}}));
            }
        }
    }
    for (const char* brightness : {"mean", "luminance"}) {
        for (const char* highlights : {"keep_colour", "white"}) {
            for (const double power : {1.0, 5.0, 20.0}) {
                for (const auto& [amount, falloff] :
                     {std::pair{1.0, 0.0}, std::pair{0.0, 0.0}, std::pair{0.4, 0.0},
                      std::pair{0.7, 0.5}, std::pair{1.0, 3.0}}) {
                    sets.push_back(options({{"strength", ParameterValue{250.0}},
                                            {"black_point", ParameterValue{0.002}},
                                            {"brightness", text(brightness)},
                                            {"highlights", text(highlights)},
                                            {"whitening_power", ParameterValue{power}},
                                            {"colour_keeping", ParameterValue{amount}},
                                            {"shadow_falloff", ParameterValue{falloff}}}));
                }
            }
        }
    }
    return sets;
}

/// Random samples over several orders of magnitude, with negatives, NaN, infinities and the
/// special values of add_special_values.
Image probe_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, channels, seed);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (float& sample : image.samples()) {
        const double draw = uniform(generator);
        if (draw < 0.3) {
            sample = static_cast<float>(std::pow(10.0, -8.0 * uniform(generator)));
        } else if (draw < 0.35) {
            sample = static_cast<float>(1.0 + 50.0 * uniform(generator));
        }
    }
    starbench::test::add_special_values(image, seed + 1);
    return image;
}

struct Comparison {
    double largest = 0.0;
    std::size_t disagreeing = 0;
};

void compare(const Image& cpu, const Image& gpu, Comparison& result) {
    REQUIRE(cpu.sample_count() == gpu.sample_count());
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        if (std::isnan(a) || std::isnan(b) || std::isinf(a) || std::isinf(b)) {
            if (!(std::isnan(a) && std::isnan(b)) && a != b) {
                ++result.disagreeing;
            }
            continue;
        }
        const double difference = std::abs(static_cast<double>(a) - b);
        result.largest = std::max(result.largest, difference);
        if (!(difference <= tolerance())) {
            ++result.disagreeing;
        }
    }
}

ExecutionContext on_device(GpuDevice& device, std::vector<std::string>& messages,
                           std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    context.messages = [&messages](std::string_view message) { messages.emplace_back(message); };
    return context;
}

bool ran_on_processor(const std::vector<std::string>& messages) {
    return std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
        return message.find("processor") != std::string::npos;
    });
}

} // namespace

TEST_CASE("arcsinh_stretch on the GPU agrees with the CPU for all its settings",
          "[arcsinh_stretch][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        if (!device.info().float64) {
            WARN(device.info().name << " has no 64-bit floating point: the process runs on the "
                                       "processor there");
            return;
        }
        Comparison result;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            const Image original =
                probe_image(67, 41, channels, 30U + static_cast<unsigned>(channels));
            for (const ParameterSet& set : settings()) {
                Image cpu = original;
                Image gpu = original;
                stretch().apply(cpu, set);
                std::vector<std::string> messages;
                stretch().apply(gpu, set, on_device(device, messages));
                CHECK_FALSE(ran_on_processor(messages));
                compare(cpu, gpu, result);
            }
        }
        CHECK(result.disagreeing == 0);
        WARN("arcsinh_stretch on " << device.info().name << ": largest difference "
                                   << result.largest << " (tolerance " << tolerance() << ")");
    });
}

TEST_CASE("arcsinh_stretch on the GPU finds the same settings and agrees in small tiles",
          "[arcsinh_stretch][gpu]") {
    on_each_float64_way([](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        Image original = starbench::test::varied_image(301, 203, 3, 40);
        for (float& sample : original.samples()) {
            sample = 0.02F + sample / 50.0F;
        }
        starbench::test::add_special_values(original, 41);
        Comparison result;
        for (const ParameterSet& set :
             {options({{"strength_from", text("background")}, {"black_point_from", text("sky")}}),
              options({{"strength_from", text("background")},
                       {"brightness", text("luminance")},
                       {"highlights", text("white")},
                       {"colour_keeping", ParameterValue{0.6}},
                       {"shadow_falloff", ParameterValue{1.0}}}),
              options(
                  {{"black_point_from", text("sky")}, {"keep_colour", ParameterValue{false}}})}) {
            Image cpu = original;
            stretch().apply(cpu, set);
            for (const std::size_t tile : {std::size_t{0}, std::size_t{1000}, std::size_t{37}}) {
                Image gpu = original;
                std::vector<std::string> messages;
                stretch().apply(gpu, set, on_device(device, messages, tile));
                CHECK_FALSE(ran_on_processor(messages));
                compare(cpu, gpu, result);
            }
        }
        CHECK(result.disagreeing == 0);
        WARN("arcsinh_stretch with found settings and small tiles on "
             << device.info().name << ": largest difference " << result.largest);
    });
}

TEST_CASE("arcsinh_stretch runs images of more than four channels on the processor",
          "[arcsinh_stretch][gpu]") {
    on_each_device([](GpuDevice& device) {
        const Image original = probe_image(23, 19, 5, 50);
        const ParameterSet set = options({{"highlights", text("white")}});
        Image cpu = original;
        Image gpu = original;
        stretch().apply(cpu, set);
        std::vector<std::string> messages;
        stretch().apply(gpu, set, on_device(device, messages));
        CHECK(ran_on_processor(messages));
        CHECK(starbench::test::identical(cpu, gpu));
    });
}
