// SPDX-License-Identifier: GPL-3.0-or-later

// combine_frames on GPU devices (the device code of integrate_frames, frames/integration.comp and
// frames/integration_device.cpp): for every rejection and normalisation, with and without a
// master to subtract, the device's run gives the CPU's master and report bit for bit, on random
// stacks with NaN and infinite samples (and NaN in the master), grey, colour and CFA frames,
// few and many frames, small memory budgets that make several strips, small chunks, any number
// of threads and any share of the rows between the device and the threads; a device that cannot
// do it exactly, or fails in the middle of a run (at any step of any chunk), leaves the work to
// the CPU and the report says so; a slow device takes no more than the row it is measured on.

#include "frame_test_support.h"
#include "test_support.h"

#include "frames/integration_device.h"
#include "gpu/gpu_common.h"

#include <starbench/frame_combination.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <mutex>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::FrameCombination;
using starbench::FrameCombinationOptions;
using starbench::FrameNormalisation;
using starbench::FrameRejection;
using starbench::GpuDevice;
using starbench::Image;
using starbench::test::on_each_device;

namespace {

using Paths = std::vector<std::filesystem::path>;

const std::vector<FrameRejection> all_rejections{
    FrameRejection::none,
    FrameRejection::min_max,
    FrameRejection::percentile_clipping,
    FrameRejection::sigma_clipping,
    FrameRejection::winsorised_sigma_clipping,
    FrameRejection::robust_sigma_clipping,
    FrameRejection::automatic,
};

const std::vector<FrameNormalisation> all_normalisations{
    FrameNormalisation::none,
    FrameNormalisation::multiplicative,
    FrameNormalisation::additive,
    FrameNormalisation::additive_with_scaling,
};

// Random frames around level, with a gradient per frame (so that the normalisations differ from
// frame to frame), samples rounded to steps of 2^-10 here and there (equal samples), hot and dead
// samples, a trail along row 3 of frame 1, and NaN or infinite samples. cfa: one channel whose
// 2 x 2 cells hold four levels, with a BAYERPAT keyword.
Image random_frame(std::size_t width, std::size_t height, std::size_t channels, double level,
                   std::size_t k, std::mt19937& random, bool cfa = false) {
    std::normal_distribution<double> noise(0.0, 0.01);
    Image image(width, height, channels);
    const double frame_level = level * (1.0 + 0.03 * static_cast<double>(k % 5));
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = image.plane(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                double v = frame_level + 0.04 * static_cast<double>(c) +
                           0.0005 * static_cast<double>(x + k * y) + noise(random);
                if (cfa) {
                    v *= 1.0 + 0.2 * static_cast<double>((y % 2) * 2 + x % 2);
                }
                if ((x + 2 * y + k) % 3 == 0) {
                    v = std::round(v * 1024.0) / 1024.0;
                }
                if ((x * 7 + y * 3 + k * 5) % 37 == 0) {
                    v += 0.5;
                }
                if ((x * 5 + y * 11 + k) % 43 == 0) {
                    v = 0.01;
                }
                if (k == 1 && y == 3) {
                    v += 0.2;
                }
                auto sample = static_cast<float>(v);
                if ((x * 13 + y * 7 + k * 3) % 89 == 0) {
                    sample = std::numeric_limits<float>::quiet_NaN();
                } else if ((x * 3 + y * 17 + k * 11) % 197 == 0) {
                    sample = -std::numeric_limits<float>::infinity();
                }
                plane[y * width + x] = sample;
            }
        }
    }
    if (cfa) {
        image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), "pattern"});
    }
    return image;
}

Paths random_stack(const std::filesystem::path& directory, std::size_t frames, std::size_t width,
                   std::size_t height, std::size_t channels, unsigned seed, bool cfa = false) {
    std::filesystem::create_directories(directory);
    std::mt19937 random(seed);
    Paths paths;
    for (std::size_t k = 0; k < frames; ++k) {
        paths.push_back(
            starbench::test::save_frame(random_frame(width, height, channels, 0.4, k, random, cfa),
                                        directory / ("frame_" + std::to_string(k) + ".fits")));
    }
    return paths;
}

// A master to subtract: a low level with a gradient, NaN at a few pixels.
std::filesystem::path random_master(const std::filesystem::path& path, std::size_t width,
                                    std::size_t height, std::size_t channels, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.0, 0.002);
    Image master(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        auto plane = master.plane(c);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            plane[i] = static_cast<float>(0.05 + 0.0001 * static_cast<double>(i) + noise(random));
            if (i % 61 == 7) {
                plane[i] = std::numeric_limits<float>::quiet_NaN();
            }
        }
    }
    return starbench::test::save_frame(master, path);
}

FrameCombination on_cpu(const Paths& paths, const FrameCombinationOptions& options,
                        unsigned threads = 0) {
    ExecutionContext context;
    context.thread_limit = threads;
    return starbench::combine_frames(paths, options, context);
}

// Sets the device's share of the rows for the life of the object (0: the measured share, from
// nothing remembered).
class DeviceShare {
  public:
    explicit DeviceShare(double share) {
        starbench::detail::slow_device_integration(0.0);
        starbench::detail::set_device_integration_share(share);
    }
    ~DeviceShare() { starbench::detail::set_device_integration_share(0.0); }
    DeviceShare(const DeviceShare&) = delete;
    DeviceShare& operator=(const DeviceShare&) = delete;
};

// A run with the device, which takes every row unless share says otherwise.
FrameCombination on_device(GpuDevice& device, const Paths& paths,
                           const FrameCombinationOptions& options, std::size_t max_pixels = 0,
                           unsigned threads = 0, double share = 1.0) {
    const DeviceShare forced(share);
    ExecutionContext context;
    context.thread_limit = threads;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_pixels;
    return starbench::combine_frames(paths, options, context);
}

// The same master and report, bit for bit.
void check_same(const FrameCombination& gpu, const FrameCombination& cpu) {
    CHECK(starbench::test::identical(gpu.image, cpu.image));
    const auto& g = gpu.report;
    const auto& c = cpu.report;
    CHECK(g.rejection == c.rejection);
    CHECK(g.rejected_low == c.rejected_low);
    CHECK(g.rejected_high == c.rejected_high);
    CHECK(g.non_finite_samples == c.non_finite_samples);
    CHECK(g.rows_per_strip == c.rows_per_strip);
    CHECK(g.strip_count == c.strip_count);
    REQUIRE(g.frames.size() == c.frames.size());
    for (std::size_t k = 0; k < c.frames.size(); ++k) {
        CHECK(g.frames[k].rejected_low == c.frames[k].rejected_low);
        CHECK(g.frames[k].rejected_high == c.frames[k].rejected_high);
        CHECK(g.frames[k].offset == c.frames[k].offset);
        CHECK(g.frames[k].scale == c.frames[k].scale);
    }
}

// The device combined every row.
void check_all_on_device(const FrameCombination& result, const GpuDevice& device) {
    CHECK(result.report.device == device.info().name);
    CHECK(result.report.device_rows == result.image.height());
    CHECK(result.report.device_note.empty());
}

// Whether the device can take part; if not, a run says why.
bool usable(GpuDevice& device, const Paths& paths) {
    if (device.info().float64) {
        return true;
    }
    const FrameCombination gpu = on_device(device, paths, {});
    check_same(gpu, on_cpu(paths, {}));
    CHECK(gpu.report.device_rows == 0);
    CHECK_THAT(gpu.report.device_note, ContainsSubstring("64-bit floating point"));
    return false;
}

} // namespace

TEST_CASE("Every rejection and normalisation of combine_frames on the GPU gives the CPU's bits",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_methods");
    const Paths grey = random_stack(directory / "grey", 11, 41, 23, 1, 3);
    const Paths colour = random_stack(directory / "colour", 7, 29, 17, 3, 5);
    const Paths cfa = random_stack(directory / "cfa", 9, 34, 22, 1, 7, true);
    const auto grey_master = random_master(directory / "grey_master.fits", 41, 23, 1, 11);
    const auto colour_master = random_master(directory / "colour_master.fits", 29, 17, 3, 13);
    const auto cfa_master = random_master(directory / "cfa_master.fits", 34, 22, 1, 17);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, grey)) {
            return;
        }
        // Each chunk starts one row further into the Bayer cell.
        FrameCombinationOptions flat;
        flat.normalisation = FrameNormalisation::multiplicative;
        flat.subtract = cfa_master;
        const auto striped = on_device(device, cfa, flat, 34);
        check_all_on_device(striped, device);
        check_same(striped, on_cpu(cfa, flat));
        for (const FrameRejection rejection : all_rejections) {
            for (const FrameNormalisation normalisation : all_normalisations) {
                for (const bool subtract : {false, true}) {
                    CAPTURE(starbench::frame_rejection_identifier(rejection),
                            starbench::frame_normalisation_identifier(normalisation), subtract);
                    FrameCombinationOptions options;
                    options.rejection = rejection;
                    options.normalisation = normalisation;
                    // Limits that reject in the samples of these stacks.
                    options.sigma_low = 1.5;
                    options.sigma_high = 1.2;
                    options.min_max_low = 2;
                    options.min_max_high = 1;
                    // About 1.2 and 0.8 of the noise at the level of the frames: where an even
                    // number of samples is left, every one of them may lie beyond.
                    options.percentile_low = 0.03;
                    options.percentile_high = 0.02;
                    for (const auto& [paths, master] :
                         {std::pair{grey, grey_master}, std::pair{colour, colour_master},
                          std::pair{cfa, cfa_master}}) {
                        if (subtract) {
                            options.subtract = master;
                        } else {
                            options.subtract.reset();
                        }
                        const FrameCombination cpu = on_cpu(paths, options);
                        const FrameCombination gpu = on_device(device, paths, options);
                        check_same(gpu, cpu);
                        check_all_on_device(gpu, device);
                    }
                }
            }
        }
    });
}

TEST_CASE("Few and many frames, small budgets and any share on the GPU give the CPU's bits",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_sizes");
    const Paths many = random_stack(directory / "many", 70, 19, 9, 1, 23);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, many)) {
            return;
        }
        // One to four frames (automatic: none and percentile clipping) and many; percentile
        // clipping with limits within the noise, which leave out every sample of many pixels of
        // two and four frames, where none is left out.
        for (const std::size_t frames : {1U, 2U, 3U, 4U, 70U}) {
            CAPTURE(frames);
            const Paths paths(many.begin(), many.begin() + static_cast<std::ptrdiff_t>(frames));
            for (const FrameRejection rejection :
                 {FrameRejection::automatic, FrameRejection::sigma_clipping,
                  FrameRejection::winsorised_sigma_clipping, FrameRejection::percentile_clipping}) {
                // Without a normalisation, where automatic takes min/max for few frames, and
                // with one, where it takes percentile clipping.
                for (const FrameNormalisation normalisation :
                     {FrameNormalisation::none, FrameNormalisation::additive}) {
                    FrameCombinationOptions options;
                    options.rejection = rejection;
                    options.normalisation = normalisation;
                    options.sigma_low = 1.5;
                    options.sigma_high = 1.2;
                    options.percentile_low = 0.01;
                    options.percentile_high = 0.01;
                    const auto device_result = on_device(device, paths, options);
                    if (rejection == FrameRejection::automatic && (frames == 3 || frames == 4)) {
                        CHECK(device_result.report.rejection ==
                              (normalisation == FrameNormalisation::none
                                   ? FrameRejection::min_max
                                   : FrameRejection::percentile_clipping));
                    }
                    check_same(device_result, on_cpu(paths, options));
                }
            }
        }
        // Several strips and chunks of two rows, grey and colour, any number of threads, and the
        // rows shared between the device and the threads: as measured, half each, all on the
        // device.
        const Paths colour = random_stack(directory / "colour", 8, 37, 29, 3, 29);
        for (const auto& [paths, channels] :
             {std::pair{many, std::size_t{1}}, std::pair{colour, std::size_t{3}}}) {
            CAPTURE(channels);
            FrameCombinationOptions options;
            options.normalisation = FrameNormalisation::additive_with_scaling;
            const std::size_t frames = paths.size();
            const std::size_t width = channels == 1 ? 19 : 37;
            options.memory_budget = frames * channels * width * sizeof(float) * 3;
            const FrameCombination cpu = on_cpu(paths, options, 1);
            REQUIRE(cpu.report.strip_count > 2);
            for (const unsigned threads : {1U, 3U, 0U}) {
                for (const double share : {0.0, 0.5, 1.0}) {
                    CAPTURE(threads, share);
                    const FrameCombination gpu =
                        on_device(device, paths, options, 2 * width, threads, share);
                    check_same(gpu, cpu);
                    if (share == 1.0) {
                        check_all_on_device(gpu, device);
                    } else {
                        // At least the row the device is measured on, or half of a strip.
                        CHECK(gpu.report.device_rows >= 1);
                    }
                }
            }
        }
    });
}

TEST_CASE("combine_frames leaves the work to the CPU where the GPU cannot do it exactly",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_refusal");
    const Paths paths = random_stack(directory, 6, 23, 13, 1, 31);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, paths)) {
            return;
        }
        // A limit below 2^-200, which the device's bounds would not reproduce exactly.
        FrameCombinationOptions options;
        options.rejection = FrameRejection::robust_sigma_clipping;
        options.sigma_low = 1e-70;
        const FrameCombination gpu = on_device(device, paths, options);
        check_same(gpu, on_cpu(paths, options));
        CHECK(gpu.report.device.empty());
        CHECK(gpu.report.device_rows == 0);
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("ran on the CPU"));
        // Chunks smaller than a row.
        const FrameCombination narrow = on_device(device, paths, {}, 5);
        check_same(narrow, on_cpu(paths, {}));
        CHECK_THAT(narrow.report.device_note, ContainsSubstring("chunks of at most 5 pixels"));
    });
}

TEST_CASE("The CPU takes over from a GPU that fails in combine_frames",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_failure");
    const Paths paths = random_stack(directory, 6, 29, 21, 3, 37);
    FrameCombinationOptions options;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    const FrameCombination cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, paths)) {
            return;
        }
        // Chunks of two rows; the seventh kernel run fails, in the third strip.
        starbench::detail::fail_device_integration_run(7);
        const FrameCombination gpu = on_device(device, paths, options, 58);
        starbench::detail::fail_device_integration_run(0);
        check_same(gpu, cpu);
        CHECK(gpu.report.device == device.info().name);
        CHECK(gpu.report.device_rows > 0);
        CHECK(gpu.report.device_rows < 21);
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("the CPU combined the rows from"));
        // Failing while the threads combine the other rows of the strip.
        starbench::detail::fail_device_integration_run(2);
        const FrameCombination shared = on_device(device, paths, options, 58, 0, 0.5);
        starbench::detail::fail_device_integration_run(0);
        check_same(shared, cpu);
        CHECK_THAT(shared.report.device_note, ContainsSubstring("failed"));
    });
}

TEST_CASE("combine_frames gives up its memory reservation when it leaves the GPU",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_leaves");
    const Paths paths = random_stack(directory, 6, 29, 21, 3, 37);
    FrameCombinationOptions options;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    const FrameCombination cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, paths)) {
            return;
        }
        // What the device's ledger held at each progress report, in their order.
        std::mutex mutex;
        std::vector<std::uint64_t> seen;
        const auto run = [&] {
            seen.clear();
            const DeviceShare forced(1.0);
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.max_tile_pixels = 58;
            context.progress = [&](double) {
                const std::lock_guard lock(mutex);
                seen.push_back(starbench::detail::gpu_memory_reserved(device).first);
            };
            return starbench::combine_frames(paths, options, context);
        };
        const auto held = [](std::uint64_t bytes) { return bytes > 0; };
        // The device fails in the third strip: the strips after it, which the CPU combines,
        // run with the memory free for other runs.
        starbench::detail::fail_device_integration_run(7);
        const FrameCombination gpu = run();
        starbench::detail::fail_device_integration_run(0);
        check_same(gpu, cpu);
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
        CHECK(std::any_of(seen.begin(), seen.end(), held));
        CHECK(std::find_if(seen.rbegin(), seen.rend(), held) - seen.rbegin() >= 3);
        // The device's buffers are refused when the run sets it up: none of the run holds the
        // memory.
        starbench::detail::fail_gpu_buffer_allocations(device, true);
        const FrameCombination refused = run();
        starbench::detail::fail_gpu_buffer_allocations(device, false);
        check_same(refused, cpu);
        CHECK(refused.report.device_rows == 0);
        CHECK(seen.size() > 3);
        CHECK_FALSE(std::any_of(seen.begin(), seen.end(), held));
        CHECK(starbench::detail::gpu_memory_reserved(device) ==
              std::pair<std::uint64_t, std::size_t>{0, 0});
    });
}

TEST_CASE("The CPU takes over from a GPU that fails at any step of a chunk of combine_frames",
          "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_steps");
    const Paths paths = random_stack(directory, 6, 29, 21, 3, 43);
    FrameCombinationOptions options;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    options.subtract = random_master(directory / "master.fits", 29, 21, 3, 47);
    const FrameCombination cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    using starbench::detail::DeviceIntegrationStep;
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, paths)) {
            return;
        }
        // Chunks of one row, several to a strip.
        // Two sets of chunk buffers where the host writes the device's memory directly, and one.
        for (const bool one : {false, true}) {
            starbench::detail::one_device_chunk_set(one);
            for (const DeviceIntegrationStep step :
                 {DeviceIntegrationStep::upload, DeviceIntegrationStep::kernel,
                  DeviceIntegrationStep::wait, DeviceIntegrationStep::download}) {
                for (const std::size_t chunk : {std::size_t{1}, std::size_t{4}}) {
                    for (const double share : {1.0, 0.5}) {
                        CAPTURE(one, static_cast<int>(step), chunk, share);
                        starbench::detail::fail_device_integration(chunk, step);
                        const FrameCombination gpu =
                            on_device(device, paths, options, 29, 0, share);
                        starbench::detail::fail_device_integration(0, step);
                        check_same(gpu, cpu);
                        CHECK(gpu.report.device_rows < 21);
                        CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
                    }
                }
            }
            starbench::detail::one_device_chunk_set(false);
        }
    });
}

TEST_CASE("A slow GPU does not hold up combine_frames", "[frame_combination][gpu]") {
    const auto directory = starbench::test::fresh_directory("frame_combination_gpu_slow");
    const Paths paths = random_stack(directory, 8, 31, 40, 1, 41);
    FrameCombinationOptions options;
    options.memory_budget = 8 * 31 * sizeof(float) * 8;
    const FrameCombination cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!usable(device, paths)) {
            return;
        }
        // A tenth of a second more per row: the device combines the row it is measured on, and
        // the threads all the others, in every strip.
        const DeviceShare measured(0.0);
        starbench::detail::slow_device_integration(0.1);
        ExecutionContext context;
        context.gpu.device = &device;
        const FrameCombination slow = starbench::combine_frames(paths, options, context);
        check_same(slow, cpu);
        CHECK(slow.report.device_rows <= 1);
        // The next run starts from the speeds remembered: the device takes nothing, which the
        // report says.
        const FrameCombination again = starbench::combine_frames(paths, options, context);
        starbench::detail::slow_device_integration(0.0);
        check_same(again, cpu);
        CHECK(again.report.device_rows == 0);
        CHECK(again.report.device.empty());
        CHECK_THAT(again.report.device_note, ContainsSubstring("would not have made it faster"));
    });
}
