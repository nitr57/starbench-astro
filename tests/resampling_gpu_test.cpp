// SPDX-License-Identifier: GPL-3.0-or-later

// The resampling of registration on a GPU device (frames/resampling_device.h) against the CPU's,
// bit for bit: turns, scales, perspective and distortion, holes, ringing limits, frames narrower
// than a work group, strips and pieces, what the device leaves to the CPU, failures, memory and
// cancellation; register_frames as a whole; and the sine and root of frames/resampling_kernel.h
// against the C++ library's.

#include "frame_test_support.h"
#include "frames/resampling_device.h"
#include "frames/resampling_kernel.h"
#include "gpu/float64_way.h"
#include "gpu/gpu_common.h"
#include "star_field_support.h"
#include "test_support.h"

#include <starbench/gpu.h>
#include <starbench/image_io.h>
#include <starbench/registration.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::FrameTransform;
using starbench::GpuDevice;
using starbench::Image;
using starbench::Interpolation;
using starbench::ResamplingOptions;
using starbench::detail::DeviceResampling;
using starbench::detail::FrameOnDevice;
using starbench::test::identical;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;

namespace {

/// Noise on a sky with stars of one to three pixels, some brighter than 1.
Image sky(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.1, 0.004);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (std::size_t c = 0; c < channels; ++c) {
        for (float& value : image.plane(c)) {
            value = static_cast<float>(noise(random));
        }
    }
    const std::size_t stars = 2 + width * height / 300;
    for (std::size_t s = 0; s < stars; ++s) {
        const double x = unit(random) * static_cast<double>(width);
        const double y = unit(random) * static_cast<double>(height);
        const double peak = 0.02 + 1.4 * std::pow(unit(random), 4);
        const double sigma = 0.4 + unit(random);
        for (std::size_t j = 0; j < height; ++j) {
            for (std::size_t i = 0; i < width; ++i) {
                const double dx = static_cast<double>(i) + 0.5 - x;
                const double dy = static_cast<double>(j) + 0.5 - y;
                const double r = (dx * dx + dy * dy) / (2.0 * sigma * sigma);
                if (r < 20.0) {
                    for (std::size_t c = 0; c < channels; ++c) {
                        image.at(i, j, c) += static_cast<float>(peak * std::exp(-r) /
                                                                static_cast<double>(c + 1));
                    }
                }
            }
        }
    }
    return image;
}

/// Samples that are not finite, alone and in blocks, and zeros of both signs, subnormal numbers
/// and the largest floats.
void add_special_samples(Image& image) {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const std::array<float, 9> values{nan,
                                      infinity,
                                      -infinity,
                                      0.0F,
                                      -0.0F,
                                      std::numeric_limits<float>::denorm_min(),
                                      -std::numeric_limits<float>::denorm_min(),
                                      std::numeric_limits<float>::max(),
                                      -std::numeric_limits<float>::max()};
    std::size_t next = 0;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        const auto plane = image.plane(c);
        for (std::size_t i = 17 * (c + 1); i < plane.size(); i += 71) {
            plane[i] = values[next++ % values.size()];
        }
        const std::size_t last = std::min(image.height() / 2 + 6, image.height());
        for (std::size_t j = image.height() / 2; j < last; ++j) {
            for (std::size_t i = image.width() / 3;
                 i < std::min(image.width() / 3 + 7, image.width()); ++i) {
                image.at(i, j, c) = j % 2 == 0 ? nan : (i % 2 == 0 ? 0.0F : -0.0F);
            }
        }
    }
}

FrameTransform transform_of(const std::array<double, 9>& matrix) {
    FrameTransform transform = FrameTransform::identity();
    transform.matrix = matrix;
    return transform;
}

/// A turn by degrees and a scale about the middle of the frame, then a shift.
std::array<double, 9> turn(double degrees, double scale, double dx, double dy, double width,
                           double height) {
    const double angle = degrees * 3.14159265358979 / 180.0;
    const double c = scale * std::cos(angle);
    const double s = scale * std::sin(angle);
    return {c,  -s,  width / 2.0 - c * width / 2.0 + s * height / 2.0 + dx,
            s,  c,   height / 2.0 - s * width / 2.0 - c * height / 2.0 + dy,
            0., 0.0, 1.0};
}

/// A distortion of a few pixels that varies over the frame.
std::shared_ptr<const starbench::DistortionModel> distortion(double width, double height) {
    auto model = std::make_shared<starbench::DistortionModel>();
    model->centre = {width / 2.0, height / 2.0};
    model->scale = 2.0 / width;
    model->bounds = {0.0, 0.0, width, height};
    model->nodes = {{-0.8, -0.6}, {0.7, -0.5}, {0.1, 0.2}, {-0.5, 0.7}, {0.8, 0.6}};
    model->weights = {{0.9, -0.4}, {-0.7, 0.6}, {0.5, 0.8}, {-1.1, -0.5}, {0.4, -0.5}};
    model->affine_x = {0.8, 0.01, -0.3};
    model->affine_y = {-1.2, 0.2, 0.02};
    return model;
}

ExecutionContext context_on(GpuDevice& device, std::size_t max_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_pixels;
    return context;
}

struct Resampled {
    Image image;
    FrameOnDevice on;
    std::string note;
};

/// The frame resampled with a run of its own on the device, which has room for the frame's width
/// also where the result is far narrower.
Resampled on_device(GpuDevice& device, const Image& frame, const FrameTransform& transform,
                    std::size_t width, std::size_t height, const ResamplingOptions& options,
                    std::size_t max_pixels = 0) {
    const ExecutionContext context = context_on(device, max_pixels);
    DeviceResampling run(context, options.interpolation, std::max(width, frame.width()), height,
                         frame.channels(), 1);
    FrameOnDevice on{.device = &run};
    Image image = starbench::detail::resample_frame_shared(frame, transform, width, height,
                                                           options, ExecutionContext{}, on);
    return {std::move(image), on, run.note()};
}

constexpr std::array<Interpolation, 2> kernels{Interpolation::bicubic, Interpolation::lanczos3};

/// Whether a run on the device resamples there without the emulation forced.
bool divides_natively(GpuDevice& device) {
    return device.info().float64 &&
           starbench::detail::float64_way(device,
                                          starbench::detail::Float64Arithmetic::with_division) ==
               starbench::detail::Float64Way::native;
}

/// Lets a device that has only the emulation, which runs refuse otherwise, take part with it.
void take_emulation(GpuDevice& device) {
    if (device.info().float64 && !divides_natively(device)) {
        starbench::detail::force_float64_emulation(device, true);
    }
}

} // namespace

TEST_CASE("The sine and the root of the resampling kernels agree with the library's",
          "[registration]") {
    using starbench::detail::resampling_lanczos3;
    using starbench::detail::resampling_widening;
    double worst_weight = 0.0;
    for (int k = -350'000; k <= 350'000; ++k) {
        const double t = static_cast<double>(k) * 1e-5 + 3e-7;
        worst_weight =
            std::max(worst_weight, std::abs(resampling_lanczos3(t) -
                                            starbench::detail::kernel(Interpolation::lanczos3, t)));
    }
    CHECK(worst_weight < 1e-15);
    for (int k = -4; k <= 4; ++k) {
        CHECK(resampling_lanczos3(k) == (k == 0 ? 1.0 : 0.0));
    }
    double worst_root = 0.0;
    for (int k = 0; k <= 400'000; ++k) {
        const double a = static_cast<double>(k) * 1e-5;
        const double expected = std::max(1.0, std::hypot(a, 0.3));
        worst_root = std::max(worst_root, std::abs(resampling_widening(a, 0.3) / expected - 1.0));
    }
    CHECK(worst_root < 1e-15);

    // The root in units in the last place, also at whole and simple fractional widenings. How far
    // it is off comes from its square less those of a and b, which a fused multiplication and
    // addition give exactly.
    double worst_units = 0.0;
    for (const double scale : {1.0, 1.0001, 1.25, 4.0 / 3.0, 1.5, 1.75, 1.99, 2.0}) {
        for (int k = 0; k < 20'000; ++k) {
            const double angle = 3.2e-4 * k;
            const double a = scale * std::cos(angle);
            const double b = scale * std::sin(angle);
            const double root = resampling_widening(a, b);
            if (root == 1.0 || a * a + b * b >= starbench::detail::most_widening_square) {
                continue;
            }
            const double larger = std::max(std::abs(a), std::abs(b));
            const double smaller = std::min(std::abs(a), std::abs(b));
            const double excess =
                ((root * root - larger * larger) - smaller * smaller) +
                ((std::fma(root, root, -root * root) - std::fma(larger, larger, -larger * larger)) -
                 std::fma(smaller, smaller, -smaller * smaller));
            const double unit = std::numeric_limits<double>::epsilon();
            worst_units = std::max(worst_units, std::abs(excess) / (2.0 * root) / unit);
        }
    }
    CHECK(worst_units > 0.4);
    CHECK(worst_units < 1.0);
    for (const double scale : {1.0001, 1.25, 4.0 / 3.0, 1.5, 1.75, 1.99}) {
        CHECK(resampling_widening(scale, 0.0) == scale);
        CHECK(resampling_widening(0.0, -scale) == scale);
    }
    // From just below 2 on it is the library's, which drizzle takes.
    for (const double angle : {0.0052, 0.3, 0.7, 1.1, 1.493}) {
        for (const double scale : {2.0, 2.5, 3.0}) {
            const double a = scale * std::cos(angle);
            const double b = scale * std::sin(angle);
            CHECK(resampling_widening(a, b) == std::hypot(a, b));
        }
    }
    CHECK(resampling_widening(1.0, 0.0) == 1.0);
    CHECK(resampling_widening(0.0, -1.0) == 1.0);
    CHECK(resampling_widening(0.6, 0.7) == 1.0);
    CHECK(resampling_widening(0.0, 2.0) == 2.0);
}

TEST_CASE("The GPU resamples frames as the CPU does, bit for bit", "[registration][gpu]") {
    constexpr std::size_t width = 201;
    constexpr std::size_t height = 131;
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    std::vector<FrameTransform> transforms{
        transform_of(turn(0.0, 1.0, 0.0, 0.0, w, h)),
        transform_of(turn(0.0, 1.0, 3.0, -2.0, w, h)),
        transform_of(turn(0.0, 1.0, 0.5, 0.25, w, h)),
        transform_of(turn(0.23, 1.0003, 12.3, -7.7, w, h)),
        transform_of(turn(90.0, 1.0, 0.0, 0.0, w, h)),
        transform_of(turn(179.3, 0.7, 4.0, 5.0, w, h)),
        transform_of(turn(37.0, 1.4, -3.0, 2.0, w, h)),
        transform_of(turn(-3.0, 1.97, 1.0, 2.0, w, h)),
        // A mirrored map, one with a last row that is not 0, 0, 1, and perspectives, one of
        // which has pixels beyond its horizon.
        transform_of({-1.01, 0.02, w, 0.01, 0.99, 0.4, 0.0, 0.0, 1.0}),
        transform_of({1.5, 0.1, 3.0, -0.1, 1.5, 5.0, 0.0, 0.0, 1.5}),
        transform_of({1.0, 0.03, 2.0, -0.02, 1.1, 3.0, 2e-4, -1e-4, 1.0}),
        transform_of({1.0, 0.0, 0.0, 0.0, 1.0, 0.0, -0.007, 0.0, 1.1}),
    };
    transforms.push_back(transforms[3]);
    transforms.back().distortion = distortion(w, h);
    transforms.push_back(transforms[10]);
    transforms.back().distortion = distortion(w, h);
    // Widenings at which taps enter the kernel, computed by both sides for every pixel, since the
    // last row is not 0, 0, 1; and just below 2, where the device still takes part. One image.
    const std::size_t widenings = transforms.size();
    for (const auto& [degrees, scale] : {std::pair{33.0, 1.0}, std::pair{4.0, 1.25},
                                         std::pair{-61.0, 1.5}, std::pair{8.15, 1.9999999}}) {
        transforms.push_back(transform_of(turn(degrees, scale, 0.0, 0.0, w, h)));
        transforms.back().matrix[6] = 1e-30;
    }
    // Twice the cosine and the sine of 8.15 degrees: a widening of 2 but for the rounding, which
    // is the library's without a perspective; with one the device leaves the frame in any case.
    const std::size_t reduced = transforms.size();
    const bool rounds_to_two = std::hypot(1.9798006424765029, 0.28353027360341293) >= 2.0;
    for (const double tilt : {0.0, 1e-30}) {
        transforms.push_back(transform_of({1.9798006424765029, -0.28353027360341293, 20.0,
                                           0.28353027360341293, 1.9798006424765029, -30.0, tilt,
                                           0.0, 1.0}));
    }
    Image colour = sky(width, height, 3, 5);
    Image special = sky(width, height, 3, 6);
    add_special_samples(special);
    Image grey = sky(width, height, 1, 7);
    add_special_samples(grey);
    const Image four = sky(width, height, 4, 8);
    const std::array<const Image*, 4> images{&colour, &special, &grey, &four};
    on_each_float64_way([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        for (const Interpolation interpolation : kernels) {
            for (std::size_t t = 0; t < transforms.size(); ++t) {
                for (const double limit : {0.3, 0.0, 1.0}) {
                    if (limit != 0.3 && t % 4 != 3) {
                        continue;
                    }
                    ResamplingOptions options;
                    options.interpolation = interpolation;
                    options.ringing_limit = limit;
                    for (const Image* frame : images) {
                        if ((frame == &four && t % 3 != 0) ||
                            (frame != &colour && t >= widenings)) {
                            continue;
                        }
                        CAPTURE(t, limit, static_cast<int>(interpolation), frame->channels(),
                                frame == &special);
                        const Resampled gpu =
                            on_device(device, *frame, transforms[t], width, height, options);
                        CHECK(identical(gpu.image,
                                        starbench::resample_frame(*frame, transforms[t], width,
                                                                  height, options)));
                        // The identity needs no pass; the perspective with a horizon widens the
                        // kernel by more than 2 near it.
                        const bool wide = t == 11 || t > reduced || (t == reduced && rounds_to_two);
                        CHECK(gpu.on.passes == (t == 0 ? 0U : 1U));
                        CHECK(gpu.on.left == (wide ? 1U : 0U));
                        CHECK(gpu.note.empty() == !wide);
                    }
                }
            }
        }
    });
}

TEST_CASE("The GPU resamples frames of every width and size onto the reference's",
          "[registration][gpu]") {
    const std::vector<std::array<std::size_t, 4>> sizes{
        {1, 1, 7, 5},     {1, 40, 40, 1},   {5, 3, 64, 9},    {63, 20, 65, 20},
        {64, 2, 128, 11}, {129, 33, 40, 70}, {200, 50, 130, 97}, {40, 90, 1, 90}};
    on_each_float64_way([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        for (const auto& [source_width, source_height, width, height] : sizes) {
            const Image frame = sky(source_width, source_height, 2, 11);
            const FrameTransform transform =
                transform_of({0.99, 0.04, -0.7, -0.03, 1.02, 0.4, 0.0, 0.0, 1.0});
            for (const Interpolation interpolation : kernels) {
                CAPTURE(source_width, source_height, width, height,
                        static_cast<int>(interpolation));
                ResamplingOptions options;
                options.interpolation = interpolation;
                const Resampled gpu = on_device(device, frame, transform, width, height, options);
                CHECK(gpu.on.left == 0);
                CHECK(identical(gpu.image, starbench::resample_frame(frame, transform, width,
                                                                     height, options)));
            }
        }
    });
}

TEST_CASE("Strips and pieces of a frame give the GPU's result unchanged", "[registration][gpu]") {
    constexpr std::size_t width = 150;
    constexpr std::size_t height = 113;
    // Noise alone: with a ringing limit of 0 the clamp changes far more pixels than the buffer of
    // notes holds.
    const Image noise = sky(width, height, 3, 21);
    const std::vector<std::array<double, 9>> matrices{
        turn(0.4, 1.001, 2.3, -5.6, width, height), turn(91.0, 1.0, 0.3, 0.2, width, height),
        turn(180.2, 1.1, 0.3, 40.0, width, height),
        {1.0, 0.03, 2.0, -0.02, 1.1, 3.0, 2e-4, -1e-4, 1.0}};
    on_each_device([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        for (const auto& matrix : matrices) {
            for (const bool distorted : {false, true}) {
                for (const double limit : {0.0, 0.3}) {
                    FrameTransform transform = transform_of(matrix);
                    if (distorted) {
                        transform.distortion = distortion(width, height);
                    }
                    ResamplingOptions options;
                    options.ringing_limit = limit;
                    const Image cpu =
                        starbench::resample_frame(noise, transform, width, height, options);
                    for (const std::size_t rows : {0U, 1U, 7U, 64U}) {
                        CAPTURE(matrix[0], distorted, limit, rows);
                        const Resampled gpu = on_device(device, noise, transform, width, height,
                                                        options, rows * width);
                        CHECK(gpu.on.left == 0);
                        CHECK(identical(gpu.image, cpu));
                    }
                }
            }
        }
        // Less than a row at a time: the CPU, and the report says so.
        const FrameTransform transform = transform_of(matrices[0]);
        const Resampled none =
            on_device(device, noise, transform, width, height, ResamplingOptions{}, width - 1);
        CHECK(none.on.left == 1);
        CHECK_THAT(none.note, ContainsSubstring("too large for the memory"));
        CHECK(identical(none.image, starbench::resample_frame(noise, transform, width, height,
                                                              ResamplingOptions{})));
    });
}

TEST_CASE("The CPU resamples what the GPU does not take", "[registration][gpu]") {
    constexpr std::size_t width = 90;
    constexpr std::size_t height = 70;
    const FrameTransform shift = transform_of({1.0, 0.0, 0.4, 0.0, 1.0, 0.7, 0.0, 0.0, 1.0});
    on_each_device([&](GpuDevice& device) {
        const Image frame = sky(width, height, 3, 31);
        for (const Interpolation interpolation :
             {Interpolation::nearest, Interpolation::bilinear}) {
            ResamplingOptions options;
            options.interpolation = interpolation;
            const Resampled result = on_device(device, frame, shift, width, height, options);
            CHECK(result.on.left == 1);
            CHECK_THAT(result.note, ContainsSubstring("bicubic and Lanczos-3 interpolations only"));
            CHECK(identical(result.image, starbench::resample_frame(frame, shift, width, height,
                                                                    options)));
        }
        if (!device.info().float64) {
            const Resampled result =
                on_device(device, frame, shift, width, height, ResamplingOptions{});
            CHECK_THAT(result.note, ContainsSubstring("no 64-bit floating point"));
            return;
        }
        if (!divides_natively(device)) {
            const Resampled result =
                on_device(device, frame, shift, width, height, ResamplingOptions{});
            CHECK(result.on.left == 1);
            CHECK_THAT(result.note, ContainsSubstring("exactly only in slow emulation"));
            CHECK(identical(result.image, starbench::resample_frame(frame, shift, width, height,
                                                                    ResamplingOptions{})));
        }
        take_emulation(device);
        const FrameTransform wide = transform_of({2.0, 0.0, 0.4, 0.0, 1.0, 0.7, 0.0, 0.0, 1.0});
        const Resampled reduced =
            on_device(device, frame, wide, width / 2, height, ResamplingOptions{});
        CHECK(reduced.on.left == 1);
        CHECK_THAT(reduced.note, ContainsSubstring("whose scale reduces them by 2 or more"));
        CHECK(identical(reduced.image, starbench::resample_frame(frame, wide, width / 2, height,
                                                                 ResamplingOptions{})));
        const Image planes = sky(width, height, 5, 32);
        const Resampled many =
            on_device(device, planes, shift, width, height, ResamplingOptions{});
        CHECK(many.on.left == 1);
        CHECK_THAT(many.note, ContainsSubstring("more than 4 channels"));
        CHECK(identical(many.image, starbench::resample_frame(planes, shift, width, height,
                                                              ResamplingOptions{})));
    });
}

TEST_CASE("Resampling keeps to the GPU memory it may take and survives failures",
          "[registration][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::GpuMemoryAllowance;
    constexpr std::size_t width = 300;
    constexpr std::size_t height = 260;
    const Image frame = sky(width, height, 3, 41);
    const FrameTransform transform = transform_of(turn(0.3, 1.0, 1.7, 2.2, width, height));
    const Image cpu =
        starbench::resample_frame(frame, transform, width, height, ResamplingOptions{});
    on_each_device([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        const std::uint64_t memory = device.info().device_local_memory;
        const auto allow = [&](std::uint64_t bytes) {
            fix_gpu_memory_allowance(device, GpuMemoryAllowance{.bytes = bytes,
                                                                .device_memory = memory,
                                                                .free = std::nullopt});
        };
        // The whole frame takes some 2.4 MB: strips within 1.2 MB, and nothing within 100 kB.
        allow(1'200'000);
        const Resampled strips =
            on_device(device, frame, transform, width, height, ResamplingOptions{});
        allow(100'000);
        const Resampled refused =
            on_device(device, frame, transform, width, height, ResamplingOptions{});
        allow(std::uint64_t{1} << 30U);
        fail_gpu_buffer_allocations(device, true);
        const Resampled failed =
            on_device(device, frame, transform, width, height, ResamplingOptions{});
        // A run whose device failed holds none of its memory any more.
        {
            DeviceResampling run(context_on(device), Interpolation::lanczos3, width, height, 3, 2);
            CHECK(starbench::detail::gpu_memory_reserved(device).second > 0);
            FrameOnDevice on{.device = &run};
            CHECK(identical(starbench::detail::resample_frame_shared(frame, transform, width,
                                                                     height, ResamplingOptions{},
                                                                     ExecutionContext{}, on),
                            cpu));
            CHECK(on.left == 1);
            CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
        }
        fail_gpu_buffer_allocations(device, false);
        fix_gpu_memory_allowance(device, std::nullopt);
        // More rows than one submission's work groups may be.
        const std::size_t tall = std::size_t{device.info().max_work_groups[1]} + 40;
        if (tall < 100'000) {
            const Image tower = sky(3, tall, 1, 42);
            const FrameTransform shift =
                transform_of({1.0, 0.0, 0.3, 0.0, 1.0, 0.4, 0.0, 0.0, 1.0});
            const Resampled high =
                on_device(device, tower, shift, 3, tall, ResamplingOptions{});
            CHECK(high.on.left == 0);
            CHECK(identical(high.image, starbench::resample_frame(tower, shift, 3, tall,
                                                                  ResamplingOptions{})));
        }
        CHECK(strips.on.left == 0);
        CHECK(strips.note.empty());
        CHECK(identical(strips.image, cpu));
        CHECK(refused.on.left == 1);
        CHECK_THAT(refused.note, ContainsSubstring("The frames were resampled on the CPU: the GPU "
                                                   "device " +
                                                   device.info().name + " has "));
        CHECK_THAT(refused.note, ContainsSubstring("too little for 64 rows of the frames."));
        CHECK(identical(refused.image, cpu));
        CHECK(failed.on.left == 1);
        CHECK_THAT(failed.note, ContainsSubstring("failed ("));
        CHECK_THAT(failed.note, ContainsSubstring("not enough free memory for a buffer"));
        CHECK(identical(failed.image, cpu));
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
        // The device works on afterwards.
        CHECK(on_device(device, frame, transform, width, height, ResamplingOptions{}).on.left == 0);
    });
}

TEST_CASE("Frames resampled at once share the GPU", "[registration][gpu]") {
    constexpr std::size_t width = 260;
    constexpr std::size_t height = 190;
    constexpr std::size_t frames = 8;
    std::vector<Image> inputs;
    std::vector<FrameTransform> transforms;
    std::vector<Image> expected;
    for (std::size_t k = 0; k < frames; ++k) {
        // Frames of several sizes and channels, so that the sets of buffers are made anew.
        inputs.push_back(sky(width + 30 * (k % 3), height, k % 2 == 0 ? 3 : 1,
                             static_cast<unsigned>(50 + k)));
        transforms.push_back(
            transform_of(turn(0.2 * static_cast<double>(k), 1.0, 1.3, -2.1, width, height)));
        expected.push_back(starbench::resample_frame(inputs[k], transforms[k], width, height,
                                                     ResamplingOptions{}));
    }
    on_each_device([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        DeviceResampling run(context_on(device), Interpolation::lanczos3, width, height, 3, frames);
        std::vector<Image> results(frames);
        std::atomic<std::size_t> left{0};
        std::vector<std::thread> threads;
        for (std::size_t k = 0; k < frames; ++k) {
            threads.emplace_back([&, k] {
                ExecutionContext context;
                context.thread_limit = 2;
                FrameOnDevice on{.device = &run};
                results[k] = starbench::detail::resample_frame_shared(
                    inputs[k], transforms[k], width, height, ResamplingOptions{}, context, on);
                left += on.left;
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        CHECK(left.load() == 0);
        for (std::size_t k = 0; k < frames; ++k) {
            CAPTURE(k);
            CHECK(identical(results[k], expected[k]));
        }
        // A cancelled run ends as on the CPU, and the next frame finds the device free.
        std::atomic<bool> cancel{true};
        ExecutionContext cancelled;
        cancelled.cancel = &cancel;
        FrameOnDevice on{.device = &run};
        CHECK_THROWS_AS(starbench::detail::resample_frame_shared(inputs[0], transforms[0], width,
                                                                 height, ResamplingOptions{},
                                                                 cancelled, on),
                        starbench::ProcessCancelled);
        FrameOnDevice again{.device = &run};
        CHECK(identical(starbench::detail::resample_frame_shared(inputs[0], transforms[0], width,
                                                                 height, ResamplingOptions{},
                                                                 ExecutionContext{}, again),
                        expected[0]));
        CHECK(again.left == 0);
    });
}

TEST_CASE("Frames that share a GPU survive its failure and a cancellation in the middle",
          "[registration][gpu]") {
    constexpr std::size_t width = 260;
    constexpr std::size_t height = 190;
    constexpr std::size_t frames = 6;
    const Image frame = sky(width, height, 3, 61);
    // Of the buffers for the two frames neither holds what the other needs, so that they are made
    // again whenever a set changes from one to the other.
    const Image wide = sky(800, height, 1, 62);
    const FrameTransform transform = transform_of(turn(0.4, 1.0, 1.3, -2.1, width, height));
    const Image expected =
        starbench::resample_frame(frame, transform, width, height, ResamplingOptions{});
    const Image expected_wide =
        starbench::resample_frame(wide, transform, width, height, ResamplingOptions{});
    on_each_device([&](GpuDevice& device) {
        take_emulation(device);
        if (!device.info().float64) {
            return;
        }
        std::size_t failed_in_the_middle = 0;
        std::size_t cancelled_in_the_middle = 0;
        for (const bool cancels : {false, true}) {
            for (int round = 0; round < 6; ++round) {
                CAPTURE(cancels, round);
                DeviceResampling run(context_on(device), Interpolation::lanczos3, width, height,
                                     3, frames);
                std::atomic<bool> cancel{false};
                std::atomic<std::size_t> done{0};
                std::atomic<std::size_t> wrong{0};
                std::atomic<std::size_t> cancelled{0};
                std::vector<std::thread> threads;
                for (std::size_t k = 0; k < frames; ++k) {
                    threads.emplace_back([&, k] {
                        ExecutionContext context;
                        context.thread_limit = 1;
                        context.cancel = &cancel;
                        // The two in turn.
                        for (std::size_t i = 0; i < 4; ++i) {
                            const bool other = (k + i) % 2 == 1;
                            FrameOnDevice on{.device = &run};
                            try {
                                const Image image = starbench::detail::resample_frame_shared(
                                    other ? wide : frame, transform, width, height,
                                    ResamplingOptions{}, context, on);
                                wrong += identical(image, other ? expected_wide : expected) ? 0 : 1;
                            } catch (const starbench::ProcessCancelled&) {
                                ++cancelled;
                            }
                            ++done;
                        }
                    });
                }
                // After some frames, a few more each round.
                while (done.load() < static_cast<std::size_t>(round) * 3) {
                    std::this_thread::yield();
                }
                if (cancels) {
                    cancel = true;
                } else {
                    starbench::detail::fail_gpu_buffer_allocations(device, true);
                }
                for (std::thread& thread : threads) {
                    thread.join();
                }
                starbench::detail::fail_gpu_buffer_allocations(device, false);
                CHECK(wrong.load() == 0);
                CHECK((cancels || cancelled.load() == 0));
                if (!run.note().empty()) {
                    CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
                    failed_in_the_middle += round > 0 ? 1U : 0U;
                }
                cancelled_in_the_middle += round > 0 && cancelled.load() > 0 ? 1U : 0U;
            }
        }
        CHECK(failed_in_the_middle > 0);
        CHECK(cancelled_in_the_middle > 0);
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
    });
}

TEST_CASE("register_frames gives the same files with and without a GPU", "[registration][gpu]") {
    constexpr std::size_t width = 320;
    constexpr std::size_t height = 240;
    const auto directory = starbench::test::fresh_directory("resampling_gpu_register");
    const std::vector<starbench::test::FieldStar> field =
        starbench::test::star_field(width, height, 220, 21);
    const std::array<std::array<double, 4>, 4> poses{{{0.0, 1.0, 0.0, 0.0},
                                                      {2.5, 1.0, 11.4, -6.2},
                                                      {180.0, 1.0, -3.3, 4.4},
                                                      {-1.2, 1.0, 0.7, 19.0}}};
    std::vector<std::filesystem::path> frames;
    for (std::size_t k = 0; k < poses.size(); ++k) {
        // Colour frames, their channels a little apart.
        Image frame(width, height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            starbench::test::FrameSettings settings;
            settings.seed = static_cast<unsigned>(10 * k + c);
            settings.transform =
                starbench::test::matrix_transform(starbench::test::similarity_matrix(
                    width, height, poses[k][0], poses[k][1],
                    poses[k][2] + 0.2 * static_cast<double>(c), poses[k][3]));
            const Image plane = starbench::test::render_frame(field, settings);
            std::copy(plane.plane(0).begin(), plane.plane(0).end(), frame.plane(c).begin());
        }
        frames.push_back(starbench::test::save_frame(
            frame, directory / ("light_" + std::to_string(k) + ".fits")));
    }
    std::size_t runs = 0;
    const auto run = [&](GpuDevice* device, bool align, Interpolation interpolation,
                         std::size_t budget) {
        starbench::RegistrationOptions options;
        options.reference = frames[0];
        options.align_channels = align;
        options.interpolation = interpolation;
        starbench::RegistrationOutput output;
        output.directory = directory / ("run_" + std::to_string(runs++));
        output.memory_budget = budget;
        ExecutionContext context;
        context.thread_limit = 6;
        context.gpu.device = device;
        return starbench::register_frames(frames, options, output, context);
    };
    const auto check_same = [](const starbench::RegistrationReport& a,
                               const starbench::RegistrationReport& b) {
        REQUIRE(a.registered == 4);
        REQUIRE(b.registered == 4);
        for (std::size_t k = 0; k < 4; ++k) {
            CAPTURE(k);
            CHECK(identical(starbench::load_image(a.frames[k].output),
                            starbench::load_image(b.frames[k].output)));
        }
        CHECK(a.warnings == b.warnings);
    };
    on_each_device([&](GpuDevice& device) {
        // Whatever other programs leave of the device's memory.
        starbench::detail::fix_gpu_memory_allowance(
            device, starbench::detail::GpuMemoryAllowance{
                        .bytes = std::uint64_t{1} << 30U,
                        .device_memory = device.info().device_local_memory,
                        .free = std::nullopt});
        for (const bool align : {false, true}) {
            const auto cpu = run(nullptr, align, Interpolation::lanczos3, 1U << 30U);
            CHECK(cpu.device.empty());
            CHECK(cpu.device_frames == 0);
            CHECK(cpu.device_note.empty());
            for (const std::size_t budget : {std::size_t{1}, std::size_t{1} << 30U}) {
                CAPTURE(align, budget);
                const auto gpu = run(&device, align, Interpolation::lanczos3, budget);
                check_same(gpu, cpu);
                if (divides_natively(device)) {
                    CHECK(gpu.device == device.info().name);
                    // The reference is resampled only where its channels are aligned.
                    CHECK(gpu.device_frames == (align ? 4 : 3));
                    CHECK(gpu.device_note.empty());
                } else {
                    CHECK(gpu.device.empty());
                    CHECK_THAT(gpu.device_note, ContainsSubstring("64-bit"));
                }
            }
        }
        const auto cpu = run(nullptr, false, Interpolation::bilinear, 1U << 30U);
        const auto gpu = run(&device, false, Interpolation::bilinear, 1U << 30U);
        check_same(gpu, cpu);
        CHECK(gpu.device.empty());
        CHECK(gpu.device_frames == 0);
        CHECK_THAT(gpu.device_note, ContainsSubstring("bicubic and Lanczos-3"));
        CHECK(starbench::detail::gpu_memory_reserved(device).second == 0);
    });
}
