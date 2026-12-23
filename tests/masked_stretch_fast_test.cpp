// SPDX-License-Identifier: GPL-3.0-or-later

// The fast variant of masked_stretch (masked_stretch_fast.comp, GpuAccuracy::fast) against the
// CPU's steps: every sample within the declared tolerance and within the error bound that the
// kernel carries, over the range of the parameters (1 to 1000 steps, midtones from the smallest
// to 1/2, a black point, both protections, one to four channels), on a sky with stars of every
// colour, a ramp of all levels and difficult samples; the pixels the kernel marks computed
// exactly; the result independent of the tiles and the passes and the same in every run; and
// the paths the process takes. The tests run on every usable device with validation
// (test_support.h).

#include "gpu/gpu_common.h"
#include "processes/masked_stretch.h"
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
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using starbench::ExecutionContext;
using starbench::GpuAccuracy;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::fast_masked_marked_bound;
using starbench::detail::fast_masked_tolerance;
using starbench::detail::MaskedChain;
using starbench::detail::StretchProtection;
using starbench::test::on_each_device;

namespace {

constexpr double u = 0x1p-24;

ExecutionContext on_device(GpuDevice& device, std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    context.gpu.accuracy = GpuAccuracy::fast;
    return context;
}

/// A sky of 0.02 to 0.04 with noise and stars of every brightness and colour: grey ones (whose
/// channels tie for the brightest), deep red and blue ones, and cores with one channel just
/// below 1 beside dark ones.
Image star_field(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.0F, 0.002F);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) = 0.02F +
                                    0.02F * static_cast<float>(x) / static_cast<float>(width) +
                                    noise(random);
            }
        }
    }
    const std::size_t count = 4 + width * height / 40;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t x = random() % width;
        const std::size_t y = random() % height;
        const float peak = std::pow(unit(random), 0.5F);
        const unsigned kind = random() % 4;
        for (std::size_t c = 0; c < channels; ++c) {
            float value = peak;
            if (kind == 1) {
                value = c == 0 ? peak : peak * unit(random) * 0.2F;
            } else if (kind == 2) {
                value = c + 1 == channels ? 1.0F - 0.001F * unit(random) : 0.03F * unit(random);
            } else if (kind == 3) {
                value = peak * (0.5F + 0.5F * unit(random));
            }
            image.at(x, y, c) = std::max(image.at(x, y, c), value);
        }
    }
    return image;
}

/// Every channel a ramp over 0 to 1, cubed so that the faint end is dense, each channel in
/// another order: all levels from black to white, against each other.
Image ramp(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    const std::size_t n = width * height;
    for (std::size_t c = 0; c < channels; ++c) {
        const auto plane = image.plane(c);
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t j = (i * (2 * c + 1)) % n;
            const double r = static_cast<double>(j) / static_cast<double>(n - 1);
            plane[i] = static_cast<float>(r * r * r);
        }
    }
    return image;
}

/// Samples that are difficult for the steps: NaN with payloads and both signs, the
/// infinities, both zeros, subnormal floats, the largest float, values at and next to 0, 1 and
/// the black point, values outside 0 to 1 and values just above the black point, among random
/// values in 0..1.
Image difficult(std::size_t width, std::size_t height, std::size_t channels, float black,
                unsigned seed) {
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const std::vector<float> special{std::bit_cast<float>(0x7FC00001U),
                                     std::bit_cast<float>(0xFFC12345U),
                                     std::bit_cast<float>(0x7F800001U),
                                     std::bit_cast<float>(0xFFFFFFFFU),
                                     infinity,
                                     -infinity,
                                     0.0F,
                                     -0.0F,
                                     std::numeric_limits<float>::denorm_min(),
                                     -std::numeric_limits<float>::denorm_min(),
                                     std::numeric_limits<float>::min(),
                                     std::numeric_limits<float>::max(),
                                     1.0F,
                                     0.5F,
                                     std::nextafter(0.5F, 0.0F),
                                     std::nextafter(1.0F, 0.0F),
                                     std::nextafter(1.0F, 2.0F),
                                     black,
                                     std::nextafter(black, 0.0F),
                                     std::nextafter(black, 1.0F),
                                     -3.0F,
                                     7.0F,
                                     1e-30F};
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image image(width, height, channels);
    for (float& sample : image.samples()) {
        sample =
            random() % 3 == 0 ? special[random() % special.size()] : unit(random) * unit(random);
    }
    return image;
}

/// The images side by side in one image of their height (all have the same height).
Image beside(const std::vector<Image>& images) {
    std::size_t width = 0;
    for (const Image& image : images) {
        width += image.width();
    }
    Image result(width, images.front().height(), images.front().channels());
    std::size_t left = 0;
    for (const Image& image : images) {
        for (std::size_t c = 0; c < image.channels(); ++c) {
            for (std::size_t y = 0; y < image.height(); ++y) {
                for (std::size_t x = 0; x < image.width(); ++x) {
                    result.at(left + x, y, c) = image.at(x, y, c);
                }
            }
        }
        left += image.width();
    }
    return result;
}

/// The steps on the CPU (the fastest path, which gives the scalar steps' bits).
Image cpu_steps(const Image& input, const MaskedChain& chain) {
    Image output = input;
    starbench::detail::masked_steps_pixels(chain, input, output, 0, input.plane_size(),
                                           starbench::detail::masked_steps_path());
    return output;
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The largest difference of samples that are numbers in both images; infinity where one is
/// NaN and the other not.
double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const float x = a.samples()[i];
        const float y = b.samples()[i];
        if (std::isnan(x) || std::isnan(y)) {
            if (std::isnan(x) != std::isnan(y)) {
                return std::numeric_limits<double>::infinity();
            }
            continue;
        }
        largest = std::max(largest, std::abs(static_cast<double>(x) - static_cast<double>(y)));
    }
    return largest;
}

struct Agreement {
    double largest_error = 0.0;
    double largest_bound = 0.0;
    std::size_t exact_pixels = 0;
};

/// The fast steps against the CPU's: NaN samples keep their bits; every other sample lies
/// within the tolerance, and within its bound (plus the 3u of the last rounding) where the pixel
/// was not marked; a marked pixel has the CPU's bits.
Agreement check_fast(GpuDevice& device, const Image& input, const MaskedChain& chain,
                     std::size_t steps_per_pass = 0) {
    const ExecutionContext context = on_device(device);
    const starbench::detail::FastMaskedSteps fast =
        starbench::detail::masked_steps_fast_on_device(input, chain, context, steps_per_pass);
    const Image bounds =
        starbench::detail::masked_steps_fast_on_device(input, chain, context, steps_per_pass, true)
            .result;
    const Image cpu = cpu_steps(input, chain);
    Agreement agreement{
        .largest_error = 0.0, .largest_bound = 0.0, .exact_pixels = fast.exact_pixels};
    const std::size_t plane = input.plane_size();
    std::size_t marked = 0;
    for (std::size_t i = 0; i < plane; ++i) {
        bool exact = false;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const std::size_t at = c * plane + i;
            if (!std::isnan(input.samples()[at]) &&
                !(static_cast<double>(bounds.samples()[at]) + 3.0 * u <=
                  fast_masked_marked_bound)) {
                exact = true;
            }
        }
        marked += exact ? 1 : 0;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const std::size_t at = c * plane + i;
            const float in = input.samples()[at];
            const float out = fast.result.samples()[at];
            CAPTURE(i, c, in, cpu.samples()[at], out);
            if (std::isnan(in)) {
                CHECK(same_bits(in, out));
                continue;
            }
            if (exact) {
                CHECK(same_bits(cpu.samples()[at], out));
                continue;
            }
            const double error =
                std::abs(static_cast<double>(out) - static_cast<double>(cpu.samples()[at]));
            const double bound = static_cast<double>(bounds.samples()[at]);
            CAPTURE(error, bound);
            CHECK(error <= bound + 3.0 * u);
            CHECK(error <= fast_masked_tolerance);
            agreement.largest_error = std::max(agreement.largest_error, error);
            agreement.largest_bound = std::max(agreement.largest_bound, bound);
        }
    }
    CHECK(marked == fast.exact_pixels);
    return agreement;
}

} // namespace

TEST_CASE("the fast GPU masked stretch keeps every sample within its bound and its tolerance",
          "[masked_stretch][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        double largest_error = 0.0;
        double largest_bound = 0.0;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            for (const float black : {0.0F, 0.02F}) {
                const Image input = beside(
                    {star_field(40, 24, channels, 3 + static_cast<unsigned>(channels)),
                     ramp(64, 24, channels),
                     difficult(16, 24, channels, black, 9 + static_cast<unsigned>(channels))});
                for (const std::size_t steps :
                     {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{10},
                      std::size_t{100}, std::size_t{1000}}) {
                    for (const double midtone : {1e-12, 1e-4, 0.05, 0.3, 0.49, 0.4999, 0.5}) {
                        for (const auto protection :
                             {StretchProtection::mean, StretchProtection::brightest}) {
                            CAPTURE(channels, black, steps, midtone,
                                    protection == StretchProtection::mean);
                            const MaskedChain chain = MaskedChain::make(static_cast<double>(black),
                                                                        midtone, steps, protection);
                            const Agreement agreement = check_fast(device, input, chain);
                            largest_error = std::max(largest_error, agreement.largest_error);
                            largest_bound = std::max(largest_bound, agreement.largest_bound);
                        }
                    }
                }
            }
        }
        CHECK(largest_bound <= fast_masked_marked_bound);
        WARN("masked_stretch (fast) on " << device.info().name << ": largest error "
                                         << largest_error << ", largest bound kept "
                                         << largest_bound);
    });
}

TEST_CASE("the fast GPU masked stretch computes marked pixels exactly",
          "[masked_stretch][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        // Samples just above a black point of 0, which 32 bits cannot carry through the steps
        // (subnormal floats and spread values below 2^-100), mark their pixels.
        Image input = star_field(23, 17, 3, 21);
        input.at(1, 1, 0) = std::numeric_limits<float>::denorm_min();
        input.at(2, 1, 1) = 1e-35F;
        input.at(3, 1, 2) = std::numeric_limits<float>::min() / 4.0F;
        input.at(4, 1, 0) = 0.0F;
        const MaskedChain chain = MaskedChain::make(0.0, 0.3, 100, StretchProtection::mean);
        const Agreement agreement = check_fast(device, input, chain);
        CHECK(agreement.exact_pixels == 3);
        const starbench::detail::FastMaskedSteps fast =
            starbench::detail::masked_steps_fast_on_device(input, chain, on_device(device));
        const Image cpu = cpu_steps(input, chain);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(same_bits(fast.result.at(1, 1, c), cpu.at(1, 1, c)));
            CHECK(same_bits(fast.result.at(2, 1, c), cpu.at(2, 1, c)));
            CHECK(same_bits(fast.result.at(3, 1, c), cpu.at(3, 1, c)));
        }
        // The stretched subnormal is far from 0, which a flushed one would have stayed.
        CHECK(cpu.at(1, 1, 0) > 0.0F);
    });
}

TEST_CASE("the fast GPU masked stretch does not depend on the tiles, the passes or the run",
          "[masked_stretch][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        const Image input = beside({star_field(31, 19, 3, 5), difficult(7, 19, 3, 0.0F, 6)});
        for (const auto protection : {StretchProtection::mean, StretchProtection::brightest}) {
            const MaskedChain chain = MaskedChain::make(0.01, 0.45, 60, protection);
            const Image whole =
                starbench::detail::masked_steps_fast_on_device(input, chain, on_device(device))
                    .result;
            const auto same = [&whole](const Image& other) {
                return std::equal(whole.samples().begin(), whole.samples().end(),
                                  other.samples().begin(), same_bits);
            };
            CHECK(
                same(starbench::detail::masked_steps_fast_on_device(input, chain, on_device(device))
                         .result));
            for (const std::size_t tile : {std::size_t{97}, std::size_t{31}, std::size_t{5}}) {
                for (const std::size_t per_pass :
                     {std::size_t{0}, std::size_t{1}, std::size_t{7}, std::size_t{59}}) {
                    CAPTURE(tile, per_pass);
                    CHECK(same(starbench::detail::masked_steps_fast_on_device(
                                   input, chain, on_device(device, tile), per_pass)
                                   .result));
                }
            }
        }
    });
}

TEST_CASE("the fast GPU masked stretch takes smaller tiles where little memory is free",
          "[masked_stretch][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        const Image input = star_field(61, 47, 3, 7);
        const MaskedChain chain = MaskedChain::make(0.01, 0.45, 40, StretchProtection::mean);
        const Image whole =
            starbench::detail::masked_steps_fast_on_device(input, chain, on_device(device)).result;
        // The input, the output and two scratch planes of floats take 48 bytes per pixel.
        auto allowance = starbench::detail::gpu_memory_allowance(device);
        allowance.bytes = 48 * input.plane_size() / 5;
        starbench::detail::fix_gpu_memory_allowance(device, allowance);
        const Image tiled =
            starbench::detail::masked_steps_fast_on_device(input, chain, on_device(device)).result;
        starbench::detail::fix_gpu_memory_allowance(device, std::nullopt);
        CHECK(std::equal(whole.samples().begin(), whole.samples().end(), tiled.samples().begin(),
                         same_bits));
    });
}

TEST_CASE("the fast GPU masked stretch: what the process computes where",
          "[masked_stretch][gpu][fast]") {
    const Process& stretch = *starbench::find_process("masked_stretch");
    on_each_device([&](GpuDevice& device) {
        ParameterSet parameters = stretch.default_parameters();
        parameters.set("steps", std::int64_t{300});
        const auto apply = [&](const Image& input, GpuAccuracy accuracy,
                               std::vector<std::string>* messages = nullptr) {
            ExecutionContext context = on_device(device);
            context.gpu.accuracy = accuracy;
            if (messages != nullptr) {
                context.messages = [messages](std::string_view message) {
                    messages->emplace_back(message);
                };
            }
            Image result = input;
            stretch.apply(result, parameters, context);
            return result;
        };
        const auto cpu = [&](const Image& input) {
            Image result = input;
            stretch.apply(result, parameters);
            return result;
        };
        const auto said_fast = [](const std::vector<std::string>& messages) {
            return std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
                return message.find("in 32-bit floating point") != std::string::npos;
            });
        };

        // Colour: the fast kernel, within the tolerance, and it says so.
        const Image colour = star_field(120, 80, 3, 31);
        std::vector<std::string> messages;
        const Image fast = apply(colour, GpuAccuracy::fast, &messages);
        const Image exact = cpu(colour);
        CHECK(said_fast(messages));
        CHECK(largest_difference(fast, exact) <= fast_masked_tolerance);
        CHECK_FALSE(std::equal(fast.samples().begin(), fast.samples().end(),
                               exact.samples().begin(), same_bits));
        // The reference on the device is the CPU's, bit for bit.
        CHECK(std::equal(exact.samples().begin(), exact.samples().end(),
                         apply(colour, GpuAccuracy::reference).samples().begin(), same_bits));

        // One channel of floats: the fast kernel as well.
        Image mono = star_field(120, 80, 1, 32);
        messages.clear();
        CHECK(largest_difference(apply(mono, GpuAccuracy::fast, &messages), cpu(mono)) <=
              fast_masked_tolerance);
        CHECK(said_fast(messages));

        // One channel of 16-bit data: each distinct value once on the CPU, exactly, whatever the
        // accuracy.
        for (float& sample : mono.samples()) {
            sample = std::round(std::clamp(sample, 0.0F, 1.0F) * 65535.0F) / 65535.0F;
        }
        const Image large = [&mono] {
            Image tiled(480, 320, 1);
            for (std::size_t y = 0; y < 320; ++y) {
                for (std::size_t x = 0; x < 480; ++x) {
                    tiled.at(x, y, 0) = mono.at(x % 120, y % 80, 0);
                }
            }
            return tiled;
        }();
        messages.clear();
        const Image table = apply(large, GpuAccuracy::fast, &messages);
        CHECK_FALSE(said_fast(messages));
        const Image table_cpu = cpu(large);
        CHECK(std::equal(table.samples().begin(), table.samples().end(),
                         table_cpu.samples().begin(), same_bits));

        // Five channels: the CPU's steps.
        const Image five = star_field(40, 30, 5, 33);
        const Image five_fast = apply(five, GpuAccuracy::fast);
        const Image five_cpu = cpu(five);
        CHECK(std::equal(five_fast.samples().begin(), five_fast.samples().end(),
                         five_cpu.samples().begin(), same_bits));
    });
}
