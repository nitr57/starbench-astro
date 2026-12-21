// SPDX-License-Identifier: GPL-3.0-or-later

// Calibration with master frames (CalibrationMasters, calibrate_frames), on synthetic frames
// (frame_test_support.h): the formulas for every combination of masters, the flat normalisation
// per channel and per CFA site, a flat sky recovered from vignetted lights, warnings, errors, the
// rules for output files and cancellation.

#include "frame_test_support.h"
#include "frames/calibration_hook.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <mutex>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::CalibratedFrame;
using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::ExecutionContext;
using starbench::FlatNormalisation;
using starbench::Image;
using starbench::ParameterError;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::test::SyntheticSensor;

namespace {

using Paths = std::vector<std::filesystem::path>;

// An image of one value per channel, with keywords.
Image constant_image(std::size_t width, std::size_t height, std::vector<float> values) {
    Image image(width, height, values.size());
    for (std::size_t c = 0; c < values.size(); ++c) {
        std::fill(image.plane(c).begin(), image.plane(c).end(), values[c]);
    }
    return image;
}

// A 4 x 3 image whose sample i of channel c is base + step x i + c / 10.
Image ramp(float base, float step, std::size_t channels = 1) {
    Image image(4, 3, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t i = 0; i < 12; ++i) {
            image.plane(c)[i] = base + step * static_cast<float>(i) + static_cast<float>(c) / 10.0F;
        }
    }
    return image;
}

Image with_exposure(Image image, double exposure) {
    starbench::test::set_keyword(image, "EXPTIME", exposure);
    return image;
}

std::size_t history_count(const Image& image, const std::string& text) {
    return static_cast<std::size_t>(std::count_if(
        image.metadata().keywords.begin(), image.metadata().keywords.end(),
        [&](const starbench::HeaderKeyword& keyword) {
            return keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos;
        }));
}

const starbench::HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

// The expected sample, computed in double as the formula says and rounded once.
float expected(double value) { return static_cast<float>(value); }

} // namespace

// --- The formulas -----------------------------------------------------------------------------

TEST_CASE("Calibration subtracts bias and dark as the options say", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_formulas");
    const Image light = with_exposure(ramp(0.5F, 0.01F), 120.0);
    const Image bias = ramp(0.02F, 0.0005F);
    const Image dark = with_exposure(ramp(0.05F, 0.002F), 60.0); // contains the bias
    const auto bias_path = starbench::test::save_frame(bias, directory / "bias.fits");
    const auto dark_path = starbench::test::save_frame(dark, directory / "dark.fits");
    const auto calibrated = [&](const CalibrationOptions& options) {
        Image image = light;
        const CalibrationMasters masters(options);
        const auto report = masters.calibrate(image, "light");
        return std::pair{image, report};
    };
    const auto at = [](const Image& image, std::size_t i) { return image.samples()[i]; };

    SECTION("bias only") {
        CalibrationOptions options;
        options.master_bias = bias_path;
        const auto [image, report] = calibrated(options);
        CHECK(std::isnan(report.dark_scale));
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK(at(image, i) == expected(double{at(light, i)} - double{at(bias, i)}));
        }
        CHECK(history_count(image, "subtracted master bias bias.fits") == 1);
        CHECK(CalibrationMasters(options).warnings().empty());
    }
    SECTION("a dark that contains the bias, as it is") {
        CalibrationOptions options;
        options.dark_scaling = starbench::DarkScaling::none;
        options.master_dark = dark_path;
        const auto [image, report] = calibrated(options);
        CHECK(report.dark_scale == 1.0);
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK(at(image, i) == expected(double{at(light, i)} - double{at(dark, i)}));
        }
        CHECK(history_count(image, "subtracted master dark dark.fits (with bias)") == 1);
        // Its exposure differs from the light's.
        REQUIRE(report.warnings.size() == 1);
        CHECK_THAT(report.warnings[0],
                   ContainsSubstring("light: its exposure (120 s) differs from that of the "
                                     "master dark (60 s)"));

        // A bias given as well is not used.
        options.master_bias = bias_path;
        const auto [same, ignored] = calibrated(options);
        CHECK(starbench::test::identical(same, image));
        const CalibrationMasters masters(options);
        REQUIRE(masters.warnings().size() == 1);
        CHECK_THAT(masters.warnings()[0], ContainsSubstring("master bias is not used"));
    }
    SECTION("a dark of the dark current only, with the bias") {
        CalibrationOptions options;
        options.dark_scaling = starbench::DarkScaling::none;
        options.master_bias = bias_path;
        options.master_dark = dark_path;
        options.dark_includes_bias = false;
        const auto [image, report] = calibrated(options);
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK(at(image, i) ==
                  expected(double{at(light, i)} - double{at(bias, i)} - double{at(dark, i)}));
        }
        CHECK(history_count(image, "(dark current only)") == 1);

        options.master_bias.reset();
        CHECK_THAT(CalibrationMasters(options).warnings().at(0),
                   ContainsSubstring("the bias stays in the results"));
    }
    SECTION("a scaled dark that contains the bias") {
        CalibrationOptions options;
        options.master_bias = bias_path;
        options.master_dark = dark_path;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        const auto [image, report] = calibrated(options);
        CHECK(report.dark_scale == 2.0);
        CHECK(report.warnings.empty()); // the exposure is not compared when scaling
        for (std::size_t i = 0; i < 12; ++i) {
            const double current = double{at(dark, i)} - double{at(bias, i)};
            CHECK(at(image, i) ==
                  expected(double{at(light, i)} - double{at(bias, i)} - 2.0 * current));
        }
        CHECK(history_count(image, "minus its bias, scaled by 2 (exposures)") == 1);
    }
    SECTION("a scaled dark of the dark current only") {
        CalibrationOptions options;
        options.master_bias = bias_path;
        options.master_dark = dark_path;
        options.dark_includes_bias = false;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        const auto [image, report] = calibrated(options);
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK(at(image, i) ==
                  expected(double{at(light, i)} - double{at(bias, i)} - 2.0 * double{at(dark, i)}));
        }
    }
    SECTION("scaling needs exposure times and the right masters") {
        CalibrationOptions options;
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        CHECK_THROWS_AS(CalibrationMasters(options), ParameterError);
        options.master_dark = dark_path;
        CHECK_THROWS_AS(CalibrationMasters(options), ParameterError); // no bias
        options.master_bias = bias_path;
        const CalibrationMasters masters(options);
        Image without_exposure = ramp(0.5F, 0.01F);
        const Image before = without_exposure;
        CHECK_THROWS_WITH(masters.calibrate(without_exposure, "light"),
                          ContainsSubstring("light has no exposure time"));
        CHECK(starbench::test::identical(without_exposure, before));

        starbench::test::save_frame(ramp(0.05F, 0.002F), directory / "dark_no_exposure.fits");
        options.master_dark = directory / "dark_no_exposure.fits";
        Image image = light;
        CHECK_THROWS_WITH(CalibrationMasters(options).calibrate(image, "light"),
                          ContainsSubstring("no exposure time above 0"));
    }
}

TEST_CASE("Dark optimisation recovers a known factor", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_dark_optimisation");
    // A bias with a column pattern, dark current with hot pixels of many strengths, a flat sky of
    // 0.1 and Gaussian noise of 0.002. The master dark has 300 s, the light 90 s: the factor is
    // 0.3.
    constexpr std::size_t width = 80;
    constexpr std::size_t height = 60;
    std::mt19937 random(3);
    std::normal_distribution<double> noise(0.0, 0.002);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    Image bias(width, height, 1);
    Image dark(width, height, 1);
    Image current(width, height, 1);
    Image light(width, height, 1);
    std::vector<std::size_t> hot;
    for (std::size_t i = 0; i < width * height; ++i) {
        const double level = 0.02 + 0.001 * static_cast<double>(i % 5);
        double rate = 2e-6;
        if (uniform(random) < 0.03) {
            rate += 1e-3 * (0.05 + uniform(random));
            hot.push_back(i);
        }
        bias.samples()[i] = static_cast<float>(level);
        dark.samples()[i] = static_cast<float>(level + rate * 300.0);
        current.samples()[i] = static_cast<float>(rate * 300.0);
        light.samples()[i] = static_cast<float>(level + rate * 90.0 + 0.1 + noise(random));
    }
    starbench::test::set_keyword(dark, "EXPTIME", 300.0);
    starbench::test::set_keyword(current, "EXPTIME", 300.0);
    starbench::test::set_keyword(light, "EXPTIME", 90.0);
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.measure_noise = false;
    const auto calibrated = [&](const CalibrationOptions& chosen) {
        Image image = light;
        const auto report = CalibrationMasters(chosen).calibrate(image, "light");
        return std::pair{image, report};
    };
    // The largest departure of a hot pixel from the sky.
    const auto hot_residual = [&](const Image& image) {
        double largest = 0.0;
        for (const std::size_t i : hot) {
            largest = std::max(largest, std::abs(double{image.samples()[i]} - 0.1));
        }
        return largest;
    };

    SECTION("the optimised factor is the known one") {
        const auto [image, report] = calibrated(options);
        CHECK(report.dark_scaling == starbench::DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinAbs(0.3, 0.005));
        CHECK(history_count(image, "subtracted master dark dark.fits minus its bias, scaled by") ==
              1);
        CHECK(history_count(image, "(optimised over") == 1);
        // The hot pixels are gone, within 6 times the noise.
        CHECK(hot_residual(image) < 0.012);
        // Taken as it is, the dark of the longer exposure leaves holes.
        options.dark_scaling = starbench::DarkScaling::none;
        CHECK(hot_residual(calibrated(options).first) > 0.05);
        // Scaled by the exposures, the factor is exact.
        options.dark_scaling = starbench::DarkScaling::exposure_time;
        CHECK(calibrated(options).second.dark_scale == 0.3);
    }
    SECTION("a window and a threshold") {
        options.dark_optimisation_window = 32;
        options.dark_optimisation_threshold = 0.0;
        const auto [image, report] = calibrated(options);
        CHECK_THAT(report.dark_scale, WithinAbs(0.3, 0.01));
        CHECK(history_count(image, "of the central 32 px square)") == 1);
        options.dark_optimisation_threshold = 10.5;
        CHECK_THROWS_AS(CalibrationMasters(options), ParameterError);
    }
    SECTION("a dark of the dark current only") {
        options.master_dark = starbench::test::save_frame(current, directory / "current.fits");
        options.dark_includes_bias = false;
        const auto [image, report] = calibrated(options);
        CHECK_THAT(report.dark_scale, WithinAbs(0.3, 0.005));
        CHECK(hot_residual(image) < 0.012);
        // Without a bias the current is the whole dark: still optimised.
        options.master_bias.reset();
        CHECK_THAT(calibrated(options).second.dark_scale, WithinAbs(0.3, 0.005));
    }
    SECTION("no bias to separate the dark current: the dark as it is") {
        options.master_bias.reset();
        const auto [image, report] = calibrated(options);
        CHECK(report.dark_scale == 1.0);
        CHECK(history_count(image, "(with bias), not scaled: no master bias separates the dark "
                                   "current from the bias") == 1);
    }
}

TEST_CASE("Overscan is subtracted and the frames cropped", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_overscan");
    // A raw frame of 41 x 20 pixels: one overscan column on the left whose level (0.04 + a row
    // ramp read as its median) lies under the whole frame, and the image to its right.
    constexpr std::size_t raw_width = 41;
    constexpr std::size_t height = 20;
    const auto raw = [&](double sky, bool cfa) {
        Image image(raw_width, height, 1);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < raw_width; ++x) {
                const double level = 0.04 + 0.0001 * static_cast<double>(y);
                const double signal =
                    x == 0 ? 0.0 : sky * (cfa && (x % 2 == 1) == (y % 2 == 0) ? 2.0 : 1.0);
                image.at(x, y) = static_cast<float>(level + signal);
            }
        }
        if (cfa) {
            image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return image;
    };
    CalibrationOptions options;
    options.measure_noise = false;
    options.overscan = starbench::parse_overscan("1,0,40,20; 0,0,1,20 > 1,0,40,20");
    REQUIRE(options.overscan);
    CHECK(starbench::overscan_text(options.overscan) == "1,0,40,20; 0,0,1,20 > 1,0,40,20");
    // The median of the overscan column: that of 0.04 + 0.0001 y for y = 0 ... 19.
    const double median = 0.04 + 0.0001 * 9.5;

    Image light = raw(0.2, false);
    static_cast<void>(CalibrationMasters(options).calibrate(light, "light"));
    REQUIRE(light.width() == 40);
    REQUIRE(light.height() == height);
    for (std::size_t y = 0; y < height; ++y) {
        const double level = 0.04 + 0.0001 * static_cast<double>(y);
        CHECK_THAT(light.at(0, y), WithinAbs(level + 0.2 - median, 1e-6));
    }
    CHECK(history_count(light, "subtracted overscan") == 1);
    CHECK(history_count(light, "cropped to 40 x 20 at 1, 0") == 1);

    // A master bias of the raw size is corrected and cropped the same way; one of the image's
    // size is taken as it is.
    options.master_bias = starbench::test::save_frame(raw(0.0, false), directory / "bias.fits");
    Image with_bias = raw(0.2, false);
    static_cast<void>(CalibrationMasters(options).calibrate(with_bias, "light"));
    CHECK(with_bias.width() == 40);
    for (std::size_t i = 0; i < with_bias.samples().size(); ++i) {
        CHECK_THAT(with_bias.samples()[i], WithinAbs(0.2, 1e-6));
    }
    options.master_bias = starbench::test::save_frame(constant_image(40, height, {0.0F}),
                                                      directory / "cropped_bias.fits");
    Image cropped_bias = raw(0.2, false);
    static_cast<void>(CalibrationMasters(options).calibrate(cropped_bias, "light"));
    CHECK(cropped_bias.width() == 40);

    // Cropping at an odd column moves the colour filter pattern: RGGB becomes GRBG.
    options.master_bias.reset();
    Image colour = raw(0.1, true);
    const auto report = CalibrationMasters(options).calibrate(colour, "light");
    REQUIRE(report.cfa_pattern);
    CHECK(report.cfa_pattern->text() == "GRBG");
    const auto* pattern = find_keyword(colour, "BAYERPAT");
    REQUIRE(pattern != nullptr);
    CHECK(pattern->value == starbench::HeaderValue{std::string("GRBG")});

    // Rectangles that do not fit.
    CHECK_THROWS_AS(starbench::parse_overscan("1,0,40,20"), ParameterError);
    CHECK_THROWS_AS(starbench::parse_overscan("1,0,40,20; 0,0,0,20 > 1,0,40,20"), ParameterError);
    CHECK_FALSE(starbench::parse_overscan(""));
    options.overscan = starbench::parse_overscan("1,0,50,20; 0,0,1,20 > 1,0,50,20");
    Image small = raw(0.2, false);
    CHECK_THROWS_AS(CalibrationMasters(options).calibrate(small, "light"), ProcessError);
}

TEST_CASE("Calibration divides by the flat normalised per channel", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_flat_channels");
    // A flat of three channels at different levels, with a dip in one pixel of each.
    Image flat = constant_image(4, 3, {0.5F, 0.8F, 0.25F});
    for (std::size_t c = 0; c < 3; ++c) {
        flat.plane(c)[5] *= 0.5F;
    }
    CalibrationOptions options;
    options.flat_trim = 0.0; // the plain mean
    options.master_flat = starbench::test::save_frame(flat, directory / "flat.fits");
    const CalibrationMasters masters(options);
    CHECK(masters.flat_normalisation() == FlatNormalisation::per_channel);
    REQUIRE(masters.flat_means().size() == 3);
    // Only a flat: the bias is divided with the light.
    REQUIRE(masters.warnings().size() == 1);
    CHECK_THAT(masters.warnings()[0], ContainsSubstring("neither a master bias nor a master dark"));

    // A light that is the flat times a constant comes out flat.
    Image light(4, 3, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < 12; ++i) {
            light.plane(c)[i] =
                0.3F * flat.plane(c)[i] / static_cast<float>(masters.flat_means()[c]);
        }
    }
    static_cast<void>(masters.calibrate(light, "light"));
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(masters.flat_means()[c],
                   WithinRel(double{flat.plane(c)[0]} * (11.0 + 0.5) / 12.0, 1e-6));
        for (std::size_t i = 0; i < 12; ++i) {
            CHECK_THAT(light.plane(c)[i], WithinAbs(0.3, 1e-6));
        }
    }
    CHECK(history_count(light, "divided by master flat flat.fits normalised per_channel") == 1);

    SECTION("a flat that is too small somewhere") {
        flat.plane(1)[7] = 0.0F;
        flat.plane(2)[2] = std::numeric_limits<float>::quiet_NaN();
        options.master_flat = starbench::test::save_frame(flat, directory / "holes.fits");
        Image image = constant_image(4, 3, {0.4F, 0.4F, 0.4F});
        const auto report = CalibrationMasters(options).calibrate(image, "light");
        CHECK(report.samples_without_flat == 2);
        CHECK(std::isnan(image.plane(1)[7]));
        CHECK(std::isnan(image.plane(2)[2]));
        CHECK(std::isfinite(image.plane(0)[7]));

        // Every sample of the dipped pixel is below a minimum of 0.6.
        options.minimum_flat = 0.6;
        Image dipped = constant_image(4, 3, {0.4F, 0.4F, 0.4F});
        const auto strict = CalibrationMasters(options).calibrate(dipped, "light");
        CHECK(strict.samples_without_flat == 5);
        CHECK(std::isnan(dipped.plane(0)[5]));
    }
    SECTION("flats that cannot be used") {
        options.master_flat = starbench::test::save_frame(constant_image(4, 3, {0.5F, 0.0F, 0.5F}),
                                                          directory / "z.fits");
        CHECK_THROWS_WITH(CalibrationMasters(options), ContainsSubstring("it must be above 0"));
        options.master_flat = directory / "flat.fits";
        options.flat_normalisation = FlatNormalisation::per_cfa_site;
        CHECK_THROWS_WITH(CalibrationMasters(options), ContainsSubstring("single-channel flat"));
        options.flat_normalisation = FlatNormalisation::automatic;
        options.minimum_flat = 0.0;
        CHECK_THROWS_AS(CalibrationMasters(options), ParameterError);
    }
}

TEST_CASE("Calibration normalises a CFA flat per site of the 2 x 2 cell", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_flat_cfa");
    // A raw flat of a colour sensor: red, green, green and blue places at their own levels, with
    // vignetting.
    const SyntheticSensor sensor{.width = 16, .height = 10};
    const std::vector<double> vignetting = sensor.flat(0);
    const std::array<double, 4> levels{0.3, 0.7, 0.65, 0.2};
    Image flat(16, 10, 1);
    for (std::size_t y = 0; y < 10; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            flat.at(x, y) =
                static_cast<float>(levels[(y % 2) * 2 + x % 2] * vignetting[y * 16 + x]);
        }
    }
    starbench::test::set_keyword(flat, "XBINNING", 1.0);
    flat.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    CalibrationOptions options;
    // Automatic chooses per CFA colour for a flat with a known pattern (see
    // calibration_options_test.cpp); the four places are asked for here.
    options.flat_normalisation = FlatNormalisation::per_cfa_site;
    options.master_flat = starbench::test::save_frame(flat, directory / "flat.fits");
    options.master_bias =
        starbench::test::save_frame(constant_image(16, 10, {0.0F}), directory / "bias.fits");
    const CalibrationMasters masters(options);
    CHECK(masters.flat_normalisation() == FlatNormalisation::per_cfa_site);
    REQUIRE(masters.flat_means().size() == 4);
    CHECK(masters.flat_means()[0] < masters.flat_means()[1]);
    CHECK(masters.flat_means()[3] < masters.flat_means()[0]);

    // A grey sky through the colour filters and the vignetting: each filter colour keeps its
    // level and the vignetting is gone.
    Image light(16, 10, 1);
    for (std::size_t y = 0; y < 10; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            light.at(x, y) = flat.at(x, y) * 0.5F;
        }
    }
    starbench::test::set_keyword(light, "XBINNING", 2.0);
    const auto report = masters.calibrate(light, "light");
    for (std::size_t site = 0; site < 4; ++site) {
        const double level = 0.5 * masters.flat_means()[site];
        for (std::size_t y = site / 2; y < 10; y += 2) {
            for (std::size_t x = site % 2; x < 16; x += 2) {
                CHECK_THAT(light.at(x, y), WithinRel(level, 1e-5));
            }
        }
    }
    REQUIRE(report.warnings.size() == 1);
    CHECK_THAT(report.warnings[0], ContainsSubstring("horizontal binning (2) differs from that "
                                                     "of the master flat (1)"));

    // Per channel when asked: then the colour levels are divided out as well.
    options.flat_normalisation = FlatNormalisation::per_channel;
    CHECK(CalibrationMasters(options).flat_means().size() == 1);
}

TEST_CASE("Calibration adds a pedestal and clips only when asked", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_pedestal");
    Image light = constant_image(4, 3, {0.1F});
    light.plane(0)[0] = 1.5F;
    light.metadata().keywords.push_back({"PEDESTAL", 0.5, "old"});
    CalibrationOptions options;
    options.input_pedestal = starbench::InputPedestal::none; // the light's PEDESTAL is replaced
    options.measure_noise = false;
    options.clip = false;
    options.master_bias =
        starbench::test::save_frame(constant_image(4, 3, {0.2F}), directory / "bias.fits");
    options.output_pedestal = 3276.75; // data numbers: 0.05
    Image unclipped = light;
    static_cast<void>(CalibrationMasters(options).calibrate(unclipped, "light"));
    CHECK(unclipped.plane(0)[1] == expected(0.1F - double{0.2F} + 3276.75 / 65535.0));
    CHECK(unclipped.plane(0)[1] < 0.0F);
    CHECK(unclipped.plane(0)[0] > 1.0F);
    const auto* pedestal = find_keyword(unclipped, "PEDESTAL");
    REQUIRE(pedestal != nullptr);
    CHECK(pedestal->value == starbench::HeaderValue{3276.75});
    CHECK(history_count(unclipped, "added pedestal 3276.75 DN") == 1);

    options.clip = true;
    options.output_pedestal = 0.0;
    Image clipped = light;
    static_cast<void>(CalibrationMasters(options).calibrate(clipped, "light"));
    CHECK(clipped.plane(0)[1] == 0.0F);
    CHECK(clipped.plane(0)[0] == 1.0F);
    CHECK(find_keyword(clipped, "PEDESTAL") == nullptr);
    CHECK(history_count(clipped, "limited to 0 to 1") == 1);

    options.output_pedestal = std::numeric_limits<double>::infinity();
    CHECK_THROWS_AS(CalibrationMasters(options), ParameterError);
}

TEST_CASE("Calibration checks sizes and warns about other settings", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_checks");
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(ramp(0.0F, 0.0F), directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(ramp(0.0F, 0.0F, 3), directory / "dark.fits");
    CHECK_THROWS_WITH(CalibrationMasters(options),
                      ContainsSubstring("the master dark is 4 x 3 pixels with 3 channels"));

    Image dark = with_exposure(ramp(0.0F, 0.0F), 60.0);
    starbench::test::set_keyword(dark, "CCD-TEMP", -10.0);
    starbench::test::set_keyword(dark, "GAIN", 100.0);
    starbench::test::set_keyword(dark, "OFFSET", 50.0);
    starbench::test::set_keyword(dark, "YBINNING", 1.0);
    options.master_bias.reset();
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    const CalibrationMasters masters(options);

    Image light = with_exposure(ramp(0.3F, 0.0F), 60.3); // within 1 %
    starbench::test::set_keyword(light, "CCD-TEMP", -8.5);
    starbench::test::set_keyword(light, "GAIN", 0.0);
    starbench::test::set_keyword(light, "OFFSET", 50.0);
    starbench::test::set_keyword(light, "YBINNING", 2.0);
    const auto report = masters.calibrate(light, "M31_0001.fits");
    REQUIRE(report.warnings.size() == 3);
    CHECK(report.warnings[0] == "M31_0001.fits: its temperature (-8.5 degrees C) differs from "
                                "that of the master dark (-10 degrees C)");
    CHECK_THAT(report.warnings[1], ContainsSubstring("its gain (0) differs"));
    CHECK_THAT(report.warnings[2], ContainsSubstring("its vertical binning (2) differs"));

    Image wrong = ramp(0.3F, 0.0F, 3);
    const Image before = wrong;
    CHECK_THROWS_WITH(masters.calibrate(wrong, "big.fits"),
                      ContainsSubstring("big.fits is 4 x 3 pixels with 3 channels"));
    CHECK(starbench::test::identical(wrong, before));
}

TEST_CASE("Calibration gives the same bits with any number of threads", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_threads");
    SyntheticSensor sensor{.width = 70, .height = 45, .channels = 3};
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(
        starbench::test::synthetic_frame(sensor, 0.0, 0.0, 1), directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(
        starbench::test::synthetic_frame(sensor, 60.0, 0.0, 2), directory / "dark.fits");
    options.master_flat = starbench::test::save_frame(
        starbench::test::synthetic_frame(sensor, 1.0, 0.5, 3), directory / "flat.fits");
    options.dark_scaling = starbench::DarkScaling::exposure_time;
    const CalibrationMasters masters(options);
    const Image light = starbench::test::synthetic_frame(sensor, 90.0, 0.2, 4);
    Image reference = light;
    ExecutionContext single;
    single.thread_limit = 1;
    static_cast<void>(masters.calibrate(reference, "light", single));
    for (const unsigned threads : {2U, 5U, 0U}) {
        Image image = light;
        ExecutionContext context;
        context.thread_limit = threads;
        static_cast<void>(masters.calibrate(image, "light", context));
        CHECK(starbench::test::identical(image, reference));
    }
}

// --- A flat sky -------------------------------------------------------------------------------

TEST_CASE("Calibration with masters made from frames recovers a flat sky", "[calibration]") {
    const bool xisf = starbench::format_available(starbench::FileFormat::xisf);
    const auto directory = starbench::test::fresh_directory("calibration_flat_sky");
    SyntheticSensor sensor{.width = 96, .height = 64};
    const auto write = [&](const std::string& name, std::size_t count, double exposure,
                           double light, unsigned seed) {
        Paths paths;
        for (std::size_t k = 0; k < count; ++k) {
            paths.push_back(starbench::test::save_frame(
                starbench::test::synthetic_frame(sensor, exposure, light,
                                                 seed + static_cast<unsigned>(k)),
                directory / (name + "_" + std::to_string(k) + ".fits")));
        }
        return paths;
    };
    const auto save_master = [&](const Paths& frames, const std::string& name,
                                 starbench::FrameCombinationOptions options = {}) {
        const auto path = directory / (name + (xisf ? ".xisf" : ".fits"));
        starbench::save_image(starbench::combine_frames(frames, options).image, path);
        return path;
    };
    const auto bias = save_master(write("bias", 16, 0.0, 0.0, 1000), "master_bias");
    const auto dark = save_master(write("dark", 16, 120.0, 0.0, 2000), "master_dark");
    starbench::FrameCombinationOptions flat_options;
    flat_options.normalisation = starbench::FrameNormalisation::multiplicative;
    flat_options.subtract = bias;
    const auto flat = save_master(write("flat", 16, 0.5, 0.5, 3000), "master_flat", flat_options);
    constexpr double sky = 0.3;
    const Paths lights = write("light", 3, 120.0, sky, 4000);

    // Corner and centre medians of 16 x 16 pixels. The noise of a calibrated pixel is about 2 %
    // of the sky, that of such a median about 0.16 %.
    const auto region_median = [&](const Image& image, std::size_t x0, std::size_t y0) {
        std::vector<double> values;
        for (std::size_t y = y0; y < y0 + 16; ++y) {
            for (std::size_t x = x0; x < x0 + 16; ++x) {
                values.push_back(image.at(x, y));
            }
        }
        return starbench::test::median_of(values);
    };
    const auto corner_ratio = [&](const Image& image, double offset) {
        const double centre = region_median(image, 40, 24) - offset;
        double worst = 1.0;
        for (const auto& [x, y] :
             {std::pair<std::size_t, std::size_t>{0, 0}, {80, 0}, {0, 48}, {80, 48}}) {
            const double ratio = (region_median(image, x, y) - offset) / centre;
            if (std::abs(ratio - 1.0) > std::abs(worst - 1.0)) {
                worst = ratio;
            }
        }
        return worst;
    };

    CalibrationOptions options;
    options.master_bias = bias;
    options.master_dark = dark;
    options.master_flat = flat;
    CalibrationOutput output;
    output.directory = directory / "calibrated";
    output.format = xisf ? starbench::FileFormat::xisf : starbench::FileFormat::fits;
    const auto report = starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.calibrated == 3);
    CHECK(report.failed == 0);
    CHECK(report.flat_normalisation == FlatNormalisation::per_channel);
    // The master bias separates the dark current from the bias in the dark, which is optimised:
    // for darks of the lights' exposure the factor comes out near 1.
    CHECK(report.warnings.empty());

    for (const auto& frame : report.frames) {
        CAPTURE(frame.input);
        CHECK(frame.status == CalibratedFrame::Status::calibrated);
        CHECK_THAT(frame.calibration.dark_scale, WithinAbs(1.0, 0.05));
        CHECK(frame.output.filename().u8string().ends_with(
            xisf ? u8"_calibrated.xisf" : u8"_calibrated.fits"));
        const Image raw = starbench::load_image(frame.input);
        const Image calibrated = starbench::load_image(frame.output);
        CHECK(starbench::inspect_image(frame.output).sample_format ==
              starbench::SampleFormat::float32);
        // Before: the vignetting darkens the corner regions by about 20 %, the bias and dark
        // current lie under the sky. After: corners and centre agree within 1 %.
        const double before = corner_ratio(raw, 0.0222 + 120.0 * 1e-4);
        const double after = corner_ratio(calibrated, 0.0);
        CAPTURE(before, after);
        CHECK(before < 0.85);
        CHECK(std::abs(after - 1.0) < 0.01);
        // The sky keeps its level: the light times the flat divided by the flat normalised to a
        // mean of 1.
        const std::vector<double> truth = sensor.flat(0);
        const double flat_mean =
            std::accumulate(truth.begin(), truth.end(), 0.0) / static_cast<double>(truth.size());
        const double centre = region_median(calibrated, 40, 24);
        CHECK_THAT(centre, WithinRel(sky * flat_mean, 0.01));
        // The hot pixels are gone: each within about 4.5 times its noise.
        for (const std::size_t pixel : sensor.hot_pixels()) {
            CHECK(std::abs(calibrated.samples()[pixel] - centre) < 0.05);
        }
        CHECK(find_keyword(calibrated, "EXPTIME") != nullptr);
        CHECK(history_count(calibrated, "Starbench calibrate:") == 1);
    }
}

// --- Batches ----------------------------------------------------------------------------------

TEST_CASE("Calibrating a batch writes new files and never replaces inputs", "[calibration]") {
    const bool xisf = starbench::format_available(starbench::FileFormat::xisf);
    const std::string last = xisf ? "light_3_calibrated.xisf" : "light_3_calibrated.fits";
    const auto directory = starbench::test::fresh_directory("calibration_batch");
    const auto in = directory / "in";
    std::filesystem::create_directories(in);
    Paths lights;
    for (std::size_t k = 0; k < 4; ++k) {
        lights.push_back(starbench::test::save_frame(
            with_exposure(ramp(0.3F + 0.01F * static_cast<float>(k), 0.001F), 60.0),
            in / ("light_" + std::to_string(k) + (xisf && k == 3 ? ".xisf" : ".fit"))));
    }
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(ramp(0.02F, 0.0F), directory / "bias.fits");
    CalibrationOutput output;
    output.directory = directory / "out";

    const auto report = starbench::calibrate_frames(lights, options, output);
    CHECK(report.calibrated == 4);
    CHECK(starbench::test::directory_entries(output.directory) ==
          std::vector<std::string>{"light_0_calibrated.fits", "light_1_calibrated.fits",
                                   "light_2_calibrated.fits", last});
    // Each result is what calibrate gives for the loaded input.
    for (const auto& frame : report.frames) {
        Image expected_image = starbench::load_image(frame.input);
        static_cast<void>(CalibrationMasters(options).calibrate(expected_image, "light"));
        const Image written = starbench::load_image(frame.output);
        CHECK(std::equal(written.samples().begin(), written.samples().end(),
                         expected_image.samples().begin()));
    }

    SECTION("existing results fail, are replaced or are kept, as the output says") {
        starbench::test::write_file(output.directory / "light_1_calibrated.fits", "keep me");
        std::filesystem::remove(output.directory / "light_2_calibrated.fits");
        CHECK(output.existing == starbench::ExistingResults::fail);
        const auto again = starbench::calibrate_frames(lights, options, output);
        CHECK(again.calibrated == 1);
        CHECK(again.failed == 3);
        CHECK(again.kept == 0);
        CHECK_THAT(again.frames[1].error, ContainsSubstring("exists already"));
        CHECK(again.frames[2].status == CalibratedFrame::Status::calibrated);
        CHECK(starbench::test::read_file(output.directory / "light_1_calibrated.fits") ==
              "keep me");

        // Kept: the light is not read, and the next run does only the missing ones.
        std::filesystem::remove(output.directory / "light_2_calibrated.fits");
        output.existing = starbench::ExistingResults::skip;
        // The calls may come from several threads at once: collected under a lock, checked here.
        std::mutex told_mutex;
        std::vector<std::pair<std::size_t, CalibratedFrame::Status>> told;
        const auto kept = starbench::calibrate_frames(
            lights, options, output, {}, [&](std::size_t index, const CalibratedFrame& frame) {
                const std::lock_guard lock(told_mutex);
                told.emplace_back(index, frame.status);
            });
        CHECK(kept.calibrated == 1);
        CHECK(kept.kept == 3);
        CHECK(kept.failed == 0);
        CHECK(kept.frames[1].status == CalibratedFrame::Status::kept);
        CHECK(kept.frames[1].error.empty());
        CHECK(kept.frames[2].status == CalibratedFrame::Status::calibrated);
        CHECK(starbench::test::read_file(output.directory / "light_1_calibrated.fits") ==
              "keep me");
        // Every frame was told once, with its final status.
        std::sort(told.begin(), told.end());
        REQUIRE(told.size() == 4);
        for (std::size_t i = 0; i < told.size(); ++i) {
            CHECK(told[i].first == i);
            CHECK(told[i].second == kept.frames[i].status);
        }

        output.existing = starbench::ExistingResults::replace;
        const auto replaced = starbench::calibrate_frames(lights, options, output);
        CHECK(replaced.calibrated == 4);
        CHECK(starbench::load_image(output.directory / "light_1_calibrated.fits").width() == 4);
        // The result's path as the engine names it.
        CHECK(starbench::calibration_result_path(lights[3], output) ==
              output.directory / last);
    }
    SECTION("a result that would replace an input is refused before anything is read") {
        // The result of light_0.fit in its own folder with the suffix _x is light_0_x.fits, which
        // is another input. Allowing overwriting does not change that.
        std::filesystem::copy_file(lights[0], in / "light_0_x.fits");
        Paths with_target = lights;
        with_target.push_back(in / "light_0_x.fits");
        output.directory = in;
        output.suffix = "_x";
        output.existing = starbench::ExistingResults::replace;
        const auto before = starbench::test::read_file(in / "light_0_x.fits");
        CHECK_THROWS_WITH(starbench::calibrate_frames(with_target, options, output),
                          ContainsSubstring("would be written over the input"));
        CHECK(starbench::test::read_file(in / "light_0_x.fits") == before);
    }
    SECTION("a result that would replace a protected file is refused before anything is read") {
        // A light the caller lists but leaves out of the run: protected as the inputs are.
        std::filesystem::copy_file(lights[0], in / "light_0_x.fits");
        output.directory = in;
        output.suffix = "_x";
        output.existing = starbench::ExistingResults::replace;
        output.protected_files = {in / "light_0_x.fits"};
        const auto before = starbench::test::read_file(in / "light_0_x.fits");
        CHECK_THROWS_WITH(starbench::calibrate_frames(lights, options, output),
                          ContainsSubstring("would be written over the input"));
        CHECK(starbench::test::read_file(in / "light_0_x.fits") == before);
    }
    SECTION("a result that would replace a master is refused before anything is read") {
        // The master bias lies where the first light's result would go.
        std::filesystem::copy_file(*options.master_bias, in / "light_0_x.fits");
        options.master_bias = in / "light_0_x.fits";
        output.directory = in;
        output.suffix = "_x";
        output.existing = starbench::ExistingResults::replace;
        const auto before = starbench::test::read_file(in / "light_0_x.fits");
        CHECK_THROWS_WITH(starbench::calibrate_frames(lights, options, output),
                          ContainsSubstring("would be written over the input"));
        CHECK(starbench::test::read_file(in / "light_0_x.fits") == before);
    }
    SECTION("each light is told as soon as it ends, while the later ones are outstanding") {
        // One frame at a time: when light i is told, the results of the later lights are not
        // written yet. The calls are collected under a lock and checked on this thread.
        output.directory = directory / "told";
        ExecutionContext one_at_a_time;
        one_at_a_time.thread_limit = 1;
        std::mutex told_mutex;
        std::vector<std::pair<std::size_t, bool>> told;
        const auto done = starbench::calibrate_frames(
            lights, options, output, one_at_a_time,
            [&](std::size_t index, const CalibratedFrame& frame) {
                bool later_outstanding = true;
                for (std::size_t later = index + 1; later < lights.size(); ++later) {
                    later_outstanding = later_outstanding &&
                                        !std::filesystem::exists(starbench::calibration_result_path(
                                            lights[later], output));
                }
                const bool written = std::filesystem::exists(frame.output);
                const std::lock_guard lock(told_mutex);
                told.emplace_back(index, later_outstanding && written);
            });
        CHECK(done.calibrated == 4);
        REQUIRE(told.size() == 4);
        for (std::size_t i = 0; i < told.size(); ++i) {
            CHECK(told[i].first == i);
            CHECK(told[i].second);
        }
    }
    SECTION("a result that appears while its light is calibrated is replaced only with replace") {
        // The result of the second light appears after the light was looked at and calibrated,
        // just before its result is written.
        for (const auto existing :
             {starbench::ExistingResults::skip, starbench::ExistingResults::fail,
              starbench::ExistingResults::replace}) {
            const std::string mode(starbench::existing_results_identifier(existing));
            INFO(mode);
            output.directory = directory / ("appearing_" + mode);
            output.existing = existing;
            const auto second = starbench::calibration_result_path(lights[1], output);
            starbench::detail::set_calibration_result_hook(
                [&](const std::filesystem::path& result) {
                    if (result == second) {
                        starbench::test::write_file(second, "another program's");
                    }
                });
            // The hook holds a reference to second: it is taken away whatever the run does.
            struct WithoutHook {
                ~WithoutHook() { starbench::detail::set_calibration_result_hook({}); }
            } without_hook;
            const auto run = starbench::calibrate_frames(lights, options, output);
            starbench::detail::set_calibration_result_hook({});
            const CalibratedFrame& frame = run.frames[1];
            if (existing == starbench::ExistingResults::skip) {
                CHECK(frame.status == CalibratedFrame::Status::kept);
                CHECK(frame.error.empty());
                CHECK(run.kept == 1);
                CHECK(starbench::test::read_file(second) == "another program's");
            } else if (existing == starbench::ExistingResults::fail) {
                CHECK(frame.status == CalibratedFrame::Status::failed);
                CHECK_THAT(frame.error, ContainsSubstring("exists already"));
                CHECK(starbench::test::read_file(second) == "another program's");
            } else {
                CHECK(frame.status == CalibratedFrame::Status::calibrated);
                CHECK(starbench::load_image(second).width() == 4);
            }
            CHECK(run.calibrated == (existing == starbench::ExistingResults::replace ? 4 : 3));
            // No temporary file is left behind.
            CHECK(starbench::test::directory_entries(output.directory).size() == 4);
        }
    }
    SECTION("a result that appears before work on its light begins keeps the light unopened") {
        // The second light cannot be read; its result appears when the first light is told, one
        // frame at a time, after the results were looked at for the memory.
        output.directory = directory / "appearing_before";
        output.existing = starbench::ExistingResults::skip;
        std::filesystem::create_directories(directory / "unreadable");
        const auto broken = directory / "unreadable" / "broken.fits";
        starbench::test::write_file(broken, "SIMPLE  = not an image");
        const std::vector<std::filesystem::path> two{lights[0], broken};
        const auto second = starbench::calibration_result_path(broken, output);
        ExecutionContext one_at_a_time;
        one_at_a_time.thread_limit = 1;
        const auto run = starbench::calibrate_frames(
            two, options, output, one_at_a_time,
            [&](std::size_t index, const CalibratedFrame& /*frame*/) {
                if (index == 0) {
                    starbench::test::write_file(second, "another program's");
                }
            });
        CHECK(run.frames[0].status == CalibratedFrame::Status::calibrated);
        CHECK(run.frames[1].status == CalibratedFrame::Status::kept);
        CHECK(run.frames[1].error.empty());
        CHECK(run.failed == 0);
        CHECK(starbench::test::read_file(second) == "another program's");
    }
    SECTION("a light whose result is kept is not opened, not even for the memory") {
        // A large light whose result exists would need more than the budget, and a light that
        // cannot be read: both are kept, and the budget is planned for the small lights alone.
        output.directory = directory / "kept_unread";
        output.existing = starbench::ExistingResults::skip;
        output.memory_budget = std::size_t{48} << 20U;
        std::filesystem::create_directories(directory / "large");
        std::filesystem::create_directories(output.directory);
        const auto large = starbench::test::save_frame(constant_image(1600, 1600, {0.3F}),
                                                       directory / "large" / "large.fits");
        const auto broken = directory / "large" / "broken.fits";
        starbench::test::write_file(broken, "SIMPLE  = not an image");
        Paths with_kept{lights[0], large, broken, lights[1]};
        for (const auto& kept : {large, broken}) {
            starbench::test::write_file(starbench::calibration_result_path(kept, output), "kept");
        }
        const auto run = starbench::calibrate_frames(with_kept, options, output);
        CHECK(run.calibrated == 2);
        CHECK(run.kept == 2);
        CHECK(run.failed == 0);
        CHECK(run.frames[1].status == CalibratedFrame::Status::kept);
        CHECK(run.frames[2].status == CalibratedFrame::Status::kept);
        for (const std::string& warning : run.warnings) {
            CHECK_THAT(warning, !ContainsSubstring("memory budget"));
        }
    }
    SECTION("two inputs with the same result") {
        std::filesystem::create_directories(directory / "other");
        const auto twin =
            starbench::test::save_frame(ramp(0.3F, 0.0F), directory / "other" / "light_0.fits");
        Paths twins{lights[0], twin};
        CHECK_THROWS_WITH(starbench::calibrate_frames(twins, options, output),
                          ContainsSubstring("would both be written to"));
    }
    SECTION("invalid output settings") {
        CHECK_THROWS_AS(starbench::calibrate_frames({}, options, output), ProcessError);
        CalibrationOutput bad = output;
        bad.suffix = "";
        CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, bad), ProcessError);
        bad.suffix = "a/b";
        CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, bad), ProcessError);
        bad = output;
        bad.format = starbench::FileFormat::tiff;
        CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, bad), ProcessError);
        bad = output;
        bad.directory.clear();
        CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, bad), ProcessError);
    }
}

TEST_CASE("Frames of a batch fail on their own", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_failures");
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(ramp(0.02F, 0.0F), directory / "bias.fits");
    Paths lights;
    starbench::test::write_file(directory / "broken.fits", "not a FITS file");
    lights.push_back(directory / "broken.fits");
    lights.push_back(starbench::test::save_frame(ramp(0.3F, 0.0F, 3), directory / "rgb.fits"));
    for (std::size_t k = 0; k < 3; ++k) {
        lights.push_back(starbench::test::save_frame(
            ramp(0.3F, 0.001F), directory / ("light_" + std::to_string(k) + ".fits")));
    }
    CalibrationOutput output;
    output.directory = directory / "out";

    const auto report = starbench::calibrate_frames(lights, options, output);
    CHECK(report.calibrated == 3);
    CHECK(report.failed == 2);
    CHECK(report.frames[0].status == CalibratedFrame::Status::failed);
    CHECK_THAT(report.frames[0].error, ContainsSubstring("broken.fits"));
    CHECK_THAT(report.frames[1].error, ContainsSubstring("3 channels"));
    CHECK(starbench::test::directory_entries(output.directory).size() == 3);

    // Stopping at the first failure, one frame at a time: the others are not started.
    std::filesystem::remove_all(output.directory);
    output.stop_on_error = true;
    ExecutionContext single;
    single.thread_limit = 1;
    const auto stopped = starbench::calibrate_frames(lights, options, output, single);
    CHECK(stopped.failed == 1);
    CHECK(stopped.calibrated == 0);
    for (std::size_t k = 1; k < lights.size(); ++k) {
        CHECK(stopped.frames[k].status == CalibratedFrame::Status::not_started);
    }
    CHECK(starbench::test::directory_entries(output.directory).empty());
}

TEST_CASE("A cancelled batch leaves no partial results", "[calibration]") {
    const auto directory = starbench::test::fresh_directory("calibration_cancel");
    const SyntheticSensor sensor{.width = 200, .height = 150};
    Paths lights;
    for (std::size_t k = 0; k < 8; ++k) {
        lights.push_back(starbench::test::save_frame(
            starbench::test::synthetic_frame(sensor, 60.0, 0.1, 80 + static_cast<unsigned>(k)),
            directory / ("light_" + std::to_string(k) + ".fits")));
    }
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(
        starbench::test::image_of(sensor, {sensor.bias(0)}), directory / "bias.fits");
    CalibrationOutput output;
    output.directory = directory / "out";

    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, output, context),
                    ProcessCancelled);
    CHECK((!std::filesystem::exists(output.directory) ||
           starbench::test::directory_entries(output.directory).empty()));

    // Cancelled after two of eight frames, one frame at a time: those written are complete, no
    // temporary file is left.
    cancel = false;
    context.thread_limit = 1;
    context.progress = [&](double fraction) {
        if (fraction > 0.2) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::calibrate_frames(lights, options, output, context),
                    ProcessCancelled);
    const auto written = starbench::test::directory_entries(output.directory);
    CHECK(written.size() == 2);
    for (const std::string& name : written) {
        CAPTURE(name);
        CHECK(name.starts_with("light_"));
        CHECK(name.ends_with("_calibrated.fits"));
        CHECK(starbench::load_image(output.directory / name).width() == 200);
    }
}

TEST_CASE("The rules of a run that a check before it shares", "[calibration]") {
    // The time the dark is scaled by: DARKTIME, else the exposure of one frame; no file name.
    const auto time_of = [](std::initializer_list<std::pair<const char*, double>> keywords) {
        Image image(1, 1, 1);
        for (const auto& [name, value] : keywords) {
            starbench::test::set_keyword(image, name, value);
        }
        return starbench::dark_scaling_time(image.metadata());
    };
    CHECK(time_of({{"DARKTIME", 61.0}}) == 61.0);
    CHECK(time_of({{"DARKTIME", 61.0}, {"EXPTIME", 60.0}}) == 61.0);
    CHECK(time_of({{"EXPTIME", 60.0}}) == 60.0);
    CHECK(time_of({{"EXPOSURE", 30.0}}) == 30.0);
    CHECK(time_of({{"DIT", 10.0}, {"EXPTIME", 600.0}, {"TEXPTIME", 600.0}}) == 10.0);
    CHECK_FALSE(time_of({{"EXPTIME", 600.0}, {"TEXPTIME", 600.0}}).has_value());
    CHECK_FALSE(time_of({}).has_value());

    // The size after the overscan correction: a raw frame cut to the image rectangle, a frame of
    // its size taken as it is, and none for a frame the rectangles do not lie in.
    const auto overscan = starbench::parse_overscan("8,0,40,30; 0,0,8,30 > 8,0,40,30");
    REQUIRE(overscan.has_value());
    using Size = std::array<std::size_t, 2>;
    CHECK(starbench::overscan_corrected_size(*overscan, 48, 30) == Size{40, 30});
    CHECK(starbench::overscan_corrected_size(*overscan, 40, 30) == Size{40, 30});
    CHECK_FALSE(starbench::overscan_corrected_size(*overscan, 20, 30).has_value());
    // A camera raw file is never corrected already.
    CHECK_FALSE(starbench::overscan_corrected_size(*overscan, 40, 30, true).has_value());
    CHECK(starbench::overscan_corrected_size(*overscan, 48, 30, true) == Size{40, 30});
    // The CFA pattern of a frame cut out from an odd column moves by one column; a frame of the
    // image rectangle's size keeps its own.
    const auto rggb = starbench::parse_cfa_pattern("RGGB");
    REQUIRE(rggb.has_value());
    const auto odd = starbench::parse_overscan("1,0,40,30; 0,0,1,30 > 1,0,40,30");
    REQUIRE(odd.has_value());
    CHECK(starbench::overscan_corrected_pattern(*odd, 41, 30, *rggb).text() == "GRBG");
    CHECK(starbench::overscan_corrected_pattern(*odd, 40, 30, *rggb).text() == "RGGB");
    CHECK(starbench::overscan_corrected_pattern(*overscan, 48, 30, *rggb).text() == "RGGB");
}
