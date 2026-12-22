// SPDX-License-Identifier: GPL-3.0-or-later

// Cosmetic correction within the calibration (CalibrationOptions::cosmetic_correction) on raw
// colour frames of a synthetic sensor: hot pixels of the dark current that the dark does not
// subtract exactly, cosmic-ray hits, weak pixels, stars and noise. A calibration with the
// correction gives the same samples, bit for bit, as a calibration followed by the Cosmetic
// Correction batch with the same settings, when the results stay within 0 to 1 and the pedestal is
// fixed; with an automatic pedestal the pedestal is chosen after the repair, so weak pixels no
// longer raise it. The counts are in the report and the HISTORY, the result does not depend on the
// threads or the budget, the correction refuses to be combined with the defect map and detection
// of the calibration, and a run without it is the run of before.

#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CosmeticCorrectionOptions;
using starbench::Image;

namespace {

constexpr std::size_t width = 160;
constexpr std::size_t height = 120;
constexpr double exposure = 120.0;
constexpr double noise = 0.002;

std::size_t place(std::size_t x, std::size_t y) { return (y % 2) * 2 + x % 2; }

double bias(std::size_t x, std::size_t y) {
    return 0.02 + 0.0003 * static_cast<double>(x % 5) + 0.0001 * static_cast<double>(y % 2);
}

// Hot pixels of the sensor: their dark current per second.
bool hot(std::size_t x, std::size_t y) { return (x * 11 + y * 17) % 211 == 0; }
double dark_rate(std::size_t x, std::size_t y) { return hot(x, y) ? 1.5e-3 : 1e-5; }

double flat(std::size_t x, std::size_t y) {
    const double dx = (static_cast<double>(x) - 79.5) / 80.0;
    const double dy = (static_cast<double>(y) - 59.5) / 80.0;
    constexpr std::array<double, 4> response{0.55, 0.8, 0.8, 0.6};
    return (1.0 - 0.25 * (dx * dx + dy * dy)) * response.at(place(x, y));
}

// Weak pixels: they record a tenth of the light.
bool weak(std::size_t x, std::size_t y) { return (x * 7 + y * 29) % 401 == 3; }

Image of(const std::function<double(std::size_t, std::size_t)>& value) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.at(x, y) = static_cast<float>(value(x, y));
        }
    }
    image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    return image;
}

// A raw light: bias, dark current (the hot pixels a third stronger than in the dark, as hot
// pixels that do not scale), a sky of 0.1 with stars of a FWHM of 2.5 pixels, weak pixels,
// cosmic-ray hits and noise; all results stay within 0 to 1.
Image light(unsigned seed, double sky = 0.1) {
    std::mt19937 random(seed);
    std::normal_distribution<double> gauss(0.0, noise);
    std::uniform_int_distribution<std::size_t> spot(0, width * height - 1);
    const double sigma = 2.5 / 2.354820045;
    Image image = of([&](std::size_t x, std::size_t y) {
        double signal = sky;
        for (std::size_t k = 0; k < 10; ++k) {
            const double sx =
                12.0 + 14.5 * static_cast<double>(k) + 0.3 * static_cast<double>(seed);
            const double sy =
                20.0 + 8.0 * static_cast<double>(k % 4) + 0.2 * static_cast<double>(seed);
            const double dx = static_cast<double>(x) - sx;
            const double dy = static_cast<double>(y) - sy;
            signal +=
                (k % 2 == 0 ? 0.2 : 0.04) * std::exp(-(dx * dx + dy * dy) / (2 * sigma * sigma));
        }
        const double dark = dark_rate(x, y) * exposure * (hot(x, y) ? 1.33 : 1.0);
        const double light_part = signal * flat(x, y) * (weak(x, y) ? 0.1 : 1.0);
        return bias(x, y) + dark + light_part + gauss(random);
    });
    for (std::size_t k = 0; k < 25; ++k) {
        image.samples()[spot(random)] += 0.08F;
    }
    starbench::test::set_keyword(image, "EXPTIME", exposure);
    return image;
}

struct Paths {
    std::filesystem::path bias;
    std::filesystem::path dark;
    std::filesystem::path flat;
    std::vector<std::filesystem::path> lights;
};

Paths write_frames(const std::filesystem::path& directory, std::size_t count, double sky = 0.1) {
    Paths paths;
    paths.bias = starbench::test::save_frame(of(bias), directory / "bias.fits");
    // A master dark of many frames: little noise.
    std::mt19937 random(7);
    std::normal_distribution<double> dark_noise(0.0, 2e-4);
    Image dark = of([&](std::size_t x, std::size_t y) {
        return bias(x, y) + dark_rate(x, y) * exposure + dark_noise(random);
    });
    starbench::test::set_keyword(dark, "EXPTIME", exposure);
    paths.dark = starbench::test::save_frame(dark, directory / "dark.fits");
    paths.flat = starbench::test::save_frame(
        of([](std::size_t x, std::size_t y) { return 0.5 * flat(x, y); }), directory / "flat.fits");
    for (std::size_t i = 0; i < count; ++i) {
        paths.lights.push_back(
            starbench::test::save_frame(light(static_cast<unsigned>(30 + i), sky),
                                        directory / ("light_" + std::to_string(i) + ".fits")));
    }
    return paths;
}

CalibrationOptions masters_of(const Paths& paths) {
    CalibrationOptions options;
    options.master_bias = paths.bias;
    options.master_dark = paths.dark;
    options.master_flat = paths.flat;
    return options;
}

CalibrationOutput output_in(const std::filesystem::path& directory) {
    CalibrationOutput output;
    output.directory = directory;
    return output;
}

bool has_history(const Image& image, const std::string& text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(text) != std::string::npos;
                       });
}

std::int64_t integer_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return std::get<std::int64_t>(keyword.value);
        }
    }
    return -1;
}

// The same size and samples, bit for bit; the metadata is not compared.
bool same_samples(const Image& a, const Image& b) {
    return a.width() == b.width() && a.height() == b.height() && a.channels() == b.channels() &&
           std::memcmp(a.samples().data(), b.samples().data(),
                       a.samples().size() * sizeof(float)) == 0;
}

} // namespace

TEST_CASE("Cosmetic correction in the calibration equals a calibration and the batch",
          "[calibration][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("calibration_cosmetic_equal");
    const Paths paths = write_frames(directory, 3);
    CosmeticCorrectionOptions cosmetic;
    cosmetic.master_dark = paths.dark;

    // Within the calibration.
    CalibrationOptions within = masters_of(paths);
    within.cosmetic_correction = cosmetic;
    const auto inside =
        starbench::calibrate_frames(paths.lights, within, output_in(directory / "a"));
    REQUIRE(inside.calibrated == paths.lights.size());
    REQUIRE(inside.cosmetic_sources);
    CHECK(inside.cosmetic_sources->dark_hot > 0);
    CHECK(inside.cosmetic_sources->map.empty());

    // Calibrated, then the batch with the same settings.
    const auto plain =
        starbench::calibrate_frames(paths.lights, masters_of(paths), output_in(directory / "b"));
    REQUIRE(plain.calibrated == paths.lights.size());
    CHECK_FALSE(plain.cosmetic_sources);
    std::vector<std::filesystem::path> calibrated;
    for (const auto& frame : plain.frames) {
        calibrated.push_back(frame.output);
    }
    starbench::CosmeticOutput batch_output;
    batch_output.directory = directory / "c";
    const auto batch = starbench::cosmetic_correct_frames(calibrated, cosmetic, batch_output);
    REQUIRE(batch.corrected == calibrated.size());
    CHECK(batch.sources.dark_hot == inside.cosmetic_sources->dark_hot);
    CHECK(batch.sources.dark_cold == inside.cosmetic_sources->dark_cold);

    for (std::size_t i = 0; i < paths.lights.size(); ++i) {
        const Image one = starbench::load_image(inside.frames[i].output);
        const Image two = starbench::load_image(batch.frames[i].output);
        // The same samples, bit for bit.
        CHECK(same_samples(one, two));
        // The same counts, in the report and in the keywords.
        const auto& counted = inside.frames[i].calibration.defects;
        const auto& expected = batch.frames[i].correction.defects;
        CHECK(counted.hot == expected.hot);
        CHECK(counted.cold == expected.cold);
        CHECK(counted.replaced == expected.replaced);
        CHECK(counted.found == expected.found);
        CHECK(counted.from_map == expected.from_map);
        CHECK(counted.from_map > 0);
        CHECK(counted.found > 0);
        CHECK(integer_keyword(one, "DEFHOT") == static_cast<std::int64_t>(counted.hot));
        CHECK(integer_keyword(one, "DEFCOLD") == static_cast<std::int64_t>(counted.cold));
        CHECK(has_history(one, "cosmetic correction: repaired " +
                                   std::to_string(counted.replaced + counted.without_neighbours) +
                                   " samples (" + std::to_string(counted.hot) + " hot, " +
                                   std::to_string(counted.cold) + " cold)"));
        CHECK(
            has_history(one, std::to_string(counted.from_map) + " marked by the defect sources:"));
        CHECK(has_history(one, "master dark dark.fits"));
        CHECK(has_history(one, "dark limits: hot 20 sigma, cold 20 sigma"));
        CHECK(has_history(one, std::to_string(counted.found) +
                                   " found in the frame: hot 5 sigma, cold 5 sigma"));
        CHECK(has_history(one, "sharpest stars kept: 2 px for raw colour data, not measured"));
        CHECK(has_history(one, "stars tested across the CFA colours"));
        CHECK(has_history(one, "replaced by the median of their same-colour neighbours"));
        CHECK(integer_keyword(two, "DEFHOT") == static_cast<std::int64_t>(expected.hot));
        CHECK(integer_keyword(two, "DEFCOLD") == static_cast<std::int64_t>(expected.cold));
        CHECK(integer_keyword(two, "DEFNAN") ==
              static_cast<std::int64_t>(expected.without_neighbours));
        CHECK(has_history(two, "master dark dark.fits"));
        CHECK_FALSE(has_history(two, "defect map "));
        CHECK(has_history(two, "dark limits: hot 20 sigma, cold 20 sigma"));
        CHECK(has_history(two, "limits in the frame: hot 5 sigma, cold 5 sigma"));
        CHECK(has_history(two, "stars tested across the CFA colours"));
        // The noise is measured after the repair within the calibration; the batch keeps the
        // keywords the calibration wrote before it.
        CHECK(one.metadata() != two.metadata());
    }
}

TEST_CASE("Within the calibration the automatic pedestal is chosen after the repair",
          "[calibration][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("calibration_cosmetic_pedestal");
    // A dark sky, and pixels that record nothing: after calibration they lie at -noise or
    // further below 0.
    const Paths paths = write_frames(directory, 1, 0.02);
    Image dead = starbench::load_image(paths.lights[0]);
    for (std::size_t k = 0; k < 12; ++k) {
        const std::size_t x = 20 + 11 * k;
        const std::size_t y = 90 + (k % 3) * 7;
        dead.at(x, y) = static_cast<float>(bias(x, y) + dark_rate(x, y) * exposure - 0.01);
    }
    starbench::test::save_frame(dead, paths.lights[0]);
    CalibrationOptions options = masters_of(paths);
    options.output_pedestal_mode = starbench::OutputPedestal::automatic;
    options.clip = false;
    CosmeticCorrectionOptions cosmetic;
    cosmetic.master_dark = paths.dark;
    options.cosmetic_correction = cosmetic;
    const auto inside =
        starbench::calibrate_frames(paths.lights, options, output_in(directory / "a"));
    REQUIRE(inside.calibrated == 1);
    options.cosmetic_correction.reset();
    const auto plain =
        starbench::calibrate_frames(paths.lights, options, output_in(directory / "b"));
    REQUIRE(plain.calibrated == 1);
    // The cold pixels raise the pedestal of a calibration alone, the batch after it keeps it; the
    // correction within the calibration repairs them first.
    INFO("pedestal within " << inside.frames[0].calibration.output_pedestal << ", alone "
                            << plain.frames[0].calibration.output_pedestal);
    CHECK(inside.frames[0].calibration.defects.cold >= 12);
    CHECK(inside.frames[0].calibration.output_pedestal <
          plain.frames[0].calibration.output_pedestal);
}

TEST_CASE("Cosmetic correction in the calibration does not depend on the threads or the budget",
          "[calibration][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("calibration_cosmetic_threads");
    const Paths paths = write_frames(directory, 4);
    CalibrationOptions options = masters_of(paths);
    CosmeticCorrectionOptions cosmetic;
    cosmetic.master_dark = paths.dark;
    cosmetic.dark.hot_share = 0.001;
    starbench::test::write_file(directory / "list.txt", "pixel 3 4\ncolumn 150 10 40\n");
    cosmetic.defect_list = directory / "list.txt";
    options.cosmetic_correction = cosmetic;
    options.output_pedestal_mode = starbench::OutputPedestal::automatic;
    std::vector<std::vector<Image>> runs;
    for (const auto& [budget, threads] :
         std::vector<std::pair<std::size_t, unsigned>>{{std::size_t{1} << 30U, 0},
                                                       {1, 1},
                                                       {std::size_t{1} << 30U, 3},
                                                       {std::size_t{1} << 20U, 5},
                                                       {std::size_t{1} << 30U, 0}}) {
        CalibrationOutput output = output_in(directory / ("run" + std::to_string(runs.size())));
        output.memory_budget = budget;
        starbench::ExecutionContext context;
        context.thread_limit = threads;
        const auto report = starbench::calibrate_frames(paths.lights, options, output, context);
        REQUIRE(report.calibrated == paths.lights.size());
        CHECK(report.cosmetic_sources->listed == 32);
        std::vector<Image> images;
        for (const auto& frame : report.frames) {
            images.push_back(starbench::load_image(frame.output));
        }
        runs.push_back(std::move(images));
    }
    CHECK(has_history(runs[0][0], "defect list list.txt"));
    CHECK(has_history(runs[0][0], "dark limits: hot 20 sigma, cold 20 sigma, worst 0.001 and 0"));
    for (std::size_t run = 1; run < runs.size(); ++run) {
        for (std::size_t i = 0; i < paths.lights.size(); ++i) {
            CHECK(same_samples(runs[run][i], runs[0][i]));
            CHECK(runs[run][i].metadata() == runs[0][i].metadata());
        }
    }
}

TEST_CASE("Cosmetic correction in the calibration takes its own dark after the overscan",
          "[calibration][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("calibration_cosmetic_overscan");
    const Paths paths = write_frames(directory, 1);
    CalibrationOptions options = masters_of(paths);
    // Two columns of overscan at the left, cut off: masters and lights of the raw size.
    options.overscan = starbench::parse_overscan("2,0,158,120; 0,0,2,120 > 2,0,158,120");
    CosmeticCorrectionOptions cosmetic;
    cosmetic.master_dark = paths.dark;
    options.cosmetic_correction = cosmetic;
    const auto report =
        starbench::calibrate_frames(paths.lights, options, output_in(directory / "a"));
    REQUIRE(report.calibrated == 1);
    CHECK(report.frames[0].calibration.defects.from_map > 0);
    CHECK(starbench::load_image(report.frames[0].output).width() == 158);
    // A dark of another file must have the calibrated size.
    const auto copy = directory / "dark_copy.fits";
    std::filesystem::copy_file(paths.dark, copy);
    cosmetic.master_dark = copy;
    options.cosmetic_correction = cosmetic;
    CHECK_THROWS_WITH(starbench::CalibrationMasters(options),
                      ContainsSubstring("160 x 120 pixels with 1 channels, but the frames are "
                                        "158 x 120"));
}

TEST_CASE("Cosmetic correction in the calibration is checked, and is off by default",
          "[calibration][cosmetic]") {
    const auto directory = starbench::test::fresh_directory("calibration_cosmetic_checks");
    const Paths paths = write_frames(directory, 1);
    CalibrationOptions options = masters_of(paths);
    CHECK_FALSE(options.cosmetic_correction);
    // Not with the defect map and the detection of the calibration.
    options.cosmetic_correction = CosmeticCorrectionOptions{};
    options.detect_defects = true;
    CHECK_THROWS_AS(starbench::CalibrationMasters(options), starbench::ParameterError);
    options.detect_defects = false;
    // Nothing to correct.
    options.cosmetic_correction->detect = false;
    CHECK_THROWS_WITH(starbench::CalibrationMasters(options),
                      ContainsSubstring("nothing to correct"));
    // Limits of its own.
    options.cosmetic_correction->detect = true;
    options.cosmetic_correction->detection.hot_sigma = 0.0;
    CHECK_THROWS_AS(starbench::CalibrationMasters(options), starbench::ParameterError);
    // Detection alone needs no map; the results keep the light's pattern.
    options.cosmetic_correction = CosmeticCorrectionOptions{};
    const starbench::CalibrationMasters masters(options);
    CHECK(masters.cosmetic_sources());
    CHECK(masters.cosmetic_sources()->dark_hot == 0);
    Image frame = starbench::load_image(paths.lights[0]);
    const auto done = masters.calibrate(frame, "light");
    CHECK(done.defects.found > 0);
    CHECK(done.defects.from_map == 0);
    CHECK_FALSE(has_history(frame, " marked by the defect sources"));
    CHECK(has_history(frame, "tested across the CFA colours"));

    // Without the correction a run is the run of before: no entry of it, the same samples as the
    // calibration with the correction off.
    options.cosmetic_correction.reset();
    Image before = starbench::load_image(paths.lights[0]);
    const auto plain = starbench::CalibrationMasters(options).calibrate(before, "light");
    CHECK(plain.defects.replaced == 0);
    CHECK_FALSE(has_history(before, "cosmetic"));
    CHECK(integer_keyword(before, "DEFHOT") == -1);
}
