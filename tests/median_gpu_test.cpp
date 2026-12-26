// SPDX-License-Identifier: GPL-3.0-or-later

// The medians of discs on a GPU device (multiscale/median_device.h) against the CPU's, bit for
// bit: every radius and both choices of discs, on noise, constants, frequent values, zeros of both
// signs, slopes, edges, stars, special values and planes smaller than the disc; strips; searches
// that take too many steps; memory, failures and cancellation; planes that stay on the device,
// with the radii 1, 2 and 4 as well; and the processes built on them, Dark Structure Enhancement
// and Multiscale Detail with its preview of one scale.

#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "multiscale/median_device.h"
#include "multiscale/median_transform.h"
#include "multiscale/median_wavelet.h"
#include "test_support.h"

#include <starbench/gpu.h>
#include <starbench/multiscale_detail.h>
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
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuBuffer;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::DeviceMedian;
using starbench::detail::DevicePlaneMedian;
using starbench::detail::MedianDiscs;
using starbench::detail::PlaneSize;
using starbench::test::identical;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;

namespace {

constexpr double no_value = std::numeric_limits<double>::quiet_NaN();
constexpr double infinity = std::numeric_limits<double>::infinity();
constexpr std::array<std::size_t, 4> radii{8, 16, 32, 64};
constexpr std::array<MedianDiscs, 2> choices{MedianDiscs::two_mean, MedianDiscs::one};

struct Plane {
    std::string name;
    PlaneSize size;
    std::vector<double> samples;
};

template <typename Value>
Plane plane_of(std::string name, std::size_t width, std::size_t height, const Value& value) {
    Plane plane{.name = std::move(name), .size = {.width = width, .height = height}, .samples = {}};
    plane.samples.reserve(width * height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            plane.samples.push_back(value(x, y));
        }
    }
    return plane;
}

/// Planes that take the kernel through all its branches.
std::vector<Plane> difficult_planes() {
    std::mt19937 random(7);
    std::normal_distribution<double> normal(0.1, 0.01);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    const auto noise = [&](std::size_t, std::size_t) { return normal(random); };
    std::vector<Plane> planes;
    planes.push_back(plane_of("noise", 203, 171, noise));
    planes.push_back(plane_of("constant", 70, 70, [](auto, auto) { return 0.25; }));
    // Half of the samples are -0 and half +0, which the order of the medians tells apart.
    planes.push_back(plane_of("zeros of both signs", 131, 90, [&](auto, auto) {
        return unit(random) < 0.5 ? -0.0 : 0.0;
    }));
    planes.push_back(plane_of("two values", 131, 90, [&](std::size_t x, auto) {
        return unit(random) < 0.3 + 0.003 * static_cast<double>(x) ? -1.5 : 2.5;
    }));
    // One value in many samples, amid noise and beside it.
    planes.push_back(plane_of("a frequent value", 190, 150, [&](std::size_t x, std::size_t y) {
        return unit(random) < 0.35 ? 0.1 : normal(random) + (x / 40 + y / 50 == 2 ? 0.05 : 0.0);
    }));
    planes.push_back(plane_of("black sky", 190, 150, [&](std::size_t x, std::size_t) {
        return std::max(0.0, normal(random) - 0.1 + 0.0002 * (static_cast<double>(x) - 95.0));
    }));
    // The values of 8-bit samples.
    planes.push_back(plane_of("few levels", 150, 150, [&](std::size_t x, std::size_t) {
        return std::floor(255.0 * (normal(random) + 0.001 * static_cast<double>(x))) / 255.0;
    }));
    planes.push_back(plane_of("stripes", 140, 140, [&](std::size_t x, std::size_t y) {
        return (x + 3 * y) % 7 == 0 ? 0.5 : 1e-3 * static_cast<double>(x * y % 101);
    }));
    planes.push_back(plane_of("steep slope", 180, 140, [&](std::size_t x, std::size_t y) {
        return std::exp(0.3 * static_cast<double>(x)) + normal(random) * static_cast<double>(y);
    }));
    planes.push_back(plane_of("edge", 180, 140, [&](std::size_t x, std::size_t y) {
        return normal(random) + (2 * x + y > 230 ? 1.0 : 0.0);
    }));
    planes.push_back(plane_of("stars", 200, 200, [&](std::size_t x, std::size_t y) {
        const double dx = static_cast<double>(x % 67) - 30.0;
        const double dy = static_cast<double>(y % 71) - 30.0;
        return normal(random) + 3.0 / (1.0 + (dx * dx + dy * dy) / 9.0);
    }));
    planes.push_back(plane_of("scattered special values", 170, 130, [&](auto, auto) {
        const double u = unit(random);
        return u < 0.02 ? no_value : u < 0.03 ? infinity : u < 0.04 ? -infinity : normal(random);
    }));
    planes.push_back(plane_of("frame with a hole", 170, 170, [&](std::size_t x, std::size_t y) {
        const bool border = x < 23 || y < 9 || x + y > 290;
        const bool hole = x > 60 && x < 100 && y > 60 && y < 90;
        return border || hole ? no_value : normal(random);
    }));
    planes.push_back(plane_of("few finite samples", 120, 100, [&](std::size_t x, std::size_t y) {
        return (x * 7 + y * 13) % 97 == 0 ? normal(random) : no_value;
    }));
    planes.push_back(plane_of("nothing finite", 40, 33, [](auto, auto) { return no_value; }));
    // Numbers of every size, up to the largest whose sums are finite, and subnormal ones.
    planes.push_back(plane_of("all exponents", 130, 130, [&](auto, auto) {
        const auto exponent = static_cast<int>(unit(random) * 2090.0) - 1070;
        const double value = std::ldexp(1.0 + unit(random), std::min(exponent, 1019));
        return unit(random) < 0.5 ? value : -value;
    }));
    // Next to the largest numbers, where the mean of two medians is infinite.
    planes.push_back(plane_of("largest numbers", 70, 60, [&](std::size_t x, std::size_t) {
        const double value = std::numeric_limits<double>::max() * (1.0 - 1e-3 * unit(random));
        return x < 30 ? value : x < 33 ? no_value : -value;
    }));
    // Planes smaller than a tile, than the disc and than both, folded back more than once.
    for (const auto& [width, height] :
         {std::pair<std::size_t, std::size_t>{1, 1}, {2, 1}, {1, 40}, {5, 300}, {300, 5}, {31, 33},
          {32, 64}, {33, 65}, {65, 33}, {64, 97}, {97, 96}}) {
        planes.push_back(plane_of("small", width, height, noise));
        planes.push_back(plane_of("small with holes", width, height, [&](auto, auto) {
            return unit(random) < 0.2 ? no_value : normal(random);
        }));
    }
    return planes;
}

std::vector<double> on_cpu(const Plane& plane, std::size_t radius, MedianDiscs choice) {
    std::vector<double> result(plane.samples.size());
    starbench::detail::median_scale(plane.samples, plane.size, radius, result,
                                    std::size_t{1} << 28U, ExecutionContext{}, choice);
    return result;
}

/// The samples whose bits differ, a NaN matching a NaN.
std::size_t differences(const std::vector<double>& a, const std::vector<double>& b) {
    REQUIRE(a.size() == b.size());
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const bool same = std::bit_cast<std::uint64_t>(a[i]) == std::bit_cast<std::uint64_t>(b[i]);
        if (!same && !(std::isnan(a[i]) && std::isnan(b[i]))) {
            ++count;
        }
    }
    return count;
}

/// The plane in a buffer of the device, as the doubles' two words.
GpuBuffer put(GpuDevice& device, const std::vector<double>& samples) {
    std::vector<float> words(2 * samples.size());
    std::memcpy(words.data(), samples.data(), samples.size() * sizeof(double));
    GpuBuffer buffer = device.create_buffer(words.size());
    buffer.write(0, words);
    return buffer;
}

std::vector<double> taken(const GpuBuffer& buffer, std::size_t count) {
    std::vector<float> words(2 * count);
    buffer.read(0, words);
    std::vector<double> samples(count);
    std::memcpy(samples.data(), words.data(), count * sizeof(double));
    return samples;
}

ExecutionContext context_on(GpuDevice& device, std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    return context;
}

/// Whether the device takes the medians; where it does not, it says why. A device that has only
/// the emulation of 64-bit arithmetic is made to take them with it, as graphics cards are not.
bool takes_part(GpuDevice& device) {
    if (starbench::detail::float64_way(
            device, starbench::detail::Float64Arithmetic::without_division) ==
        starbench::detail::Float64Way::emulation) {
        starbench::detail::force_float64_emulation(device, true);
    }
    const DeviceMedian median(context_on(device), {.width = 40, .height = 40});
    if (median.refusal().empty()) {
        return true;
    }
    CHECK_THAT(median.refusal(), ContainsSubstring(device.info().name));
    WARN("The device takes no medians: " << median.refusal());
    return false;
}

/// A stretched picture with stars, a dark lane, noise, and in some samples no value.
Image picture(std::size_t width, std::size_t height, std::size_t channels, bool holes) {
    Image image(width, height, channels);
    std::mt19937 random(11);
    std::normal_distribution<double> noise(0.0, 0.01);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x % 53) - 26.0;
                const double dy = static_cast<double>(y % 59) - 26.0;
                const double lane = std::abs(static_cast<double>(x) - static_cast<double>(y) -
                                             20.0) < 6.0
                                        ? -0.1
                                        : 0.0;
                image.at(x, y, c) = static_cast<float>(
                    0.25 + 0.05 * static_cast<double>(c) + lane + noise(random) +
                    0.6 * std::exp(-(dx * dx + dy * dy) / 5.0));
            }
        }
    }
    if (holes) {
        for (std::size_t i = 5; i < image.sample_count(); i += 211) {
            image.samples()[i] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    return image;
}

const Process& dark_structure() {
    return *starbench::find_process("dark_structure_enhancement");
}
const Process& multiscale() { return *starbench::find_process("multiscale_detail"); }

ParameterSet dark_settings(std::int64_t smallest, std::int64_t largest, const char* layers) {
    ParameterSet set = dark_structure().default_parameters();
    set.set("smallest_scale", smallest);
    set.set("largest_scale", largest);
    set.set("layers", std::string(layers));
    return set;
}

/// Runs the process with a record of where it ran.
struct Run {
    Image image;
    bool device = false;
    bool processor = false;
    bool rising = false;
    std::vector<std::string> cautions;
};
Run run_on(GpuDevice& device, const Process& process, const Image& image,
           const ParameterSet& parameters, std::size_t max_tile_pixels = 0) {
    Run run;
    run.image = image;
    starbench::GpuUse use;
    ExecutionContext context = context_on(device, max_tile_pixels);
    context.gpu.use = &use;
    context.cautions = [&run](std::string_view text) { run.cautions.emplace_back(text); };
    std::vector<double> fractions;
    context.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
    process.apply(run.image, parameters, context);
    run.rising = std::is_sorted(fractions.begin(), fractions.end());
    run.device = use.device.load();
    run.processor = use.processor.load();
    return run;
}

} // namespace

TEST_CASE("The GPU finds the medians of discs as the CPU does, bit for bit",
          "[median_transform][gpu]") {
    const std::vector<Plane> planes = difficult_planes();
    std::vector<std::vector<double>> expected;
    for (const Plane& plane : planes) {
        for (const std::size_t radius : radii) {
            for (const MedianDiscs choice : choices) {
                expected.push_back(on_cpu(plane, radius, choice));
            }
        }
    }
    on_each_float64_way([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        std::size_t next = 0;
        for (const Plane& plane : planes) {
            DeviceMedian median(context_on(device), plane.size);
            REQUIRE(median.refusal().empty());
            for (const std::size_t radius : radii) {
                for (const MedianDiscs choice : choices) {
                    CAPTURE(plane.name, plane.size.width, plane.size.height, radius,
                            choice == MedianDiscs::one);
                    std::vector<double> result(plane.samples.size());
                    CHECK(median.scale(plane.samples, radius, result, context_on(device), choice));
                    CHECK(differences(result, expected[next++]) == 0);
                }
            }
            CHECK(median.scales_computed() == radii.size() * choices.size());
            CHECK(median.scales_given_up() == 0);
        }
    });
}

TEST_CASE("The GPU finds the medians of planes that stay there as the CPU does, bit for bit",
          "[median_transform][gpu]") {
    constexpr std::array<std::size_t, 7> all_radii{1, 2, 4, 8, 16, 32, 64};
    std::vector<Plane> planes = difficult_planes();
    std::erase_if(planes, [](const Plane& plane) {
        return !std::all_of(plane.samples.begin(), plane.samples.end(),
                            [](double value) { return std::isfinite(value); });
    });
    REQUIRE(planes.size() > 15);
    std::mt19937 random(5);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    // Doubles that share their upper word, so that the lower one decides, of both signs.
    planes.push_back(plane_of("one upper word", 90, 70, [&](std::size_t x, auto) {
        const double value = 0.75 + std::ldexp(unit(random), -22);
        return x < 45 ? value : -value;
    }));
    std::vector<std::vector<double>> expected;
    for (const Plane& plane : planes) {
        for (const std::size_t radius : all_radii) {
            expected.push_back(on_cpu(plane, radius, MedianDiscs::two_mean));
        }
    }
    on_each_float64_way([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        std::size_t next = 0;
        for (const Plane& plane : planes) {
            REQUIRE(DevicePlaneMedian::refusal(device, plane.size).empty());
            DevicePlaneMedian median(device, plane.size, all_radii.back());
            GpuBuffer source = put(device, plane.samples);
            GpuBuffer target = device.create_buffer(source.size());
            for (const std::size_t radius : all_radii) {
                CAPTURE(plane.name, plane.size.width, plane.size.height, radius);
                CHECK(median.scale(source, radius, target, context_on(device)));
                CHECK(differences(taken(target, plane.samples.size()), expected[next++]) == 0);
            }
        }
    });
}

TEST_CASE("The GPU's medians of planes that stay there say what they leave to the CPU",
          "[median_transform][gpu]") {
    CHECK(DevicePlaneMedian::takes(1));
    CHECK(DevicePlaneMedian::takes(64));
    CHECK_FALSE(DevicePlaneMedian::takes(3));
    CHECK_FALSE(DevicePlaneMedian::takes(128));
    // The small radii work without memory of their own.
    CHECK(DevicePlaneMedian::bytes({.width = 500, .height = 400}, 4) == 0);
    CHECK(DevicePlaneMedian::bytes({.width = 500, .height = 400}, 8) > 0);
    std::mt19937 random(29);
    std::normal_distribution<double> normal(0.1, 0.01);
    // More samples than one submission takes, of the small radii and of the others.
    const Plane large = plane_of("noise", 2500, 1800, [&](auto, auto) { return normal(random); });
    const std::vector<double> expected = on_cpu(large, 2, MedianDiscs::two_mean);
    const std::vector<double> expected_shared = on_cpu(large, 8, MedianDiscs::two_mean);
    on_each_device([&](GpuDevice& device) {
        CHECK_FALSE(DevicePlaneMedian::refusal(device, {.width = 0, .height = 0}).empty());
        if (!takes_part(device)) {
            return;
        }
        GpuBuffer source = put(device, large.samples);
        GpuBuffer target = device.create_buffer(source.size());
        DevicePlaneMedian small(device, large.size, 4);
        CHECK(small.scale(source, 2, target, context_on(device)));
        CHECK(differences(taken(target, large.samples.size()), expected) == 0);
        // Radii it was not made for, or that no kernel takes.
        CHECK_FALSE(small.scale(source, 8, target, context_on(device)));
        CHECK_FALSE(small.scale(source, 128, target, context_on(device)));
        GpuBuffer short_plane = device.create_buffer(2 * large.samples.size() - 1);
        CHECK_THROWS_AS(small.scale(source, 2, short_plane, context_on(device)),
                        std::invalid_argument);
        // A search that takes too many steps.
        DevicePlaneMedian median(device, large.size, 8);
        CHECK(median.scale(source, 8, target, context_on(device)));
        CHECK(differences(taken(target, large.samples.size()), expected_shared) == 0);
        median.limit_steps(1);
        CHECK_FALSE(median.scale(source, 8, target, context_on(device)));
        const std::atomic<bool> cancel{true};
        ExecutionContext cancelled = context_on(device);
        cancelled.cancel = &cancel;
        CHECK_THROWS_AS(small.scale(source, 2, target, cancelled), starbench::ProcessCancelled);
    });
}

TEST_CASE("Strips of a plane give the GPU's medians unchanged", "[median_transform][gpu]") {
    std::mt19937 random(23);
    std::normal_distribution<double> normal(0.1, 0.01);
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        // Heights that end just beyond a tile, whose region is folded back the furthest.
        for (const std::size_t height : {std::size_t{33}, std::size_t{225}, std::size_t{260}}) {
            const Plane plane = plane_of("noise", 75, height, [&](std::size_t x, std::size_t y) {
                const double slope = 1e-4 * static_cast<double>(y);
                return (x * y) % 83 == 5 ? no_value : normal(random) + slope;
            });
            for (const std::size_t radius : radii) {
                const std::vector<double> expected = on_cpu(plane, radius, MedianDiscs::two_mean);
                for (std::size_t tiles = 1; tiles <= 3; ++tiles) {
                    CAPTURE(height, radius, tiles);
                    const ExecutionContext context = context_on(device, (tiles * 32 + 160) * 75);
                    DeviceMedian median(context, plane.size);
                    std::vector<double> result(plane.samples.size());
                    CHECK(median.scale(plane.samples, radius, result, context));
                    CHECK(differences(result, expected) == 0);
                }
            }
        }
    });
}

TEST_CASE("Several submissions give the GPU's medians of a wide plane",
          "[median_transform][gpu]") {
    // More tiles in a row than one submission holds, so that each row is one of its own.
    std::mt19937 random(29);
    std::normal_distribution<double> normal(0.1, 0.01);
    const Plane plane = plane_of("wide", 66'001, 97, [&](std::size_t x, std::size_t y) {
        return normal(random) + 1e-3 * static_cast<double>(y) + (x % 977 < 40 ? 0.1 : 0.0);
    });
    const std::vector<double> expected = on_cpu(plane, 8, MedianDiscs::two_mean);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64_float_controls || !takes_part(device)) {
            return;
        }
        for (const std::size_t limit : {std::size_t{0}, (2 * 32 + 160) * plane.size.width}) {
            CAPTURE(limit);
            const ExecutionContext context = context_on(device, limit);
            DeviceMedian median(context, plane.size);
            std::vector<double> result(plane.samples.size());
            CHECK(median.scale(plane.samples, 8, result, context));
            CHECK(differences(result, expected) == 0);
        }
    });
}

TEST_CASE("The CPU finds the medians the GPU does not take", "[median_transform][gpu]") {
    const Image image = picture(150, 130, 1, false);
    const PlaneSize size{.width = image.width(), .height = image.height()};
    using starbench::detail::MedianDecomposition;
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        const ExecutionContext context = context_on(device);
        const std::vector<double> source(image.samples().begin(), image.samples().end());
        std::vector<double> target(source.size());
        DeviceMedian median(context, size);
        constexpr std::array<std::size_t, 6> others{1, 2, 4, 12, 128, 256};
        for (const std::size_t radius : others) {
            CHECK_FALSE(median.scale(source, radius, target, context));
        }
        CHECK(median.scales_computed() == 0);
        CHECK_THROWS_AS(median.scale(std::span(source).first(9), 8, target, context),
                        std::invalid_argument);

        // One step is too few for most tiles: the CPU computes the scale, and the progress it
        // had reported does not fall back.
        median.limit_steps(1);
        CHECK_FALSE(median.scale(source, 64, target, context));
        CHECK(median.scales_given_up() == 1);
        // The same through median_scale_with, for one scale: only a scale the device gives up
        // counts as handed over, not one it does not take or a call without a device.
        const auto one_scale = [&](DeviceMedian* on, std::size_t radius) {
            starbench::GpuUse use;
            ExecutionContext watched = context;
            watched.gpu.use = &use;
            starbench::detail::median_scale_with(on, source, size, radius, target,
                                                 std::size_t{1} << 28U, watched);
            std::vector<double> expected(source.size());
            starbench::detail::median_scale(source, size, radius, expected, std::size_t{1} << 28U,
                                            {});
            CHECK(differences(target, expected) == 0);
            return use.processor.load();
        };
        CHECK(one_scale(&median, 64));
        CHECK(median.scales_given_up() == 2);
        CHECK_FALSE(one_scale(&median, 4));
        CHECK_FALSE(one_scale(nullptr, 64));
        bool handed_over = false;
        const auto layers = [&](DeviceMedian* on) {
            std::vector<std::vector<double>> planes;
            std::vector<double> fractions;
            starbench::GpuUse use;
            ExecutionContext watched = context;
            watched.gpu.use = &use;
            watched.progress = [&](double fraction) { fractions.push_back(fraction); };
            starbench::detail::for_each_median_layer(
                image.plane(0), size, MedianDecomposition::median, 8, {}, watched, 0.2,
                [&](const starbench::detail::MedianLayer& layer, const ExecutionContext&) {
                    planes.emplace_back(layer.coarser.begin(), layer.coarser.end());
                },
                MedianDiscs::two_mean, on);
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            handed_over = use.processor.load();
            return planes;
        };
        const std::vector<std::vector<double>> cpu = layers(nullptr);
        const auto same = [&](const std::vector<std::vector<double>>& planes) {
            REQUIRE(planes.size() == cpu.size());
            for (std::size_t i = 0; i < cpu.size(); ++i) {
                CAPTURE(i);
                CHECK(differences(planes[i], cpu[i]) == 0);
            }
        };
        same(layers(&median));
        CHECK(median.scales_given_up() > 2);
        CHECK(handed_over);
        median.limit_steps(96);
        const std::size_t before = median.scales_computed();
        same(layers(&median));
        CHECK(median.scales_computed() == before + 4);
        CHECK_FALSE(handed_over);
    });
}

TEST_CASE("The GPU's medians keep to the memory they may take", "[median_transform][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    const Image image = picture(300, 400, 1, false);
    const ParameterSet settings = dark_settings(4, 32, "median_wavelet");
    Image cpu = image;
    dark_structure().apply(cpu, settings);
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        const std::uint64_t memory = device.info().device_local_memory;
        const auto allow = [&](std::uint64_t bytes) {
            fix_gpu_memory_allowance(device, GpuMemoryAllowance{.bytes = bytes,
                                                                .device_memory = memory,
                                                                .free = std::nullopt});
        };
        // The whole plane takes 6.2 MB, one row of tiles 0.9 MB.
        allow(2'500'000);
        const Run strips = run_on(device, dark_structure(), image, settings);
        allow(100'000);
        const Run refused = run_on(device, dark_structure(), image, settings);
        allow(std::uint64_t{1} << 30U);
        fail_gpu_buffer_allocations(device, true);
        const Run failed = run_on(device, dark_structure(), image, settings);
        fail_gpu_buffer_allocations(device, false);
        fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(identical(strips.image, cpu));
        CHECK(strips.device);
        CHECK_FALSE(strips.processor);
        CHECK(strips.cautions.empty());
        CHECK(identical(refused.image, cpu));
        CHECK(refused.processor);
        REQUIRE(refused.cautions.size() == 1);
        CHECK_THAT(refused.cautions[0],
                   ContainsSubstring("Dark Structure Enhancement ran on the processor: the GPU "
                                     "device " +
                                     device.info().name + " has "));
        CHECK_THAT(refused.cautions[0], ContainsSubstring("too little for the medians."));
        CHECK(identical(failed.image, cpu));
        CHECK(failed.processor);
        CHECK(failed.cautions.size() == 1);
        CHECK(failed.rising);
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
    });
}

TEST_CASE("The GPU's medians stop when they are cancelled", "[median_transform][gpu]") {
    const Plane plane = plane_of("slope", 130, 260, [](std::size_t x, std::size_t y) {
        return static_cast<double>(x * 3 + y);
    });
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        std::atomic<bool> cancel{false};
        ExecutionContext context = context_on(device, 130 * 32);
        context.cancel = &cancel;
        DeviceMedian median(context, plane.size);
        std::vector<double> result(plane.samples.size());
        context.progress = [&](double fraction) { cancel = fraction > 0.3; };
        CHECK_THROWS_AS(median.scale(plane.samples, 32, result, context),
                        starbench::ProcessCancelled);
        cancel = false;
        context.progress = nullptr;
        CHECK(median.scale(plane.samples, 32, result, context));
        CHECK(differences(result, on_cpu(plane, 32, MedianDiscs::two_mean)) == 0);
    });
}

TEST_CASE("Dark Structure Enhancement gives the same image on the GPU",
          "[dark_structure_enhancement][gpu]") {
    CHECK(dark_structure().computes_on_gpu(dark_structure().default_parameters()));
    CHECK(dark_structure().computes_on_gpu(dark_settings(8, 8, "median")));
    CHECK_FALSE(dark_structure().computes_on_gpu(dark_settings(1, 4, "median")));
    CHECK_FALSE(dark_structure().computes_on_gpu(dark_settings(2, 4, "median_wavelet")));
    ParameterSet nothing = dark_structure().default_parameters();
    nothing.set("amount", 0.0);
    CHECK_FALSE(dark_structure().computes_on_gpu(nothing));
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        for (std::size_t channels = 1; channels <= 3; ++channels) {
            const Image image = picture(210, 170, channels, channels != 2);
            for (const ParameterSet& settings :
                 {dark_structure().default_parameters(), dark_settings(1, 256, "median")}) {
                CAPTURE(channels, settings.integer("largest_scale"));
                Image cpu = image;
                dark_structure().apply(cpu, settings);
                REQUIRE_FALSE(identical(cpu, image));
                const Run run = run_on(device, dark_structure(), image, settings);
                CHECK(identical(run.image, cpu));
                CHECK(run.device);
                CHECK_FALSE(run.processor);
            }
        }
        const Image image = picture(60, 50, 1, false);
        const Run small = run_on(device, dark_structure(), image, dark_settings(1, 4, "median"));
        CHECK(small.processor);
        CHECK_FALSE(small.device);
    });
}

TEST_CASE("Multiscale Detail gives the same image on the GPU", "[multiscale_detail][gpu]") {
    using starbench::multiscale_detail_parameter;
    struct Choice {
        const char* layers;
        const char* colour;
        std::vector<std::pair<std::size_t, double>> amounts;
        double reduction;
        const char* blend = "add";
        bool protect_stars = false;
    };
    const auto settings_of = [](const Process& process, const Choice& choice) {
        const auto& [layers, colour, amounts, reduction, blend, protect] = choice;
        ParameterSet set = process.default_parameters();
        set.set("layers", std::string(layers));
        set.set("colour", std::string(colour));
        set.set("blend", std::string(blend));
        set.set("protect_stars", protect);
        for (const auto& [scale, amount] : amounts) {
            set.set(multiscale_detail_parameter(scale, starbench::multiscale_detail_amount),
                    amount);
            set.set(multiscale_detail_parameter(scale, starbench::multiscale_detail_threshold),
                    2.0);
        }
        if (reduction > 0.0) {
            set.set(multiscale_detail_parameter(0, starbench::multiscale_detail_threshold), 3.0);
            set.set(multiscale_detail_parameter(0, starbench::multiscale_detail_reduction),
                    reduction);
        }
        return set;
    };
    const auto on_gpu = [&](const Choice& choice) {
        return multiscale().computes_on_gpu(settings_of(multiscale(), choice));
    };
    CHECK_FALSE(multiscale().computes_on_gpu(multiscale().default_parameters()));
    CHECK_FALSE(on_gpu({"median_wavelet", "each_channel", {{1, 0.5}}, 0.0}));
    CHECK(on_gpu({"median_wavelet", "each_channel", {{2, 0.5}}, 0.0}));
    CHECK_FALSE(on_gpu({"wavelet", "each_channel", {{5, 0.5}}, 0.0}));
    CHECK(on_gpu({"wavelet", "each_channel", {{5, 0.5}}, 0.8}));
    const std::vector<Choice> adjustments{
        {"median_wavelet", "each_channel", {{2, 0.8}, {5, 1.5}}, 0.0},
        {"median_wavelet", "brightness", {{3, 0.8}, {4, -0.4}}, 0.7},
        {"median_wavelet", "colour", {{3, 0.5}}, 0.9},
        {"wavelet", "each_channel", {{3, 0.5}}, 0.9},
        {"median_wavelet", "each_channel", {{3, 2.0}, {4, -0.4}}, 0.7, "hard_light"},
        {"median_wavelet", "each_channel", {{5, 3.0}, {6, 3.0}}, 0.0, "hard_light", true},
        {"wavelet", "brightness", {{3, 1.5}}, 0.5, "hard_light", true},
    };
    const Image image = picture(190, 150, 3, true);
    on_each_device([&](GpuDevice& device) {
        if (!takes_part(device)) {
            return;
        }
        // Colour finds nothing to change in one channel, and no device is asked.
        const Run nothing = run_on(device, multiscale(), picture(60, 50, 1, false),
                                   settings_of(multiscale(), adjustments[2]));
        CHECK(nothing.processor);
        CHECK_FALSE(nothing.device);
        for (const Choice& choice : adjustments) {
            CAPTURE(choice.layers, choice.colour);
            const std::array<const Process*, 2> both{&multiscale(),
                                                     &starbench::multiscale_detail_preview()};
            for (const Process* process : both) {
                CAPTURE(process->declaration().identifier);
                const ParameterSet settings = settings_of(*process, choice);
                Image cpu = image;
                process->apply(cpu, settings);
                REQUIRE_FALSE(identical(cpu, image));
                const Run run = run_on(device, *process, image, settings);
                CHECK(identical(run.image, cpu));
                CHECK(run.device);
                CHECK_FALSE(run.processor);
            }
        }
    });
}
