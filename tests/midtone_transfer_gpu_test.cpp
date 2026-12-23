// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU implementation of the midtone transfer (processes/midtone_transfer.comp), used by
// midtone_stretch, auto_stretch and balanced_stretch, against the CPU reference: the declared
// tolerance, which is derived in the kernel, must hold for every parameter set and every sample.
// The tests try to break it: parameters at their extremes (black point just below the white point,
// midtone 0.0001 and 0.9999, white points down to the smallest numbers), samples next to the black
// point, the white point and the midtone, dense and logarithmic sweeps, random samples and special
// values. Each test reports the largest difference it found. They run on every usable device with
// validation (see test_support.h).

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
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::identical;
using starbench::test::on_each_device;

namespace {

const Process& stretch() {
    const Process* process = starbench::find_process("midtone_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

double tolerance() {
    static const double value = [] {
        REQUIRE(stretch().declaration().gpu.has_value());
        return stretch().declaration().gpu->tolerance;
    }();
    return value;
}

struct Settings {
    double black;
    double midtone;
    double white;
};

std::string settings_text(const Settings& settings) {
    std::ostringstream text;
    text.precision(17);
    text << "black " << settings.black << ", midtone " << settings.midtone << ", white "
         << settings.white;
    return text.str();
}

/// Adds count floats on either side of value, value's nearest float included.
void add_neighbours(std::vector<float>& samples, double value, int count) {
    if (!(std::abs(value) <= std::numeric_limits<float>::max())) {
        return;
    }
    const auto centre = static_cast<float>(value);
    float below = centre;
    float above = centre;
    samples.push_back(centre);
    for (int i = 0; i < count; ++i) {
        below = std::nextafter(below, -std::numeric_limits<float>::infinity());
        above = std::nextafter(above, std::numeric_limits<float>::infinity());
        samples.push_back(below);
        samples.push_back(above);
    }
}

/// Samples that probe the transfer with the given settings.
std::vector<float> probe_samples(const Settings& settings, unsigned seed) {
    const double black = settings.black;
    const double white = settings.white;
    const double range = white - black;
    std::vector<float> samples;
    for (const std::uint32_t bits :
         {0x7FC00000U, 0xFFC00001U, 0x7F800001U, 0x7FBFFFFFU, 0x7F800000U, 0xFF800000U, 0U,
          0x80000000U, 1U, 0x007FFFFFU, 0x80000001U, 0x00800000U, 0x7F7FFFFFU, 0xFF7FFFFFU}) {
        samples.push_back(std::bit_cast<float>(bits));
    }
    for (const float value : {-1.0F, 2.0F, 1.0F, 0.5F, 0.25F, 1e-3F, 1e-20F, 1e-38F}) {
        samples.push_back(value);
    }
    // Next to the black point, the white point and the sample that becomes middle grey.
    add_neighbours(samples, black, 16);
    add_neighbours(samples, white, 16);
    add_neighbours(samples, black + settings.midtone * range, 16);
    // Dense sweep of the range.
    constexpr int sweep = 4096;
    for (int i = 0; i <= sweep; ++i) {
        samples.push_back(static_cast<float>(black + range * i / sweep));
    }
    // Logarithmic sweeps towards both ends, where the differences of nearly equal numbers are.
    for (int i = 0; i <= 300; ++i) {
        const double fraction = std::pow(10.0, -i / 10.0);
        samples.push_back(static_cast<float>(black + range * fraction));
        samples.push_back(static_cast<float>(white - range * fraction));
    }
    // Random samples, evenly and logarithmically distributed.
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (int i = 0; i < 4096; ++i) {
        samples.push_back(static_cast<float>(black + range * uniform(generator)));
        const double fraction = std::pow(10.0, -12.0 * uniform(generator));
        samples.push_back(static_cast<float>(black + range * fraction));
        samples.push_back(static_cast<float>(white - range * fraction));
        samples.push_back(std::bit_cast<float>(static_cast<std::uint32_t>(generator())));
    }
    return samples;
}

/// Black points for a white point: 0, fractions of it, and the largest double below it.
std::vector<double> black_points(double white) {
    std::vector<double> candidates{0.0,
                                   white * 1e-7,
                                   white * 1e-3,
                                   white * 0.5,
                                   white * 0.999,
                                   white * (1.0 - 1e-9),
                                   std::nextafter(white, 0.0)};
    // The largest float below the white point, so that only floats very close to it lie between.
    candidates.push_back(static_cast<double>(
        std::nextafter(static_cast<float>(white), -std::numeric_limits<float>::infinity())));
    // Near the smallest numbers several candidates coincide or reach the white point.
    std::vector<double> result;
    for (const double black : candidates) {
        if (black >= 0.0 && black < white &&
            std::find(result.begin(), result.end(), black) == result.end()) {
            result.push_back(black);
        }
    }
    return result;
}

/// The largest difference of finite samples between results; checks that NaN, infinities and the
/// clipped samples agree exactly.
double compare(const Image& cpu, const Image& gpu, const std::vector<float>& samples,
               const Settings& settings) {
    double largest = 0.0;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        if (std::isnan(a) || std::isnan(b)) {
            if (!(std::isnan(a) && std::isnan(b))) {
                FAIL("sample " << samples[i] << " (bits "
                               << std::bit_cast<std::uint32_t>(samples[i]) << "): CPU " << a
                               << ", GPU " << b << " with " << settings_text(settings));
            }
            continue;
        }
        // Samples outside the range are clipped exactly on both.
        const double value = samples[i];
        if ((value <= settings.black || value >= settings.white) && a != b) {
            FAIL("sample " << samples[i] << " outside the range: CPU " << a << ", GPU " << b
                           << " with " << settings_text(settings));
        }
        const double difference = std::abs(static_cast<double>(a) - static_cast<double>(b));
        if (!(difference <= tolerance())) {
            FAIL("sample " << samples[i] << ": CPU " << a << ", GPU " << b << ", difference "
                           << difference << " with " << settings_text(settings));
        }
        largest = std::max(largest, difference);
    }
    return largest;
}

} // namespace

TEST_CASE("the GPU midtone transfer stays within its tolerance at the extremes",
          "[midtone_stretch][gpu]") {
    std::vector<Settings> all;
    for (const double white : {1.0, 0.8, 0.5, 1e-3, 1e-6, 1e-20, 1e-30, 1e-38, 1e-40, 1e-44,
                               std::numeric_limits<double>::denorm_min()}) {
        for (const double black : black_points(white)) {
            for (const double midtone :
                 {0.0001, 0.001, 0.01, 0.25, 0.5, 0.5000000000000001, 0.75, 0.999, 0.9999}) {
                all.push_back({black, midtone, white});
            }
        }
    }
    on_each_device([&](GpuDevice& device) {
        double largest = 0.0;
        Settings worst{};
        unsigned seed = 1;
        for (const Settings& settings : all) {
            ParameterSet parameters = stretch().default_parameters();
            parameters.set("black_point", settings.black);
            parameters.set("midtone", settings.midtone);
            parameters.set("white_point", settings.white);
            const std::vector<float> samples = probe_samples(settings, seed++);
            Image input(samples.size(), 1, 1);
            std::copy(samples.begin(), samples.end(), input.samples().begin());

            Image cpu = input;
            stretch().apply(cpu, parameters);
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            stretch().apply(gpu, parameters, context);
            const double difference = compare(cpu, gpu, samples, settings);
            if (difference > largest) {
                largest = difference;
                worst = settings;
            }
        }
        WARN(device.info().name << ": largest difference " << largest << " ("
                                << largest / std::ldexp(1.0, -24) << " u) with "
                                << settings_text(worst) << ", over " << all.size()
                                << " parameter sets; tolerance " << tolerance());
        CHECK(largest <= tolerance());
    });
}

TEST_CASE("the GPU midtone stretch with default settings keeps every sample in 0..1",
          "[midtone_stretch][gpu]") {
    on_each_device([](GpuDevice& device) {
        // Every float in 0..1 with a step of 2^-24 would be 16 million; every 97th one and the
        // ends of each binade are enough to see that the identity is exact.
        std::vector<float> samples;
        for (std::uint32_t bits = 0; bits <= 0x3F800000U; bits += 97) {
            samples.push_back(std::bit_cast<float>(bits));
        }
        for (int exponent = -149; exponent <= 0; ++exponent) {
            const auto power = static_cast<float>(std::ldexp(1.0, exponent));
            samples.push_back(power);
            samples.push_back(std::nextafter(power, 0.0F));
        }
        Image input(samples.size(), 1, 1);
        std::copy(samples.begin(), samples.end(), input.samples().begin());
        Image gpu = input;
        ExecutionContext context;
        context.gpu.device = &device;
        stretch().apply(gpu, stretch().default_parameters(), context);
        CHECK(identical(gpu, input));
    });
}

TEST_CASE("the GPU auto stretch stays within its tolerance on images with very small values",
          "[auto_stretch][gpu]") {
    const Process* process = starbench::find_process("auto_stretch");
    REQUIRE(process != nullptr);
    REQUIRE(process->declaration().gpu.has_value());
    const double limit = process->declaration().gpu->tolerance;
    on_each_device([&](GpuDevice& device) {
        // A background of noise around half of the scale, and brighter samples spread
        // logarithmically up to 1. The smaller the scale, the smaller the midtone the process
        // chooses: down to a scale of 1e-9 the kernel computes the image, below that the midtone
        // leaves the range of the kernel's error bound and the reference takes over. At the
        // smallest scales the background is made of subnormal numbers.
        for (const double scale : {1e-3, 1e-6, 1e-9, 1e-12, 1e-15, 1e-20, 1e-30, 1e-37, 1e-42}) {
            CAPTURE(scale);
            std::mt19937 generator(7);
            std::normal_distribution<double> noise(0.5, 0.1);
            std::uniform_real_distribution<double> uniform(0.0, 1.0);
            Image input(257, 129, 1);
            std::size_t index = 0;
            for (float& sample : input.samples()) {
                sample = index++ % 5 == 0 ? static_cast<float>(std::pow(scale, uniform(generator)))
                                          : static_cast<float>(scale * noise(generator));
            }
            Image cpu = input;
            process->apply(cpu, process->default_parameters());
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            starbench::GpuUse use;
            context.gpu.use = &use;
            process->apply(gpu, process->default_parameters(), context);
            // The record of the run names the processor where the reference took over.
            CHECK(use.processor.load() == (scale < 1e-9));
            double largest = 0.0;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                largest = std::max(largest, std::abs(static_cast<double>(cpu.samples()[i]) -
                                                     static_cast<double>(gpu.samples()[i])));
            }
            CHECK(largest <= limit);
        }
    });
}

TEST_CASE("the GPU midtone stretch with the single channels' own stretches stays within its "
          "tolerance",
          "[midtone_stretch][gpu]") {
    // The single channels' stretches are computed on the processor and only the stretch of all
    // channels on the device, so that the tolerance of one transfer holds for the step, also
    // where the stretch of all channels is steep (a small midtone).
    std::vector<float> samples;
    for (int i = 0; i <= 20000; ++i) {
        samples.push_back(static_cast<float>(i) / 20000.0F);
    }
    for (int i = 0; i <= 300; ++i) {
        samples.push_back(static_cast<float>(std::pow(10.0, -i / 25.0)));
    }
    for (const std::uint32_t bits : {0x7FC00000U, 0x7F800000U, 0xFF800000U, 0x80000000U, 1U}) {
        samples.push_back(std::bit_cast<float>(bits));
    }
    for (const float value : {-1.0F, 2.0F}) {
        samples.push_back(value);
    }
    const std::size_t width = samples.size();
    Image input(width, 1, 4);
    for (std::size_t c = 0; c < 4; ++c) {
        std::copy(samples.begin(), samples.end(), input.plane(c).begin());
    }
    struct Case {
        Settings all;
        Settings red;
        Settings blue;
    };
    const std::vector<Case> cases{
        {{0.0, 0.5, 1.0}, {0.001, 0.01, 0.9}, {0.0, 0.2, 1.0}},
        {{0.002, 0.001, 0.98}, {0.0, 0.3, 1.0}, {0.01, 0.6, 0.95}},
        {{0.0, 0.0001, 1.0}, {0.0005, 0.02, 1.0}, {0.0, 0.5, 0.5}},
    };
    on_each_device([&](GpuDevice& device) {
        double largest = 0.0;
        for (const Case& settings : cases) {
            ParameterSet parameters = stretch().default_parameters();
            parameters.set("black_point", settings.all.black);
            parameters.set("midtone", settings.all.midtone);
            parameters.set("white_point", settings.all.white);
            for (const auto& [suffix, own] :
                 {std::pair{"_red", settings.red}, std::pair{"_blue", settings.blue}}) {
                parameters.set(std::string("black_point") + suffix, own.black);
                parameters.set(std::string("midtone") + suffix, own.midtone);
                parameters.set(std::string("white_point") + suffix, own.white);
            }
            Image cpu = input;
            stretch().apply(cpu, parameters);
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            context.thread_limit = 1;
            // The pass on the processor and the one on the device share the progress, the first
            // half and the second: it never goes back, and what the first reports stays below
            // the end.
            std::vector<double> fractions;
            context.progress = [&](double fraction) { fractions.push_back(fraction); };
            stretch().apply(gpu, parameters, context);
            CHECK(fractions.size() > 2);
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK(fractions.front() < 0.5);
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const float a = cpu.samples()[i];
                const float b = gpu.samples()[i];
                if (std::isnan(a) || std::isnan(b)) {
                    CHECK((std::isnan(a) && std::isnan(b)));
                    continue;
                }
                largest = std::max(largest,
                                   std::abs(static_cast<double>(a) - static_cast<double>(b)));
            }
        }
        WARN(device.info().name << ": largest difference " << largest << "; tolerance "
                                << tolerance());
        CHECK(largest <= tolerance());
    });
}

TEST_CASE("the GPU balanced stretch stays within its tolerance for each of its settings",
          "[balanced_stretch][gpu]") {
    const Process* process = starbench::find_process("balanced_stretch");
    REQUIRE(process != nullptr);
    REQUIRE(process->declaration().gpu.has_value());
    const double limit = process->declaration().gpu->tolerance;
    // A linear image with a colour cast: a noisy sky of another level in each channel, brighter
    // samples spread logarithmically up to 0.9, an empty border and special values. No finite
    // sample lies above 0.9, so that the automatic white point is not 1.
    Image input(257, 129, 3);
    std::mt19937 generator(23);
    std::normal_distribution<double> noise(1.0, 0.05);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (std::size_t c = 0; c < 3; ++c) {
        const double sky = 0.004 * static_cast<double>(c + 1);
        std::size_t index = 0;
        for (float& sample : input.plane(c)) {
            sample =
                static_cast<float>(index++ % 7 == 0 ? sky * std::pow(0.9 / sky, uniform(generator))
                                                    : sky * noise(generator));
        }
        std::fill_n(input.plane(c).begin(), 257, 0.0F);
        std::size_t next = 300;
        for (const std::uint32_t bits :
             {0x7FC00000U, 0x7F800000U, 0xFF800000U, 0x80000000U, 1U, 0xBF000000U}) {
            input.plane(c)[next++] = std::bit_cast<float>(bits);
        }
    }
    struct Change {
        const char* name;
        double value;
    };
    // The defaults, each setting at its ends with the others at their defaults, and two mixtures.
    const std::vector<std::vector<Change>> cases{{},
                                                 {{"target_median", 0.01}},
                                                 {{"target_median", 0.5}},
                                                 {{"strength", 0.0}},
                                                 {{"strength", 0.37}},
                                                 {{"shadow_reserve", 0.0}},
                                                 {{"shadow_reserve", 1.0}},
                                                 {{"auto_white", 0.0}},
                                                 {{"auto_white", 0.0}, {"target_median", 0.5}},
                                                 {{"strength", 0.8}, {"shadow_reserve", 0.55}}};
    on_each_device([&](GpuDevice& device) {
        double largest = 0.0;
        std::vector<Image> results;
        for (const std::vector<Change>& changes : cases) {
            ParameterSet parameters = process->default_parameters();
            std::ostringstream name;
            for (const Change& change : changes) {
                name << change.name << " " << change.value << " ";
                if (std::string(change.name) == "auto_white") {
                    parameters.set(change.name, change.value != 0.0);
                } else {
                    parameters.set(change.name, change.value);
                }
            }
            CAPTURE(name.str());
            Image cpu = input;
            process->apply(cpu, parameters);
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            starbench::GpuUse use;
            context.gpu.use = &use;
            process->apply(gpu, parameters, context);
            // The device computed it, not the reference in its place.
            CHECK_FALSE(use.processor.load());
            std::size_t disagreeing = 0;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const float a = cpu.samples()[i];
                const float b = gpu.samples()[i];
                if (std::isnan(a) || std::isnan(b)) {
                    disagreeing += std::isnan(a) && std::isnan(b) ? 0U : 1U;
                    continue;
                }
                const double difference = std::abs(static_cast<double>(a) - static_cast<double>(b));
                disagreeing += difference <= limit ? 0U : 1U;
                largest = std::max(largest, difference);
            }
            CHECK(disagreeing == 0);
            // Every case is another curve: no setting is lost on the way to the device.
            for (const Image& other : results) {
                CHECK_FALSE(identical(gpu, other));
            }
            results.push_back(std::move(gpu));
        }
        WARN(device.info().name << ": largest difference " << largest << "; tolerance " << limit);
    });
}
