// SPDX-License-Identifier: GPL-3.0-or-later

#include <starbench/image.h>
#include <starbench/line_profile.h>
#include <starbench/process.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

using Catch::Approx;
using starbench::Image;
using starbench::line_profile;
using starbench::LineProfileOptions;
using starbench::ParameterError;
using starbench::ProfilePoint;

namespace {

/// An image whose sample at each pixel is f of the pixel's centre.
template <typename F> Image image_of(std::size_t width, std::size_t height, F f) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            image.at(x, y) =
                static_cast<float>(f(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5));
        }
    }
    return image;
}

/// A Gaussian ridge of width sigma along the line through (cx, cy) at angle degrees, with y
/// downwards.
struct Ridge {
    double cx = 100.0;
    double cy = 100.0;
    double angle = 30.0;
    double sigma = 4.0;

    [[nodiscard]] double dx() const { return std::cos(angle * std::numbers::pi / 180.0); }
    [[nodiscard]] double dy() const { return std::sin(angle * std::numbers::pi / 180.0); }
    [[nodiscard]] double operator()(double x, double y) const {
        // Distance from the line: the component across it.
        const double d = -(x - cx) * dy() + (y - cy) * dx();
        return std::exp(-d * d / (2.0 * sigma * sigma));
    }
};

} // namespace

TEST_CASE("a profile along a Gaussian ridge at an angle stays at its crest", "[line_profile]") {
    const Ridge ridge;
    const Image image = image_of(200, 200, ridge);
    const std::vector<ProfilePoint> path{
        {ridge.cx - 60.0 * ridge.dx(), ridge.cy - 60.0 * ridge.dy()},
        {ridge.cx + 60.0 * ridge.dx(), ridge.cy + 60.0 * ridge.dy()}};
    const auto profile = line_profile(image, path);
    CHECK(profile.length == Approx(120.0));
    CHECK(profile.spacing == 1.0);
    REQUIRE(profile.samples.size() == 121);
    for (const auto& sample : profile.samples) {
        CHECK(sample.count == 1);
        // Bilinear interpolation of a Gaussian of 4 pixels lowers the crest a little.
        CHECK(sample.values[0] > 0.97);
        CHECK(sample.values[0] <= 1.0 + 1e-6);
    }
    // Averaged over a width of 5 across the crest: the mean of the Gaussian at -2 to 2.
    LineProfileOptions wide;
    wide.width = 5.0;
    const auto averaged = line_profile(image, path, wide);
    CHECK(averaged.across == 5);
    double expected = 0.0;
    for (int k = -2; k <= 2; ++k) {
        expected += std::exp(-k * k / (2.0 * ridge.sigma * ridge.sigma)) / 5.0;
    }
    for (const auto& sample : averaged.samples) {
        CHECK(sample.count == 5);
        CHECK(sample.values[0] == Approx(expected).margin(0.025));
    }
}

TEST_CASE("a cross profile of the ridge is its Gaussian, centred", "[line_profile]") {
    const Ridge ridge;
    const Image image = image_of(200, 200, ridge);
    const std::vector<ProfilePoint> path{
        {ridge.cx - 50.0 * ridge.dx(), ridge.cy - 50.0 * ridge.dy()},
        {ridge.cx + 50.0 * ridge.dx(), ridge.cy + 50.0 * ridge.dy()}};
    const auto line = starbench::cross_line(path, 50.0, 40.0);
    CHECK(std::hypot(line[1].x - line[0].x, line[1].y - line[0].y) == Approx(40.0));
    // Centred on the path, at right angles to it.
    CHECK(0.5 * (line[0].x + line[1].x) == Approx(ridge.cx));
    CHECK(0.5 * (line[0].y + line[1].y) == Approx(ridge.cy));
    CHECK((line[1].x - line[0].x) * ridge.dx() + (line[1].y - line[0].y) * ridge.dy() ==
          Approx(0.0).margin(1e-9));
    LineProfileOptions options;
    options.spacing = 0.5;
    const auto profile = line_profile(image, line, options);
    REQUIRE(profile.samples.size() == 81);
    std::size_t peak = 0;
    for (std::size_t i = 0; i < profile.samples.size(); ++i) {
        const double t = profile.samples[i].distance - 20.0;
        CHECK(profile.samples[i].values[0] ==
              Approx(std::exp(-t * t / (2.0 * ridge.sigma * ridge.sigma))).margin(0.03));
        if (profile.samples[i].values[0] > profile.samples[peak].values[0]) {
            peak = i;
        }
    }
    CHECK(profile.samples[peak].distance == Approx(20.0).margin(0.5));
}

TEST_CASE("a profile reads sub-pixel positions exactly on a linear image", "[line_profile]") {
    // Bilinear interpolation between pixel centres is exact for a plane.
    const auto plane = [](double x, double y) { return 0.01 * x + 0.02 * y; };
    const Image image = image_of(64, 48, plane);
    const std::vector<ProfilePoint> path{{10.3, 20.7}, {30.8, 25.2}, {31.1, 40.05}};
    LineProfileOptions options;
    options.spacing = 0.37;
    const auto profile = line_profile(image, path, options);
    const double first = std::hypot(20.5, 4.5);
    const double second = std::hypot(0.3, 14.85);
    CHECK(profile.length == Approx(first + second));
    REQUIRE(profile.samples.size() ==
            static_cast<std::size_t>(std::floor((first + second) / 0.37)) + 1);
    for (const auto& sample : profile.samples) {
        CHECK(sample.values[0] == Approx(plane(sample.point.x, sample.point.y)).margin(1e-6));
    }
    // The point at a distance in the second segment lies on it.
    const auto& further = profile.samples[70];
    const double t = (further.distance - first) / second;
    CHECK(further.point.x == Approx(30.8 + t * 0.3));
    CHECK(further.point.y == Approx(25.2 + t * 14.85));
    // Across a width the plane averages to its value on the path.
    options.width = 3.0;
    const auto wide = line_profile(image, path, options);
    for (const auto& sample : wide.samples) {
        CHECK(sample.count == 3);
        CHECK(sample.values[0] == Approx(plane(sample.point.x, sample.point.y)).margin(1e-6));
    }
}

TEST_CASE("a profile past the image's edge counts no points there", "[line_profile]") {
    // The samples are the x of the pixel centres.
    const Image image = image_of(10, 10, [](double x, double /*y*/) { return x; });
    const std::vector<ProfilePoint> path{{-5.0, 5.5}, {15.0, 5.5}};
    LineProfileOptions options;
    options.spacing = 0.5;
    const auto profile = line_profile(image, path, options);
    REQUIRE(profile.samples.size() == 41);
    for (const auto& sample : profile.samples) {
        const double x = sample.point.x;
        if (x < 0.0 || x >= 10.0) {
            CHECK(sample.count == 0);
            CHECK(std::isnan(sample.values[0]));
        } else {
            CHECK(sample.count == 1);
            // Between the edge and the outer centres the outer pixel's value.
            CHECK(sample.values[0] == Approx(std::clamp(x, 0.5, 9.5)));
        }
    }
    // A width across the edge counts the points inside only.
    const std::vector<ProfilePoint> along_edge{{1.0, 0.25}, {8.0, 0.25}};
    options.width = 2.0;
    const auto edge = line_profile(image, along_edge, options);
    for (const auto& sample : edge.samples) {
        CHECK(sample.count == 1);
    }
}

TEST_CASE("a profile leaves out samples without a number and follows a selection",
          "[line_profile]") {
    Image image = image_of(20, 3, [](double x, double /*y*/) { return x; });
    image.at(10, 1) = std::numeric_limits<float>::quiet_NaN();
    const std::vector<ProfilePoint> path{{0.5, 1.5}, {19.5, 1.5}};
    const auto profile = line_profile(image, path);
    REQUIRE(profile.samples.size() == 20);
    CHECK(profile.samples[10].count == 0);
    CHECK(std::isnan(profile.samples[10].values[0]));
    CHECK(profile.samples[11].count == 1);

    // The left half chosen; inverted, the right half.
    Image weights(20, 3, 1);
    for (std::size_t y = 0; y < 3; ++y) {
        for (std::size_t x = 0; x < 10; ++x) {
            weights.at(x, y) = 1.0f;
        }
    }
    LineProfileOptions options;
    options.selection = &weights;
    const auto selected = line_profile(image, path, options);
    CHECK(selected.samples[3].count == 1);
    CHECK(selected.samples[15].count == 0);
    options.selection_inverted = true;
    const auto inverted = line_profile(image, path, options);
    CHECK(inverted.samples[3].count == 0);
    CHECK(inverted.samples[15].count == 1);
}

TEST_CASE("a long profile widens its spacing to the most samples", "[line_profile]") {
    const Image image(100, 100, 3);
    const std::vector<ProfilePoint> path{{0.5, 0.5}, {99.5, 99.5}};
    LineProfileOptions options;
    options.most_samples = 50;
    const auto profile = line_profile(image, path, options);
    REQUIRE(profile.samples.size() == 50);
    CHECK(profile.spacing == Approx(profile.length / 49.0));
    CHECK(profile.samples.back().distance == Approx(profile.length));
    CHECK(profile.samples.front().values.size() == 3);
}

TEST_CASE("a profile refuses what it cannot sample", "[line_profile]") {
    const Image image(10, 10, 1);
    const std::vector<ProfilePoint> one{{1.0, 1.0}};
    CHECK_THROWS_AS(line_profile(image, one), ParameterError);
    const std::vector<ProfilePoint> same{{1.0, 1.0}, {1.0, 1.0}};
    CHECK_THROWS_AS(line_profile(image, same), ParameterError);
    const std::vector<ProfilePoint> nan{{1.0, std::numeric_limits<double>::quiet_NaN()},
                                        {2.0, 2.0}};
    CHECK_THROWS_AS(line_profile(image, nan), ParameterError);
    const std::vector<ProfilePoint> path{{1.0, 1.0}, {5.0, 5.0}};
    LineProfileOptions options;
    options.width = 0.0;
    CHECK_THROWS_AS(line_profile(image, path, options), ParameterError);
    options = {};
    options.most_samples = 1;
    CHECK_THROWS_AS(line_profile(image, path, options), ParameterError);
    const Image wrong(5, 5, 1);
    options = {};
    options.selection = &wrong;
    CHECK_THROWS_AS(line_profile(image, path, options), ParameterError);
    CHECK_THROWS_AS(starbench::cross_line(path, 1.0, 0.0), ParameterError);
}

TEST_CASE("a cross line runs from the left of the path to its right", "[line_profile]") {
    const std::vector<ProfilePoint> path{{10.0, 10.0}, {20.0, 10.0}, {20.0, 30.0}};
    const auto first = starbench::cross_line(path, 5.0, 4.0);
    CHECK(first[0] == ProfilePoint{15.0, 8.0});
    CHECK(first[1] == ProfilePoint{15.0, 12.0});
    // Down the second segment, its left is to the right of the image.
    const auto second = starbench::cross_line(path, 20.0, 4.0);
    CHECK(second[0].x == Approx(22.0));
    CHECK(second[0].y == Approx(20.0));
    CHECK(second[1].x == Approx(18.0));
}
