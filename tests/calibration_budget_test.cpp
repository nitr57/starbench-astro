// SPDX-License-Identifier: GPL-3.0-or-later

// The memory budget of calibrate_frames: its default from the installed memory, and results of a
// batch of 16-bit frames with every correction on that are bit for bit those of calibrating each
// frame alone, for any budget and number of threads, also when a frame of the batch fails.

#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::Image;

namespace {

bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    const auto x = a.samples();
    const auto y = b.samples();
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (std::bit_cast<std::uint32_t>(x[i]) != std::bit_cast<std::uint32_t>(y[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("The default calibration budget is a quarter of the memory within 2 and 32 GiB",
          "[calibration]") {
    constexpr std::size_t gibibyte = std::size_t{1} << 30U;
    CHECK(starbench::calibration_memory_budget(0) == 2 * gibibyte);
    CHECK(starbench::calibration_memory_budget(4 * gibibyte) == 2 * gibibyte);
    CHECK(starbench::calibration_memory_budget(8 * gibibyte) == 2 * gibibyte);
    CHECK(starbench::calibration_memory_budget(16 * gibibyte) == 4 * gibibyte);
    CHECK(starbench::calibration_memory_budget(64 * gibibyte + 4) == 16 * gibibyte + 1);
    if constexpr (sizeof(std::size_t) >= 8) {
        CHECK(starbench::calibration_memory_budget(128 * gibibyte) == 32 * gibibyte);
        CHECK(starbench::calibration_memory_budget(1024 * gibibyte) == 32 * gibibyte);
    }
    CHECK(starbench::default_calibration_memory_budget() ==
          starbench::calibration_memory_budget(starbench::physical_memory()));
    CHECK(CalibrationOutput{}.memory_budget == starbench::default_calibration_memory_budget());
}

TEST_CASE("A batch of 16-bit frames gives each frame's own calibration for any budget",
          "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_budget");
    starbench::test::SyntheticSensor sensor{.width = 67, .height = 41};
    const Image dark = starbench::test::synthetic_frame(sensor, 120.0, 0.0, 3);
    const auto dark_path = starbench::test::save_frame(dark, directory / "dark.fits");
    std::vector<std::filesystem::path> lights;
    starbench::SaveOptions sixteen;
    sixteen.sample_format = starbench::SampleFormat::uint16;
    for (unsigned k = 0; k < 5; ++k) {
        Image light = starbench::test::synthetic_frame(sensor, 120.0, 0.1, 30 + k);
        light.at(4 + k, 9) += 0.4F;
        light.at(20, 3 + k) = 0.0F;
        const auto path = directory / ("light_" + std::to_string(k) + ".fits");
        starbench::save_image(light, path, sixteen);
        lights.push_back(path);
    }
    // A frame of another size fails; the others go on.
    const auto small = directory / "small.fits";
    starbench::save_image(
        starbench::test::synthetic_frame(
            starbench::test::SyntheticSensor{.width = 20, .height = 10}, 120.0, 0.1, 7),
        small, sixteen);
    lights.insert(lights.begin() + 2, small);

    CalibrationOptions options;
    options.master_dark = dark_path;
    options.detect_defects = true;
    options.output_pedestal_mode = starbench::OutputPedestal::automatic;
    options.clip = true;

    // Each frame alone, through the single-frame API.
    std::vector<Image> alone;
    for (const auto& path : lights) {
        if (path == small) {
            alone.emplace_back();
            continue;
        }
        Image light = starbench::load_image(path);
        const starbench::ImageFileInfo info = starbench::inspect_image(path);
        static_cast<void>(CalibrationMasters(options).calibrate(light, "light", {}, &info));
        alone.push_back(std::move(light));
    }

    const std::size_t frame = 67 * 41 * sizeof(float);
    for (const auto& [budget, threads] :
         std::vector<std::pair<std::size_t, unsigned>>{{1, 1},
                                                       {1, 0},
                                                       {3 * frame, 2},
                                                       {std::size_t{1} << 30U, 3},
                                                       {std::size_t{1} << 30U, 0}}) {
        CalibrationOutput output;
        output.directory =
            directory / ("out_" + std::to_string(budget) + "_" + std::to_string(threads));
        output.memory_budget = budget;
        starbench::ExecutionContext context;
        context.thread_limit = threads;
        const auto report = starbench::calibrate_frames(lights, options, output, context);
        CHECK(report.calibrated == lights.size() - 1);
        CHECK(report.failed == 1);
        for (std::size_t i = 0; i < lights.size(); ++i) {
            if (lights[i] == small) {
                CHECK_FALSE(std::filesystem::exists(report.frames[i].output));
                continue;
            }
            const Image result = starbench::load_image(report.frames[i].output);
            CHECK(same_samples(result, alone[i]));
        }
    }
}
