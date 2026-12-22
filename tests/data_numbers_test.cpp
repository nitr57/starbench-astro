// SPDX-License-Identifier: GPL-3.0-or-later

// Floating-point files in data numbers (starbench/data_numbers.h): opening scales them to 0 to 1
// with a fixed factor and says so, the header stays true, an image with a few samples above 1 is
// left alone, and the processes that assume 0 to 1 refuse an image kept as stored.

#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/data_numbers.h>
#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::DataNumberScaling;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ProcessError;
using starbench::test::identical;

namespace {

/// A linear sky of 0.03 with noise and a few stars, every channel alike; times scale.
Image sky(double scale, std::size_t channels = 1) {
    Image image(64, 48, channels);
    std::mt19937 generator(7);
    std::normal_distribution<double> noise(0.0, 0.002);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                double value = 0.03 + noise(generator);
                if (x % 16 == 8 && y % 12 == 6) {
                    value = 0.9;
                }
                image.at(x, y, c) = static_cast<float>(value * scale);
            }
        }
    }
    return image;
}

const starbench::Process& process(const char* identifier) {
    const starbench::Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

const HeaderKeyword* keyword(const Image& image, const std::string& name) {
    for (const HeaderKeyword& entry : image.metadata().keywords) {
        if (entry.name == name) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("the rule of data numbers counts the samples above 1", "[data_numbers]") {
    CHECK_FALSE(starbench::data_numbers_by_count(0, 0));
    CHECK_FALSE(starbench::data_numbers_by_count(10, 5));
    CHECK(starbench::data_numbers_by_count(10, 6));
    // Calibration's pedestals count in the same data numbers.
    CHECK(starbench::data_number_full_scale == starbench::pedestal_data_numbers);
}

TEST_CASE("a floating-point file in data numbers opens as 0 to 1 and saves truthfully",
          "[data_numbers]") {
    const auto directory = starbench::test::fresh_directory("data_numbers");
    Image counts = sky(65535.0);
    counts.metadata().keywords.push_back({"DATAMAX", std::int64_t{65535}, "largest value"});
    counts.metadata().keywords.push_back({"DATAMIN", 0.0, ""});
    counts.metadata().keywords.push_back({"PEDESTAL", std::int64_t{100}, "in data numbers"});
    const auto stored = directory / "counts.fits";
    starbench::save_image(counts, stored);

    // As stored.
    Image image = starbench::load_image(stored);
    REQUIRE(starbench::in_data_numbers(image.samples()));
    const Image as_stored = image;

    const DataNumberScaling scaling = starbench::scale_data_numbers(image);
    REQUIRE(scaling.scaled());
    CHECK(scaling.factor == 1.0 / 65535.0);
    CHECK(scaling.median == Catch::Approx(0.03 * 65535.0).epsilon(0.01));
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        CHECK(image.samples()[i] ==
              static_cast<float>(static_cast<double>(as_stored.samples()[i]) * scaling.factor));
    }
    const std::vector<starbench::ChannelStatistics> statistics = starbench::image_statistics(image);
    CHECK(statistics[0].median == Catch::Approx(0.03).epsilon(0.01));
    CHECK(statistics[0].maximum == Catch::Approx(0.9).epsilon(1e-6));
    // The notice names the file, the median and the factor.
    CHECK(starbench::data_number_notice("counts.fits", scaling) ==
          "counts.fits stored its samples as data numbers (median " +
              std::to_string(static_cast<long long>(std::llround(scaling.median))) +
              "); they were divided by 65535 to the range 0 to 1.");
    // The keywords that describe the samples follow them; a pedestal stays in data numbers, as
    // calibration reads it; a HISTORY keyword records the scaling.
    REQUIRE(keyword(image, "DATAMAX") != nullptr);
    CHECK(std::get<double>(keyword(image, "DATAMAX")->value) == Catch::Approx(1.0));
    CHECK(std::get<double>(keyword(image, "DATAMIN")->value) == 0.0);
    CHECK(std::get<std::int64_t>(keyword(image, "PEDESTAL")->value) == 100);
    REQUIRE(keyword(image, "HISTORY") != nullptr);
    CHECK_THAT(keyword(image, "HISTORY")->comment, ContainsSubstring("divided by 65535"));

    // Saved and opened again, it is 0 to 1 and says so; scaling it again does nothing.
    const auto saved = directory / "scaled.fits";
    starbench::save_image(image, saved);
    Image reopened = starbench::load_image(saved);
    CHECK(std::equal(reopened.samples().begin(), reopened.samples().end(), image.samples().begin(),
                     image.samples().end()));
    REQUIRE(keyword(reopened, "DATAMAX") != nullptr);
    CHECK(std::get<double>(keyword(reopened, "DATAMAX")->value) == Catch::Approx(1.0));
    const Image before = reopened;
    CHECK_FALSE(starbench::scale_data_numbers(reopened).scaled());
    CHECK(identical(reopened, before));
}

TEST_CASE("an image with a few samples above 1 is left as it is", "[data_numbers]") {
    // Bright stars of an image composed for a high dynamic range, up to 40.
    Image image = sky(1.0, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(8, 6, c) = 40.0F;
        image.at(24, 18, c) = 3.0F;
    }
    const Image before = image;
    CHECK_FALSE(starbench::in_data_numbers(image.samples()));
    CHECK_FALSE(starbench::scale_data_numbers(image).scaled());
    CHECK(identical(image, before));
    CHECK(image.metadata().keywords.empty());
    // The processes that assume 0 to 1 take it.
    for (const char* identifier :
         {"arcsinh_stretch", "curves", "generalised_hyperbolic_stretch", "midtone_stretch",
          "masked_stretch", "auto_stretch", "dynamic_range_compression", "star_stretch",
          "statistical_stretch", "balanced_stretch", "detail_preserving_stretch",
          "adaptive_histogram_equalisation"}) {
        INFO(identifier);
        Image copy = before;
        CHECK_NOTHROW(process(identifier).apply(copy, process(identifier).default_parameters()));
    }
}

TEST_CASE("the processes that assume 0 to 1 refuse an image kept in data numbers",
          "[data_numbers]") {
    const Image counts = sky(65535.0, 3);
    for (const char* identifier :
         {"arcsinh_stretch", "curves", "generalised_hyperbolic_stretch", "midtone_stretch",
          "masked_stretch", "auto_stretch", "dynamic_range_compression", "star_stretch",
          "statistical_stretch", "balanced_stretch", "detail_preserving_stretch",
          "adaptive_histogram_equalisation"}) {
        INFO(identifier);
        const starbench::Process& stretch = process(identifier);
        Image image = counts;
        std::string message;
        try {
            stretch.apply(image, stretch.default_parameters());
        } catch (const ProcessError& error) {
            message = error.what();
        }
        CHECK_THAT(message, ContainsSubstring(stretch.declaration().label + ": ") &&
                                ContainsSubstring("is at or above 1, the brightness of white: the "
                                                  "image is not scaled to the range 0 to 1") &&
                                ContainsSubstring("open the file again with data numbers scaled"));
        CHECK(identical(image, counts));
    }
    // A process that does not assume 0 to 1 takes it, so that it can be scaled.
    Image image = counts;
    starbench::ParameterSet divide = process("pixel_math").default_parameters();
    divide.set("expression", std::string("v / 65535"));
    CHECK_NOTHROW(process("pixel_math").apply(image, divide));
    CHECK_FALSE(starbench::in_data_numbers(image.samples()));
}

TEST_CASE("the display stretch shows an image in data numbers as scaled", "[data_numbers]") {
    Image scaled = sky(65535.0, 3);
    const Image counts = scaled;
    REQUIRE(starbench::scale_data_numbers(scaled).scaled());
    for (const bool linked : {true, false}) {
        INFO("linked " << linked);
        starbench::DisplayStretchSettings settings;
        settings.link_channels = linked;
        const auto of_counts =
            starbench::suggest_display_transfers(starbench::image_statistics(counts), settings);
        const auto of_scaled =
            starbench::suggest_display_transfers(starbench::image_statistics(scaled), settings);
        REQUIRE(of_counts.size() == 3);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(of_counts[c].white == 65535.0);
            CHECK(of_counts[c].black / 65535.0 == Catch::Approx(of_scaled[c].black).margin(1e-7));
            CHECK(of_counts[c].midtone == Catch::Approx(of_scaled[c].midtone).epsilon(1e-5));
        }
    }
}
