// SPDX-License-Identifier: GPL-3.0-or-later

// A master dark on the scale of another bit depth than the lights, such as 12-bit counts over 65535
// for lights whose counts fill 16 bits: found from the strength of its hot pixels
// (engine/src/frames/hot_pixel_strength.h, CalibrationOptions::scale_lights).

#include "frame_test_support.h"
#include "frames/hot_pixel_strength.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/image_io.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using Catch::Approx;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CalibrationReport;
using starbench::Image;
using starbench::detail::HotPixelStrength;

namespace {

constexpr std::size_t width = 160;
constexpr std::size_t height = 120;
constexpr double bias = 0.03;
constexpr double sky = 0.05;

/// What a header says of the exposure; nothing for a keyword it does not have.
struct Settings {
    std::optional<double> exposure = 60.0;
    std::optional<double> temperature = -10.0;
    std::optional<double> gain = 100.0;
};

double dark_current(std::size_t x, std::size_t y) {
    const bool hot = (x * 31 + y * 57 + x * y * 3) % 149 == 0;
    return hot ? 0.02 + 0.01 * static_cast<double>((x + y) % 60) : 0.001;
}

/// scale: of the bit depth; seconds: of dark current; level: of the light, without the bias.
Image frame(double scale, double seconds, double level, double noise, const Settings& settings) {
    std::mt19937 random(7);
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            // Evenly spread noise, the same with every standard library.
            const double part = static_cast<double>(random()) / 4294967296.0 - 0.5;
            const double value = bias + dark_current(x, y) * seconds / 60.0 + level + noise * part;
            image.at(x, y) = static_cast<float>(scale * std::min(value, 1.0));
        }
    }
    const auto add = [&](const char* name, const std::optional<double>& value) {
        if (value) {
            image.metadata().keywords.push_back({name, *value, ""});
        }
    };
    add("EXPTIME", settings.exposure);
    add("CCD-TEMP", settings.temperature);
    add("GAIN", settings.gain);
    return image;
}

Image light_frame(double scale = 1.0, const Settings& settings = {}) {
    return frame(scale, settings.exposure.value_or(60.0), sky, 0.01, settings);
}

Image dark_frame(double scale, const Settings& settings = {}) {
    return frame(scale, settings.exposure.value_or(60.0), 0.0, 0.0002, settings);
}

std::optional<HotPixelStrength> hot_pixel_strength(const Image& dark, const Image& light,
                                                   const starbench::ExecutionContext& context) {
    return starbench::detail::hot_pixel_strength(starbench::detail::dark_hot_pixels(dark, context),
                                                 light);
}

struct Run {
    std::vector<std::string> warnings;
    Image image;
};

Run calibrate(const Image& light, const Image& dark, const std::filesystem::path& directory,
              CalibrationOptions options = {}) {
    const auto light_path = starbench::test::save_frame(light, directory / "light.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.clip = false;
    CalibrationOutput output;
    output.directory = directory / "results";
    output.existing = starbench::ExistingResults::replace;
    const std::vector<std::filesystem::path> lights{light_path};
    const CalibrationReport report = starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.frames.size() == 1);
    REQUIRE(report.frames[0].status == starbench::CalibratedFrame::Status::calibrated);
    return {report.warnings, starbench::load_image(report.frames[0].output)};
}

bool contains(const std::vector<std::string>& messages, std::string_view text) {
    return std::any_of(messages.begin(), messages.end(), [&](const std::string& message) {
        return message.find(text) != std::string::npos;
    });
}

bool history_contains(const Image& image, std::string_view text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(text) != std::string::npos;
                       });
}

/// The largest distance from the sky, on the scale of the light.
double largest_error(const Image& image, double scale = 1.0) {
    double largest = 0.0;
    for (const float sample : image.samples()) {
        largest = std::max(largest, std::abs(static_cast<double>(sample) / scale - sky));
    }
    return largest;
}

constexpr const char* turned = "is on the scale of another bit depth";
constexpr const char* perhaps = "may be on the scale of another bit depth";

} // namespace

TEST_CASE("The hot pixels of a dark tell its scale against a light", "[calibration][bit_depth]") {
    for (const double scale : {1.0, 1.0 / 4.0, 1.0 / 16.0, 1.0 / 64.0}) {
        CAPTURE(scale);
        const auto strength = hot_pixel_strength(dark_frame(scale), light_frame(), {});
        REQUIRE(strength);
        CHECK(strength->ratio == Approx(1.0 / scale).epsilon(0.02));
        CHECK(strength->error < 0.02 / scale);
        CHECK(std::abs(strength->ratio - 1.0 / scale) < 4.0 * strength->error);
    }
    starbench::ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    CHECK(hot_pixel_strength(dark_frame(1.0), light_frame(), one_thread)->ratio ==
          hot_pixel_strength(dark_frame(1.0), light_frame(), {})->ratio);

    // A dark of another size, and one without hot pixels.
    CHECK_FALSE(hot_pixel_strength(Image(width, height - 2, 1), light_frame(), {}));
    CHECK_FALSE(hot_pixel_strength(Image(width, height, 1), light_frame(), {}));
}

TEST_CASE("Saturated hot pixels do not crowd out those that tell the scale",
          "[calibration][bit_depth]") {
    // 1 pixel in 25 of 160,000 is saturated in the dark, more than are looked up, 1 in 100 is
    // usable.
    constexpr std::size_t side = 400;
    std::mt19937 random(9);
    Image dark(side, side, 1);
    Image light(side, side, 1);
    for (std::size_t i = 0; i < dark.sample_count(); ++i) {
        const auto pick = random() % 100;
        const double part = static_cast<double>(random()) / 4294967296.0;
        const double current = pick < 4 ? 1.0 : pick == 4 ? 0.05 + 0.1 * part : 0.0;
        dark.samples()[i] = static_cast<float>(std::min(bias + current, 1.0) / 16.0 + 1e-5 * part);
        light.samples()[i] = static_cast<float>(std::min(bias + sky + current, 1.0) + 1e-3 * part);
    }
    const auto strength = hot_pixel_strength(dark, light, {});
    REQUIRE(strength);
    CHECK(strength->ratio == Approx(16.0).epsilon(0.02));
}

TEST_CASE("Calibration takes a dark from the scale of another bit depth to that of the lights",
          "[calibration][bit_depth]") {
    const auto directory = starbench::test::fresh_directory("dark_bit_depth");
    const Run plain = calibrate(light_frame(), dark_frame(1.0), directory);
    CHECK_FALSE(contains(plain.warnings, "bit depth"));
    CHECK(largest_error(plain.image) < 0.006);

    SECTION("a dark of fewer bits") {
        for (const double step : {4.0, 16.0, 64.0}) {
            CAPTURE(step);
            const Run run = calibrate(light_frame(), dark_frame(1.0 / step), directory);
            CHECK(contains(run.warnings, turned));
            CHECK(contains(run.warnings, " times as strong in the lights"));
            CHECK(contains(run.warnings, "; its samples were multiplied by " +
                                             std::to_string(static_cast<int>(step))));
            CHECK(largest_error(run.image) < 0.006);
            CHECK(history_contains(run.image, "on the scale of another bit depth, multiplied by"));
        }
    }
    SECTION("lights of fewer bits") {
        const Run run = calibrate(light_frame(1.0 / 16.0), dark_frame(1.0), directory);
        CHECK(contains(run.warnings, turned));
        CHECK(contains(run.warnings, "; its samples were multiplied by 0.0625"));
        CHECK(largest_error(run.image, 1.0 / 16.0) < 0.006);
    }
    SECTION("a dark of fewer bits in data numbers") {
        Image dark = dark_frame(1.0 / 16.0);
        for (float& sample : dark.samples()) {
            sample *= 65535.0F;
        }
        const Run run = calibrate(light_frame(), dark, directory);
        CHECK(contains(run.warnings, "was in data numbers"));
        CHECK(contains(run.warnings, turned));
        CHECK(largest_error(run.image) < 0.006);
    }
    SECTION("its pedestal is in its own data numbers") {
        Image dark = dark_frame(1.0 / 16.0);
        for (float& sample : dark.samples()) {
            sample += 50.0F / 65535.0F;
        }
        dark.metadata().keywords.push_back({"PEDESTAL", 50.0, "in data numbers"});
        const Run run = calibrate(light_frame(), dark, directory);
        CHECK(contains(run.warnings, turned));
        CHECK(largest_error(run.image) < 0.006);
    }
    SECTION("with other exposures it only warns") {
        // A quarter of the exposure explains hot pixels of a quarter of the strength.
        const Settings shorter{15.0, -10.0, 100.0};
        CHECK_FALSE(contains(calibrate(light_frame(), dark_frame(1.0, shorter), directory).warnings,
                             "bit depth"));
        const Run run = calibrate(light_frame(), dark_frame(1.0 / 16.0, shorter), directory);
        CHECK(contains(run.warnings, perhaps));
        CHECK_FALSE(contains(run.warnings, turned));
    }
    SECTION("the exposure of the dark is the total of its frames") {
        // 4 and 16 frames, whose hot pixels would fit in the smaller bit depth.
        for (const double frames : {4.0, 16.0}) {
            const auto weak = [&](Image image) {
                for (float& sample : image.samples()) {
                    sample = static_cast<float>(0.05 * static_cast<double>(sample));
                }
                return image;
            };
            Image dark = weak(dark_frame(1.0));
            starbench::test::set_keyword(dark, "EXPTIME", 60.0 * frames);
            const Run run = calibrate(weak(light_frame()), dark, directory);
            CHECK_FALSE(contains(run.warnings, "bit depth"));
            CHECK(largest_error(run.image, 0.05) < 0.006);
        }
    }
    SECTION("a dark that would lie above the light stays as it is") {
        // Strong hot pixels in a light whose level is far below that of the dark times 4.
        const auto weak = [](Image image) {
            for (float& sample : image.samples()) {
                sample = static_cast<float>(0.1 * static_cast<double>(sample));
            }
            return image;
        };
        const Image light = weak(frame(1.0, 60.0, 0.0, 0.0005, {}));
        const Run certain = calibrate(light, weak(frame(1.0, 15.0, 0.0, 0.0002, {})), directory);
        CHECK(contains(certain.warnings, perhaps));
        CHECK_FALSE(contains(certain.warnings, turned));
        const Settings no_gain{60.0, -10.0, {}};
        CHECK_FALSE(contains(
            calibrate(light, weak(frame(1.0, 15.0, 0.0, 0.0002, no_gain)), directory).warnings,
            "bit depth"));
    }
    SECTION("pedestals do not count in the level") {
        // A dark without its bias, kept above 0 by a pedestal that would be far above the light.
        Image dark = dark_frame(1.0 / 16.0);
        for (float& sample : dark.samples()) {
            sample += static_cast<float>((400.0 - 65535.0 * bias / 16.0) / 65535.0);
        }
        dark.metadata().keywords.push_back({"PEDESTAL", 400.0, "in data numbers"});
        CHECK(contains(calibrate(light_frame(), dark, directory).warnings, turned));
    }
    SECTION("the lights of the settings of the dark are asked first") {
        // Alone, the short light would only give a warning, and for a step of 4 not even that.
        for (const double step : {16.0, 4.0}) {
            const Settings other{60.0 / step, -10.0, 100.0};
            const std::vector<std::filesystem::path> lights{
                starbench::test::save_frame(light_frame(1.0, other), directory / "short.fits"),
                starbench::test::save_frame(light_frame(), directory / "long.fits")};
            CalibrationOptions options;
            options.master_dark =
                starbench::test::save_frame(dark_frame(1.0 / step), directory / "dark.fits");
            CalibrationOutput output;
            output.directory = directory / "results";
            output.existing = starbench::ExistingResults::replace;
            CHECK(contains(starbench::calibrate_frames(lights, options, output).warnings, turned));
        }
    }
    SECTION("a light that tells nothing is passed over") {
        const Image empty(width, height, 1);
        const Settings other_gain{60.0, -10.0, 101.0};
        const Image bright = frame(1.0, 60.0, 0.45, 0.01, {});
        for (const Image& first : {empty, light_frame(1.0, other_gain), bright}) {
            const std::vector<std::filesystem::path> lights{
                starbench::test::save_frame(first, directory / "first.fits"),
                starbench::test::save_frame(light_frame(), directory / "second.fits")};
            CalibrationOptions options;
            options.master_dark =
                starbench::test::save_frame(dark_frame(1.0 / 16.0), directory / "dark.fits");
            CalibrationOutput output;
            output.directory = directory / "results";
            output.existing = starbench::ExistingResults::replace;
            CHECK(contains(starbench::calibrate_frames(lights, options, output).warnings, turned));
        }
    }
    SECTION("a run that goes on with the rest decides as one that does all") {
        // Only the first light has the temperature of the dark; its result is there already.
        const Settings warmer{60.0, -8.5, 100.0};
        const std::vector<std::filesystem::path> lights{
            starbench::test::save_frame(light_frame(), directory / "cold.fits"),
            starbench::test::save_frame(light_frame(1.0, warmer), directory / "warm.fits")};
        CalibrationOptions options;
        options.master_dark =
            starbench::test::save_frame(dark_frame(1.0 / 16.0), directory / "dark.fits");
        options.clip = false;
        CalibrationOutput output;
        output.directory = directory / "rest";
        output.existing = starbench::ExistingResults::skip;
        static_cast<void>(starbench::calibrate_frames(std::span(lights).first(1), options, output));
        const auto rest = starbench::calibrate_frames(lights, options, output);
        CHECK(rest.kept == 1);
        CHECK(contains(rest.warnings, turned));
        CHECK(largest_error(starbench::load_image(rest.frames[1].output)) < 0.006);
    }
    SECTION("a bias on the same scale goes with the dark") {
        // The dark contains the bias, and its current is scaled to the light: both are needed.
        const auto bias_of = [&](double scale) {
            Image image(width, height, 1);
            std::fill(image.samples().begin(), image.samples().end(),
                      static_cast<float>(scale * bias));
            return starbench::test::save_frame(image, directory / "bias.fits");
        };
        CalibrationOptions options;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        options.master_bias = bias_of(1.0 / 16.0);
        const Run both = calibrate(light_frame(), dark_frame(1.0 / 16.0), directory, options);
        CHECK(contains(both.warnings, turned));
        CHECK(contains(both.warnings, "is on the scale on which the master dark was; its samples "
                                      "were multiplied by 16 too"));
        CHECK(largest_error(both.image) < 0.006);

        options.master_bias = bias_of(1.0);
        const Run dark_only = calibrate(light_frame(), dark_frame(1.0 / 16.0), directory, options);
        CHECK(contains(dark_only.warnings, turned));
        CHECK_FALSE(contains(dark_only.warnings, "the master bias"));
        CHECK(largest_error(dark_only.image) < 0.006);

        // A dark without the bias says nothing of it, whatever its level.
        Image current = dark_frame(1.0 / 16.0);
        for (float& sample : current.samples()) {
            sample -= static_cast<float>(bias / 16.0);
        }
        options.dark_includes_bias = false;
        const Run unknown = calibrate(light_frame(), current, directory, options);
        CHECK(contains(unknown.warnings, turned));
        CHECK(contains(unknown.warnings, "is taken as it is: its level does not tell"));
        CHECK(largest_error(unknown.image) < 0.006);
    }
    SECTION("another temperature or gain may be why") {
        for (const Settings& other : {Settings{60.0, -22.0, 100.0}, Settings{60.0, -10.0, 220.0}}) {
            const Run run = calibrate(light_frame(), dark_frame(0.25, other), directory);
            CHECK_FALSE(contains(run.warnings, "bit depth"));
        }
    }
    SECTION("without the settings it only warns") {
        for (const Settings& unknown :
             {Settings{{}, -10.0, 100.0}, Settings{60.0, {}, 100.0}, Settings{60.0, -10.0, {}}}) {
            const Run run = calibrate(light_frame(), dark_frame(1.0 / 16.0, unknown), directory);
            CHECK(contains(run.warnings, perhaps));
            CHECK_FALSE(contains(run.warnings, turned));
            CHECK_FALSE(history_contains(run.image, "bit depth"));
        }
    }
    SECTION("samples beyond the smaller bit depth speak against it") {
        Image dark = dark_frame(1.0 / 16.0);
        dark.at(3, 3) = 0.5F;
        CHECK_FALSE(contains(calibrate(light_frame(), dark, directory).warnings, "bit depth"));
    }
    SECTION("other factors are left alone") {
        for (const double scale : {0.5, 0.2, 1.0 / 8.0, 1.0 / 32.0}) {
            CAPTURE(scale);
            const Run run = calibrate(light_frame(), dark_frame(scale), directory);
            CHECK_FALSE(contains(run.warnings, "bit depth"));
        }
    }
    SECTION("switched off with the data numbers") {
        CalibrationOptions options;
        options.detect_data_numbers = false;
        const Run run = calibrate(light_frame(), dark_frame(1.0 / 16.0), directory, options);
        CHECK_FALSE(contains(run.warnings, "bit depth"));
        CHECK(largest_error(run.image) > 0.02);
    }
}
