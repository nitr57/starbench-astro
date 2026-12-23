// SPDX-License-Identifier: GPL-3.0-or-later

// The superbias (starbench/superbias.h) on synthetic master biases of known pattern: a level, a
// pattern of columns and one of rows, a smooth large-scale structure and hot pixels, with the
// noise of a master of few frames. The pattern is recovered within the noise a mean of a column
// (row) leaves, the noise of the model is far below that of the master, a frame calibrated with
// the superbias has less noise than one calibrated with the master it came from, the keywords say
// what the model is, the options are checked, and the result is the same for any number of
// threads.

#include "frame_test_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/superbias.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::SuperbiasOptions;
using starbench::SuperbiasTransform;

namespace {

constexpr std::size_t width = 320;
constexpr std::size_t height = 240;

// The fixed pattern of the sensor: a level, an offset per column and per row, and a broad glow
// with a slope from top to bottom. The frames are small, so the tests that keep the large scale
// remove 5 layers (scales up to 16 pixels) rather than the 7 of a sensor of thousands of pixels.
struct Pattern {
    std::vector<double> columns;
    std::vector<double> rows;
    double glow = 0.002;

    explicit Pattern(unsigned seed, double glow_level = 0.002)
        : columns(width), rows(height), glow(glow_level) {
        std::mt19937 random(seed);
        std::normal_distribution<double> gauss(0.0, 1.0);
        for (double& value : columns) {
            value = 4e-4 * gauss(random);
        }
        for (double& value : rows) {
            value = 1.5e-4 * gauss(random);
        }
    }
    [[nodiscard]] double large(std::size_t x, std::size_t y) const {
        const double dx = (static_cast<double>(x) - 160.0) / 150.0;
        const double dy = (static_cast<double>(y) - 120.0) / 110.0;
        return glow * (std::exp(-0.5 * (dx * dx + dy * dy)) +
                       0.25 * static_cast<double>(y) / static_cast<double>(height));
    }
    [[nodiscard]] double at(std::size_t x, std::size_t y, bool with_rows) const {
        return 0.02 + large(x, y) + columns[x] + (with_rows ? rows[y] : 0.0);
    }
};

// A frame of the bias: the pattern plus noise of the given standard deviation, and every 997th
// pixel hot.
Image bias_frame(const Pattern& pattern, bool with_rows, double noise, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> gauss(0.0, noise);
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            double value = pattern.at(x, y, with_rows) + gauss(random);
            if ((y * width + x) % 997 == 0) {
                value += 0.05;
            }
            image.at(x, y) = static_cast<float>(value);
        }
    }
    image.metadata().keywords.push_back({"IMAGETYP", std::string("Bias"), ""});
    return image;
}

// The root mean square of image - truth over the pixels that are not hot, and over those of the
// inner region at least margin pixels from every border.
struct Error {
    double all = 0.0;
    double inner = 0.0;
};

Error error_of(const Image& image, const Pattern& pattern, bool with_rows, std::size_t margin) {
    double sum = 0.0;
    double inner_sum = 0.0;
    std::size_t count = 0;
    std::size_t inner_count = 0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if ((y * width + x) % 997 == 0) {
                continue;
            }
            const double d = static_cast<double>(image.at(x, y)) - pattern.at(x, y, with_rows);
            sum += d * d;
            ++count;
            if (x >= margin && y >= margin && x + margin < width && y + margin < height) {
                inner_sum += d * d;
                ++inner_count;
            }
        }
    }
    return {std::sqrt(sum / static_cast<double>(count)),
            std::sqrt(inner_sum / static_cast<double>(inner_count))};
}

const starbench::HeaderKeyword* keyword(const Image& image, const std::string& name) {
    for (const auto& entry : image.metadata().keywords) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

bool has_history(const Image& image, const std::string& text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& entry) {
                           return entry.name == "HISTORY" &&
                                  entry.comment.find(text) != std::string::npos;
                       });
}

// The noise of a master of n frames of a single frame's noise.
constexpr double frame_noise = 0.004;

} // namespace

TEST_CASE("A superbias recovers the column pattern within the noise of a column mean",
          "[superbias]") {
    const Pattern pattern(1);
    // A master of 16 frames.
    const double master_noise = frame_noise / 4.0;
    Image master = bias_frame(pattern, false, master_noise, 2);
    master.metadata().keywords.push_back({"NOISE00", 0.001, "noise"});
    for (const SuperbiasTransform transform :
         {SuperbiasTransform::median, SuperbiasTransform::starlet}) {
        SuperbiasOptions options;
        options.transform = transform;
        options.layers = 5;
        const auto made = starbench::make_superbias(master, options, "master_bias.fits");
        const Error error = error_of(made.image, pattern, false, 32);
        // The mean of a column of 240 samples trimmed by 20 % at each end has about 1.06 times
        // the noise of the plain mean, master_noise / sqrt(240) = 6.5e-5; the large scale adds a
        // little, most at the borders where its median sees one side only.
        const double column_mean_noise = master_noise / std::sqrt(static_cast<double>(height));
        INFO("transform " << std::string(starbench::superbias_transform_identifier(transform))
                          << ": error " << error.all << ", inner " << error.inner);
        CHECK(error.inner < 1.6 * column_mean_noise);
        CHECK(error.all < 2.5 * column_mean_noise);
        // Far below the noise of the master it came from.
        CHECK(error.all < 0.15 * master_noise);
        // The report: the noise left out is the master's.
        REQUIRE(made.report.residual_noise.size() == 1);
        CHECK(std::abs(made.report.residual_noise[0] - master_noise) < 0.1 * master_noise);
        CHECK(std::abs(made.report.column_spread[0] - 4e-4) < 0.15 * 4e-4);
        CHECK(made.report.row_spread[0] == 0.0);
        // The keywords say what it is and where it came from; the master's noise is gone.
        const auto* model = keyword(made.image, "BIASMODL");
        REQUIRE(model != nullptr);
        CHECK(std::get<std::string>(model->value) == "superbias");
        const auto* source = keyword(made.image, "BIASSRC");
        REQUIRE(source != nullptr);
        CHECK(std::get<std::string>(source->value) == "master_bias.fits");
        CHECK(keyword(made.image, "NOISE00") == nullptr);
        CHECK(keyword(made.image, "IMAGETYP") != nullptr);
        CHECK(has_history(made.image, "Starbench superbias:"));
        CHECK(has_history(made.image, "means of the columns, trimmed by 20 % at each end"));
        CHECK(has_history(made.image, "5 layers removed"));
    }
}

TEST_CASE("A superbias of columns and rows recovers both patterns", "[superbias]") {
    const Pattern pattern(3);
    const double master_noise = frame_noise / 4.0;
    const Image master = bias_frame(pattern, true, master_noise, 4);
    SuperbiasOptions options;
    options.rows = true;
    options.layers = 5;
    const auto both = starbench::make_superbias(master, options);
    const Error error = error_of(both.image, pattern, true, 32);
    // Each pixel has the noise of a column mean and of a row mean (320 samples).
    const double expected = master_noise * std::sqrt(1.0 / static_cast<double>(height) +
                                                     1.0 / static_cast<double>(width));
    INFO("error " << error.all << ", inner " << error.inner << ", expected " << expected);
    CHECK(error.inner < 1.6 * expected);
    CHECK(error.all < 2.5 * expected);
    CHECK(std::abs(both.report.row_spread[0] - 1.5e-4) < 0.2 * 1.5e-4);
    CHECK(has_history(both.image, "means of the columns, then of the rows"));
    // Columns alone leave the rows out: the error is the row pattern.
    options.rows = false;
    const auto columns = starbench::make_superbias(master, options);
    CHECK(error_of(columns.image, pattern, true, 32).inner > 0.8 * 1.5e-4);
    // Rows alone leave the columns out.
    options.rows = true;
    options.columns = false;
    const auto rows = starbench::make_superbias(master, options);
    CHECK(error_of(rows.image, pattern, true, 32).inner > 0.8 * 4e-4);
    CHECK(rows.report.column_spread[0] == 0.0);
}

TEST_CASE("Without the large scale a superbias is the line pattern alone", "[superbias]") {
    const Pattern pattern(5);
    const Image master = bias_frame(pattern, false, frame_noise / 4.0, 6);
    SuperbiasOptions options;
    options.exclude_large_scale = false;
    const auto made = starbench::make_superbias(master, options);
    // Every row of the model is the same.
    for (std::size_t y = 1; y < height; ++y) {
        for (std::size_t x = 0; x < width; x += 37) {
            CHECK(made.image.at(x, y) == made.image.at(x, 0));
        }
    }
    CHECK(has_history(made.image, "large scale not separated"));
    // The glow varies along the columns, so the model misses it there.
    CHECK(error_of(made.image, pattern, false, 32).inner > 1e-4);
}

TEST_CASE("A superbias warns of columns and rows without any value", "[superbias]") {
    const Pattern pattern(7);
    Image master = bias_frame(pattern, true, frame_noise / 4.0, 8);
    SuperbiasOptions options;
    options.layers = 3;
    options.rows = true;
    CHECK(starbench::make_superbias(master, options).report.warnings.empty());
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    // Two columns and a row without a value, and a column with one left.
    for (std::size_t y = 0; y < height; ++y) {
        master.at(10, y) = nan;
        master.at(200, y) = std::numeric_limits<float>::infinity();
        if (y != 50) {
            master.at(100, y) = nan;
        }
    }
    for (std::size_t x = 0; x < width; ++x) {
        master.at(x, 77) = nan;
    }
    const auto both = starbench::make_superbias(master, options);
    CHECK(both.report.warnings ==
          std::vector<std::string>{
              "the master bias has no value in 2 columns and 1 row; the superbias has none there "
              "either, and neither has a frame it is subtracted from"});
    CHECK(std::isnan(both.image.at(10, 0)));
    CHECK(std::isnan(both.image.at(200, 0)));
    CHECK(std::isfinite(both.image.at(100, 0)));
    CHECK(std::isnan(both.image.at(0, 77)));
    // Columns alone: the model has values in the row.
    options.rows = false;
    const auto columns = starbench::make_superbias(master, options);
    CHECK(columns.report.warnings ==
          std::vector<std::string>{
              "the master bias has no value in 2 columns; the superbias has none there either, "
              "and neither has a frame it is subtracted from"});
    CHECK(std::isfinite(columns.image.at(0, 77)));
    // Rows without a value over more than the large scale reaches stay without one.
    Image band = bias_frame(pattern, true, frame_noise / 4.0, 8);
    for (std::size_t y = 100; y < 140; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            band.at(x, y) = nan;
        }
    }
    const auto wide = starbench::make_superbias(band, options);
    CHECK(std::isnan(wide.image.at(0, 120)));
    REQUIRE(wide.report.warnings.size() == 1);
    CHECK_THAT(wide.report.warnings.front(), ContainsSubstring(" rows; the superbias has none"));
    // The channel is named where there are several.
    Image colour(width, height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(master.plane(0).begin(), master.plane(0).end(), colour.plane(c).begin());
        if (c != 1) {
            std::fill(colour.plane(c).begin(), colour.plane(c).end(), 0.02F);
        }
    }
    const auto channels = starbench::make_superbias(colour, options);
    REQUIRE(channels.report.warnings.size() == 1);
    CHECK_THAT(channels.report.warnings.front(),
               ContainsSubstring("no value in 2 columns of channel 2; the superbias"));
}

TEST_CASE("The noise of a superbias falls with the number of frames of its master", "[superbias]") {
    // Without a glow, with the default 7 layers.
    const Pattern pattern(7, 0.0);
    std::vector<double> master_errors;
    std::vector<double> model_errors;
    for (const double frames : {4.0, 16.0, 64.0}) {
        const double master_noise = frame_noise / std::sqrt(frames);
        const Image master = bias_frame(pattern, false, master_noise, 8);
        const auto made = starbench::make_superbias(master);
        master_errors.push_back(error_of(master, pattern, false, 16).inner);
        model_errors.push_back(error_of(made.image, pattern, false, 16).inner);
        // The model's error is about that of a column mean of the master: the master's noise
        // over the root of the rows, with a margin for the trimming and the large scale.
        const double column_mean_noise = master_noise / std::sqrt(static_cast<double>(height));
        INFO(frames << " frames: master " << master_errors.back() << ", model "
                    << model_errors.back());
        CHECK(model_errors.back() > 0.8 * column_mean_noise);
        CHECK(model_errors.back() < 1.6 * column_mean_noise);
    }
    // Four times the frames halve the noise of both.
    for (std::size_t i = 1; i < model_errors.size(); ++i) {
        CHECK(std::abs(model_errors[i] / model_errors[i - 1] - 0.5) < 0.12);
        CHECK(std::abs(master_errors[i] / master_errors[i - 1] - 0.5) < 0.05);
    }
}

TEST_CASE("A frame calibrated with the superbias has less noise than with its master",
          "[superbias][calibration]") {
    const auto directory = starbench::test::fresh_directory("superbias_calibration");
    const Pattern pattern(9);
    // A master of 4 bias frames, and a light of the same sensor: bias plus a flat sky.
    const double master_noise = frame_noise / 2.0;
    const auto master = starbench::test::save_frame(bias_frame(pattern, false, master_noise, 10),
                                                    directory / "master_bias.fits");
    const auto superbias = directory / "master_bias_superbias.fits";
    CHECK(starbench::superbias_path(master) == superbias);
    const auto report = starbench::write_superbias(master, superbias);
    CHECK(report.residual_noise.size() == 1);
    Image light = bias_frame(pattern, false, frame_noise, 11);
    for (float& sample : light.samples()) {
        sample += 0.1F;
    }
    const auto light_path = starbench::test::save_frame(light, directory / "light.fits");
    // The noise of the result against the true sky, without the hot pixels.
    const auto noise_with = [&](const std::filesystem::path& bias) {
        starbench::CalibrationOptions options;
        options.master_bias = bias;
        Image result = starbench::load_image(light_path);
        const starbench::CalibrationMasters masters(options);
        const auto done = masters.calibrate(result, "light");
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < result.samples().size(); ++i) {
            if (i % 997 == 0) {
                continue;
            }
            const double d = static_cast<double>(result.samples()[i]) - 0.1;
            sum += d * d;
            ++count;
        }
        CHECK(done.noise.size() == 1);
        return std::sqrt(sum / static_cast<double>(count));
    };
    const double with_master = noise_with(master);
    const double with_superbias = noise_with(superbias);
    // With the master the noise is sqrt(1 + 1/4) times the light's; with the superbias it is the
    // light's own.
    INFO("master " << with_master << ", superbias " << with_superbias);
    CHECK(with_superbias < with_master);
    CHECK(std::abs(with_master / (frame_noise * std::sqrt(1.25)) - 1.0) < 0.05);
    CHECK(std::abs(with_superbias / frame_noise - 1.0) < 0.05);
    // The file: not over the master, not over an existing file without leave, 32-bit float.
    CHECK_THROWS_AS(starbench::write_superbias(master, master), starbench::ProcessError);
    CHECK_THROWS_WITH(starbench::write_superbias(master, superbias),
                      ContainsSubstring("exists already"));
    CHECK_NOTHROW(starbench::write_superbias(master, superbias, {}, true));
    CHECK_THROWS_AS(starbench::write_superbias(master, directory / "model.tif"),
                    starbench::ProcessError);
    CHECK(starbench::inspect_image(superbias).sample_format == starbench::SampleFormat::float32);
    CHECK(starbench::superbias_path(directory / "bias.xisf") == directory / "bias_superbias.xisf");
    // A file that appears while the model is made, after the existence check, stays without
    // overwriting and is replaced with it.
    for (const bool overwrite : {false, true}) {
        INFO("overwrite " << overwrite);
        const auto late = directory / (overwrite ? "late_replaced.fits" : "late_kept.fits");
        starbench::ExecutionContext context;
        bool written = false;
        context.progress = [&](double /*fraction*/) {
            if (!written) {
                written = true;
                starbench::test::write_file(late, "another program's");
            }
        };
        if (overwrite) {
            starbench::write_superbias(master, late, {}, true, context);
            CHECK(starbench::load_image(late).width() == starbench::inspect_image(master).width);
        } else {
            CHECK_THROWS_WITH(starbench::write_superbias(master, late, {}, false, context),
                              ContainsSubstring("exists already"));
            CHECK(starbench::test::read_file(late) == "another program's");
        }
        CHECK(written);
    }
}

TEST_CASE("A superbias does not depend on the threads", "[superbias]") {
    const Pattern pattern(12);
    Image master = bias_frame(pattern, true, frame_noise / 3.0, 13);
    master.at(5, 5) = std::numeric_limits<float>::quiet_NaN();
    for (const SuperbiasTransform transform :
         {SuperbiasTransform::median, SuperbiasTransform::starlet}) {
        SuperbiasOptions options;
        options.transform = transform;
        options.rows = true;
        options.layers = 5;
        ExecutionContext one;
        one.thread_limit = 1;
        const auto reference = starbench::make_superbias(master, options, "bias", one);
        for (const unsigned threads : {0U, 3U, 8U}) {
            ExecutionContext context;
            context.thread_limit = threads;
            const auto made = starbench::make_superbias(master, options, "bias", context);
            CHECK(starbench::test::identical(made.image, reference.image));
            CHECK(made.image.metadata() == reference.image.metadata());
            CHECK(made.report.residual_noise == reference.report.residual_noise);
        }
        // A NaN of the master gets a value of the model.
        CHECK(std::isfinite(reference.image.at(5, 5)));
    }
}

TEST_CASE("A superbias leaves out the noise keywords of its master", "[superbias]") {
    Image master = bias_frame(Pattern(16), false, 0.001, 17);
    // As Integration writes them: the propagated and the measured noise.
    for (const char* name : {"NOISE00", "NOISE01", "MNOISE00", "MNOISE01"}) {
        master.metadata().keywords.push_back({name, 0.001, "noise"});
    }
    const Image model = starbench::make_superbias(master, {}).image;
    for (const char* name : {"NOISE00", "NOISE01", "MNOISE00", "MNOISE01"}) {
        CAPTURE(name);
        CHECK(keyword(model, name) == nullptr);
    }
    CHECK(keyword(model, "IMAGETYP") != nullptr);
}

TEST_CASE("The options of a superbias are checked", "[superbias]") {
    const Image master = bias_frame(Pattern(14), false, 0.001, 15);
    SuperbiasOptions options;
    options.columns = false;
    CHECK_THROWS_AS(starbench::make_superbias(master, options), starbench::ParameterError);
    options = {};
    options.layers = 0;
    CHECK_THROWS_AS(starbench::make_superbias(master, options), starbench::ParameterError);
    options.layers = 11;
    CHECK_THROWS_AS(starbench::make_superbias(master, options), starbench::ParameterError);
    options = {};
    options.trim = 0.45;
    CHECK_THROWS_AS(starbench::make_superbias(master, options), starbench::ParameterError);
    CHECK_THROWS_AS(starbench::make_superbias(Image(), {}), starbench::ProcessError);
    CHECK(starbench::superbias_transform_from_identifier("median") == SuperbiasTransform::median);
    CHECK(starbench::superbias_transform_from_identifier("starlet") == SuperbiasTransform::starlet);
    CHECK_FALSE(starbench::superbias_transform_from_identifier("mean"));
    // Cancelled before the end.
    ExecutionContext cancelled;
    std::atomic<bool> flag{true};
    cancelled.cancel = &flag;
    CHECK_THROWS_AS(starbench::make_superbias(master, {}, {}, cancelled),
                    starbench::ProcessCancelled);
}
