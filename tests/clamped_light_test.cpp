// SPDX-License-Identifier: GPL-3.0-or-later

// The compensated clamp (sampling/clamped_light.h, starbench/layer_transform.h "Ringing"): the
// light the clamp against ringing changes is given back to the pixels near by, so that
// resampling keeps the light of undersampled stars under shifts, rotations and scales, of a hot
// pixel, and the ratios of colour channels; the rules of the second pass; the same result with
// any number of threads; whole-pixel moves still copies; and the warning about undersampled
// stars. With Lanczos-3 the plain clamp added about 9 % to a Gaussian star of 1 pixel (FWHM) and
// 42 % to a hot pixel, both on average over the shifts within a pixel, which these tests would
// catch. The light is compared with the unclamped kernel's for the same map, computed here from
// the kernel's taps; the ringing limit's range at reductions, holes, the largest float, the
// coverage of a layer, the reach under a distortion, masks and the warning through register_frames
// are checked as a review of the compensated clamp asked.

#include "frame_test_support.h"
#include "star_field_support.h"
#include "test_support.h"

#include "frames/drizzle_geometry.h"
#include "sampling/clamped_light.h"
#include "sampling/interpolation.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer_transform.h>
#include <starbench/process.h>
#include <starbench/registration.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Document;
using starbench::ExecutionContext;
using starbench::FrameTransform;
using starbench::Image;
using starbench::Interpolation;
using starbench::LayerTransform;
using starbench::ResamplingOptions;
using starbench::test::identical;

namespace {

constexpr std::size_t side = 256;
constexpr double star_light = 100.0;

struct Star {
    double x = 0.0;
    double y = 0.0;
};

/// Stars on a grid 32 pixels apart, each placed at a random fraction of a pixel.
std::vector<Star> star_grid(std::size_t width, std::size_t height, unsigned seed) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> fraction(0.0, 1.0);
    std::vector<Star> stars;
    for (std::size_t y = 32; y + 24 <= height; y += 32) {
        for (std::size_t x = 32; x + 24 <= width; x += 32) {
            stars.push_back({static_cast<double>(x) + fraction(random),
                             static_cast<double>(y) + fraction(random)});
        }
    }
    return stars;
}

/// The light of a Gaussian star of the FWHM at x within the pixel from i to i + 1.
double share(double x, double fwhm, std::size_t i) {
    const double scale = fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2)) * std::numbers::sqrt2;
    return 0.5 * (std::erf((static_cast<double>(i) + 1.0 - x) / scale) -
                  std::erf((static_cast<double>(i) - x) / scale));
}

/// Adds Gaussian stars of star_light each, integrated over the pixels, to a channel.
void add_stars(Image& image, std::size_t channel, const std::vector<Star>& stars, double fwhm) {
    for (const Star& star : stars) {
        const auto x0 = static_cast<std::size_t>(star.x) - 10;
        const auto y0 = static_cast<std::size_t>(star.y) - 10;
        for (std::size_t j = y0; j <= y0 + 20; ++j) {
            const double row = share(star.y, fwhm, j);
            for (std::size_t i = x0; i <= x0 + 20; ++i) {
                image.at(i, j, channel) +=
                    static_cast<float>(star_light * row * share(star.x, fwhm, i));
            }
        }
    }
}

/// The sum of the finite samples of a channel within the radius of (x, y).
double light_near(const Image& image, std::size_t channel, double x, double y, double radius) {
    double sum = 0.0;
    for (std::size_t j = 0; j < image.height(); ++j) {
        for (std::size_t i = 0; i < image.width(); ++i) {
            const double dx = static_cast<double>(i) + 0.5 - x;
            const double dy = static_cast<double>(j) + 0.5 - y;
            const float value = image.at(i, j, channel);
            if (dx * dx + dy * dy <= radius * radius && std::isfinite(value)) {
                sum += static_cast<double>(value);
            }
        }
    }
    return sum;
}

double finite_sum(const Image& image, std::size_t channel) {
    double sum = 0.0;
    for (const float value : image.plane(channel)) {
        if (std::isfinite(value)) {
            sum += static_cast<double>(value);
        }
    }
    return sum;
}

/// Where the point (x, y) of the frame lies in the result of a map from the result to the frame
/// with the affine matrix m.
std::array<double, 2> in_result(const std::array<double, 9>& m, double x, double y) {
    const double det = m[0] * m[4] - m[1] * m[3];
    const double u = x - m[2];
    const double v = y - m[5];
    return {(m[4] * u - m[1] * v) / det, (m[0] * v - m[3] * u) / det};
}

FrameTransform transform_of(const std::array<double, 9>& matrix) {
    FrameTransform transform;
    transform.matrix = matrix;
    return transform;
}

struct Case {
    const char* name;
    std::array<double, 9> matrix;
};

std::vector<Case> transforms() {
    using starbench::test::similarity_matrix;
    return {{"shift", similarity_matrix(side, side, 0.0, 1.0, 0.37, 0.61)},
            {"half-pixel shift", similarity_matrix(side, side, 0.0, 1.0, 0.5, 0.5)},
            {"rotation", similarity_matrix(side, side, 10.0, 1.0, 0.3, -0.2)},
            {"rotation by 45 degrees", similarity_matrix(side, side, 45.0, 1.0, 0.0, 0.0)},
            {"larger", similarity_matrix(side, side, 0.0, 1.0 / 1.03, 0.21, 0.4)},
            {"smaller", similarity_matrix(side, side, 0.0, 1.0 / 0.97, -0.33, 0.12)},
            {"twice as large", similarity_matrix(side, side, 3.0, 0.5, 0.1, 0.2)}};
}

/// A displacement added to the matrix's map, as a distortion adds it; none by default.
using Displacement = std::function<std::array<double, 2>(double, double)>;

/// The sum over a channel of the unclamped kernel's result for the map p -> m p (+ d(p)) onto a
/// result of width x height pixels, computed here from the kernel's taps as resample_frame's
/// first pass takes them (the kernel widened by the matrix), without any clamp: what the
/// compensated clamp keeps.
double unclamped_sum(const Image& frame, std::size_t channel, const std::array<double, 9>& m,
                     std::size_t width, std::size_t height, Interpolation interpolation,
                     const Displacement& displacement = {}) {
    const double widen_x = std::max(1.0, std::hypot(m[0], m[1]));
    const double widen_y = std::max(1.0, std::hypot(m[3], m[4]));
    const float* plane = frame.plane(channel).data();
    starbench::detail::Taps columns;
    starbench::detail::Taps rows;
    double sum = 0.0;
    for (std::size_t j = 0; j < height; ++j) {
        for (std::size_t i = 0; i < width; ++i) {
            const double px = static_cast<double>(i) + 0.5;
            const double py = static_cast<double>(j) + 0.5;
            double qx = m[0] * px + m[1] * py + m[2];
            double qy = m[3] * px + m[4] * py + m[5];
            if (displacement) {
                const auto d = displacement(px, py);
                qx += d[0];
                qy += d[1];
            }
            if (!(qx >= 0.0 && qx < static_cast<double>(frame.width()) && qy >= 0.0 &&
                  qy < static_cast<double>(frame.height()))) {
                continue;
            }
            starbench::detail::axis_taps(interpolation, qx, widen_x, frame.width(), columns);
            starbench::detail::axis_taps(interpolation, qy, widen_y, frame.height(), rows);
            const double value = starbench::detail::interpolate_known<false>(
                plane, frame.width(), columns, rows, static_cast<std::size_t>(qx),
                static_cast<std::size_t>(qy));
            if (std::isfinite(value)) {
                sum += value;
            }
        }
    }
    return sum;
}

/// A frame of noise about a sky of 0.1, stars of the FWHM 32 pixels apart and a hot pixel.
Image noisy_stars(std::size_t width, std::size_t height, double fwhm, unsigned seed) {
    Image frame(width, height, 1);
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.1F, 0.01F);
    for (float& value : frame.plane(0)) {
        value = noise(random);
    }
    add_stars(frame, 0, star_grid(width, height, seed), fwhm);
    frame.at(width / 3, height / 2, 0) += 5.0F;
    return frame;
}

/// The mean of the finite samples of a channel at least margin pixels from the edges.
double interior_mean(const Image& image, std::size_t channel, std::size_t margin) {
    double sum = 0.0;
    std::size_t count = 0;
    for (std::size_t j = margin; j + margin < image.height(); ++j) {
        for (std::size_t i = margin; i + margin < image.width(); ++i) {
            const float value = image.at(i, j, channel);
            if (std::isfinite(value)) {
                sum += static_cast<double>(value);
                ++count;
            }
        }
    }
    return sum / static_cast<double>(count);
}

/// Columns 0, 1, 1, 0 repeated along x, in every row.
Image periodic_columns(std::size_t width, std::size_t height) {
    Image frame(width, height, 1);
    for (std::size_t j = 0; j < height; ++j) {
        for (std::size_t i = 0; i < width; ++i) {
            frame.at(i, j, 0) = i % 4 == 1 || i % 4 == 2 ? 1.0F : 0.0F;
        }
    }
    return frame;
}

} // namespace

TEST_CASE("resample_frame keeps the light of undersampled stars under shifts, turns and scales",
          "[registration][clamped_light]") {
    const std::vector<Star> stars = star_grid(side, side, 5);
    for (const double fwhm : {1.0, 1.2, 1.6}) {
        Image frame(side, side, 1);
        add_stars(frame, 0, stars, fwhm);
        for (const Interpolation interpolation :
             {Interpolation::lanczos3, Interpolation::bicubic}) {
            for (const double limit : {1.0, 0.3}) {
                for (const Case& c : transforms()) {
                    INFO("FWHM " << fwhm << ", "
                                 << starbench::interpolation_identifier(interpolation)
                                 << ", ringing limit " << limit << ", " << c.name);
                    const Image result =
                        starbench::resample_frame(frame, transform_of(c.matrix), side, side,
                                                  ResamplingOptions{interpolation, limit});
                    // Values are surface brightness: a star's light grows with the area of
                    // its image in the result.
                    const double area =
                        1.0 / std::abs(c.matrix[0] * c.matrix[4] - c.matrix[1] * c.matrix[3]);
                    const double radius = 9.0 * std::sqrt(area);
                    // A shift keeps the light of the unclamped kernel exactly; a turn or a scale
                    // aliases undersampled stars, the clamp or not: Lanczos-3 by up to 0.6 % per
                    // star, bicubic by up to 2 % at 45 degrees.
                    const bool shift = c.matrix[0] == 1.0 && c.matrix[1] == 0.0;
                    double sum = 0.0;
                    std::size_t counted = 0;
                    double worst = 0.0;
                    for (const Star& star : stars) {
                        const auto [x, y] = in_result(c.matrix, star.x, star.y);
                        if (x < radius + 2 || y < radius + 2 || x > side - radius - 2 ||
                            y > side - radius - 2) {
                            continue;
                        }
                        const double kept =
                            light_near(result, 0, x, y, radius) / (area * star_light);
                        sum += kept;
                        ++counted;
                        worst = std::max(worst, std::abs(kept - 1.0));
                    }
                    REQUIRE(counted >= 9);
                    CHECK(sum / static_cast<double>(counted) == Catch::Approx(1.0).epsilon(2e-3));
                    CHECK(worst < (shift ? 2e-4 : 2.5e-2));
                    // Nothing below the sky: no ring.
                    for (const float value : result.plane(0)) {
                        REQUIRE((std::isnan(value) || value >= -1e-6F));
                    }
                }
            }
        }
    }
}

TEST_CASE("resample_frame keeps the light of a hot pixel without a dark ring",
          "[registration][clamped_light]") {
    Image frame(64, 64, 1);
    frame.at(32, 32, 0) = 1.0F;
    using starbench::test::similarity_matrix;
    // A shift keeps the light exactly; a turn as much as the unclamped kernel does (0.06 % less
    // for Lanczos-3 at 30 degrees, 1.3 % less for bicubic); the plain clamp kept 64 and 26 %
    // more under this shift, 43 and 16 % with the turn.
    for (const double degrees : {0.0, 30.0}) {
        const auto matrix = similarity_matrix(64, 64, degrees, 1.0, 0.37, 0.61);
        for (const Interpolation interpolation :
             {Interpolation::lanczos3, Interpolation::bicubic}) {
            const Image result = starbench::resample_frame(frame, transform_of(matrix), 64, 64,
                                                           ResamplingOptions{interpolation, 0.3});
            CHECK(finite_sum(result, 0) ==
                  Catch::Approx(1.0).epsilon(degrees == 0.0 ? 1e-5 : 1.5e-2));
            for (const float value : result.plane(0)) {
                REQUIRE((std::isnan(value) || (value >= 0.0F && value <= 1.0F)));
            }
        }
    }
}

TEST_CASE("resample_frame keeps the ratios of colour channels of undersampled stars",
          "[registration][clamped_light]") {
    // Equal light in each channel, the stars sharper in red than in blue, as the seeing makes
    // them; the plain clamp raised red against green by 5 % per star on average.
    const std::vector<Star> stars = star_grid(side, side, 7);
    Image frame(side, side, 3);
    const std::array<double, 3> fwhm{1.2, 1.5, 1.9};
    for (std::size_t c = 0; c < 3; ++c) {
        add_stars(frame, c, stars, fwhm[c]);
    }
    const auto matrix = starbench::test::similarity_matrix(side, side, 0.0, 1.0, 0.37, 0.61);
    const Image result =
        starbench::resample_frame(frame, transform_of(matrix), side, side, ResamplingOptions{});
    for (const Star& star : stars) {
        const auto [x, y] = in_result(matrix, star.x, star.y);
        const double green = light_near(result, 1, x, y, 9.0);
        CHECK(light_near(result, 0, x, y, 9.0) / green == Catch::Approx(1.0).epsilon(2e-4));
        CHECK(light_near(result, 2, x, y, 9.0) / green == Catch::Approx(1.0).epsilon(2e-4));
    }
    // A turn: the whole frame's channels stay equal.
    const auto turned = starbench::test::similarity_matrix(side, side, 12.0, 1.0, 0.2, 0.1);
    const Image result_turned =
        starbench::resample_frame(frame, transform_of(turned), side, side, ResamplingOptions{});
    const double green = finite_sum(result_turned, 1);
    CHECK(finite_sum(result_turned, 0) / green == Catch::Approx(1.0).epsilon(2e-3));
    CHECK(finite_sum(result_turned, 2) / green == Catch::Approx(1.0).epsilon(2e-3));
}

TEST_CASE("the light is given back the same with any number of threads",
          "[registration][clamped_light]") {
    // Stars, noise, hot pixels and NaN samples, so that the clamp acts often.
    const std::vector<Star> stars = star_grid(300, 200, 11);
    Image frame(300, 200, 3);
    std::mt19937 random(3);
    std::normal_distribution<float> noise(0.1F, 0.01F);
    for (std::size_t c = 0; c < 3; ++c) {
        for (float& value : frame.plane(c)) {
            value = noise(random);
        }
        add_stars(frame, c, stars, 1.1 + 0.2 * static_cast<double>(c));
        frame.at(100 + c, 50, c) = 5.0F;
        frame.at(40, 120 + c, c) = std::numeric_limits<float>::quiet_NaN();
    }
    const auto matrix = starbench::test::similarity_matrix(300, 200, 7.0, 0.98, 1.3, -0.4);
    std::vector<Image> results;
    for (const unsigned threads : {1U, 2U, 3U, 0U}) {
        ExecutionContext context;
        context.thread_limit = threads;
        results.push_back(starbench::resample_frame(frame, transform_of(matrix), 300, 200,
                                                    ResamplingOptions{}, context));
    }
    for (std::size_t k = 1; k < results.size(); ++k) {
        CHECK(identical(results[0], results[k]));
    }

    // The second pass alone, on a result with many notes, by threads.
    std::vector<Image> given;
    for (const unsigned threads : {1U, 3U, 0U}) {
        Image planes = results[0];
        starbench::detail::ClampedLight light(300, 200, 3);
        std::mt19937 notes(9);
        std::uniform_real_distribution<double> amount(-0.05, 0.05);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t j = 0; j < 200; ++j) {
                for (std::size_t i = 0; i < 300; i += 3) {
                    const double value = static_cast<double>(planes.at(i, j, c));
                    light.note(c, j, i, value + amount(notes), value, 0.09);
                }
            }
        }
        ExecutionContext context;
        context.thread_limit = threads;
        std::array<float*, 3> pointers{planes.plane(0).data(), planes.plane(1).data(),
                                       planes.plane(2).data()};
        light.give_back(pointers, {3, 3}, context);
        given.push_back(std::move(planes));
    }
    CHECK(identical(given[0], given[1]));
    CHECK(identical(given[0], given[2]));
}

TEST_CASE("the second pass gives back by the heights above the clamp's lower bound",
          "[clamped_light]") {
    using starbench::detail::ClampedLight;
    const auto give = [](std::vector<float> values, double raw, std::size_t at, double lower) {
        ClampedLight light(values.size(), 1, 1);
        light.note(0, 0, at, raw, static_cast<double>(values[at]), lower);
        const std::array<float*, 1> planes{values.data()};
        light.give_back(planes, {1, 1}, ExecutionContext{});
        return values;
    };
    // Light the clamp cut goes to the pixel and its neighbours by their heights.
    const auto cut = give({0.0F, 0.0F, 1.0F, 4.0F, 1.0F, 0.0F, 0.0F}, 5.0, 3, 0.0);
    CHECK(cut[1] == 0.0F);
    CHECK(cut[2] == Catch::Approx(1.0 + 1.0 / 6.0));
    CHECK(cut[3] == Catch::Approx(4.0 + 4.0 / 6.0));
    CHECK(cut[4] == Catch::Approx(1.0 + 1.0 / 6.0));
    CHECK(cut[5] == 0.0F);
    // Light the clamp made is taken from what lies above the bound, never below it.
    const auto made = give({0.1F, 1.0F, 0.1F, 0.0F}, -0.1, 0, 0.1);
    CHECK(made[0] == 0.1F);
    CHECK(made[1] == Catch::Approx(0.8));
    CHECK(made[2] == 0.1F);
    // More made light than lies above the bound near by (a star's core beyond the edge): the
    // pixel keeps the clamped value and its neighbours keep theirs.
    const auto edge = give({0.0F, 0.2F, 0.0F, 0.0F}, -0.5, 0, 0.0);
    CHECK(edge[0] == 0.0F);
    CHECK(edge[1] == 0.2F);
    // Cut light with nothing above the bound near by stays at its pixel.
    const auto flat = give({2.0F, 2.0F, 2.0F}, 3.0, 1, 2.0);
    CHECK(flat[0] == 2.0F);
    CHECK(flat[1] == 3.0F);
    CHECK(flat[2] == 2.0F);
    // Pixels without a value take nothing.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto holes = give({nan, 1.0F, nan}, 2.0, 1, 0.0);
    CHECK(std::isnan(holes[0]));
    CHECK(holes[1] == 2.0F);
    CHECK(std::isnan(holes[2]));
}

TEST_CASE("whole-pixel moves and turns still copy the samples", "[registration][clamped_light]") {
    const std::vector<Star> stars = star_grid(96, 64, 2);
    Image frame(96, 64, 1);
    add_stars(frame, 0, stars, 1.0);
    frame.at(10, 10, 0) = 7.0F;
    const Image moved = starbench::resample_frame(
        frame, transform_of({1.0, 0.0, 5.0, 0.0, 1.0, -3.0, 0.0, 0.0, 1.0}), 96, 64,
        ResamplingOptions{});
    const Image turned = starbench::resample_frame(
        frame, transform_of({-1.0, 0.0, 96.0, 0.0, -1.0, 64.0, 0.0, 0.0, 1.0}), 96, 64,
        ResamplingOptions{});
    std::size_t mismatches = 0;
    for (std::size_t j = 0; j < 64; ++j) {
        for (std::size_t i = 0; i < 96; ++i) {
            const float source = turned.at(i, j, 0);
            mismatches += source != frame.at(95 - i, 63 - j, 0) ? 1U : 0U;
            if (i + 5 < 96 && j >= 3) {
                mismatches += moved.at(i, j, 0) != frame.at(i + 5, j - 3, 0) ? 1U : 0U;
            }
        }
    }
    CHECK(mismatches == 0);

    Document document(frame);
    document.transform_layer(document.active_layer(), LayerTransform::rotation_by(180.0));
    const Image& layer = *document.layer(document.active_layer()).pixels();
    std::size_t layer_mismatches = 0;
    for (std::size_t j = 0; j < 64; ++j) {
        for (std::size_t i = 0; i < 96; ++i) {
            layer_mismatches += layer.at(i, j, 0) != frame.at(95 - i, 63 - j, 0) ? 1U : 0U;
        }
    }
    CHECK(layer_mismatches == 0);
}

TEST_CASE("layer transforms and the geometry processes keep the light of undersampled stars",
          "[clamped_light]") {
    const std::vector<Star> stars = star_grid(side, side, 13);
    Image frame(side, side, 1);
    add_stars(frame, 0, stars, 1.0);
    const double light = finite_sum(frame, 0);

    // A layer moved by a fraction of a pixel and turned.
    for (const LayerTransform& transform :
         {LayerTransform::translation(0.37, 0.61), LayerTransform::rotation_by(10.0)}) {
        Document document(frame);
        document.transform_layer(document.active_layer(), transform, Interpolation::lanczos3);
        const Image& moved = *document.layer(document.active_layer()).pixels();
        CHECK(finite_sum(moved, 0) / light == Catch::Approx(1.0).epsilon(2e-3));
    }

    // Rotate by 10 degrees and Resample by 130 % with Lanczos-3 and Lanczos-4; Mitchell has
    // smaller lobes and changes less.
    for (const char* kernel : {"lanczos3", "lanczos4", "bicubic", "mitchell"}) {
        INFO(kernel);
        const starbench::Process* rotate = starbench::find_process("rotate");
        REQUIRE(rotate != nullptr);
        starbench::ParameterSet turn = rotate->default_parameters();
        turn.set("angle", 10.0);
        turn.set("canvas", std::string("keep"));
        turn.set("interpolation", std::string(kernel));
        Image turned = frame;
        rotate->apply(turned, turn);
        CHECK(finite_sum(turned, 0) / light == Catch::Approx(1.0).epsilon(2e-3));

        const starbench::Process* resample = starbench::find_process("resample");
        REQUIRE(resample != nullptr);
        starbench::ParameterSet scale = resample->default_parameters();
        scale.set("size_by", std::string("scale"));
        scale.set("scale", 130.0);
        scale.set("interpolation", std::string(kernel));
        Image larger = frame;
        resample->apply(larger, scale);
        const double area = static_cast<double>(larger.width() * larger.height()) /
                            static_cast<double>(side * side);
        CHECK(finite_sum(larger, 0) / (area * light) == Catch::Approx(1.0).epsilon(2e-3));
    }
}

TEST_CASE("registration warns about undersampled stars", "[registration][clamped_light]") {
    CHECK_FALSE(starbench::undersampled_warning(std::numeric_limits<double>::quiet_NaN()));
    CHECK_FALSE(starbench::undersampled_warning(starbench::undersampled_fwhm));
    CHECK_FALSE(starbench::undersampled_warning(2.5));
    const auto warning = starbench::undersampled_warning(1.25);
    REQUIRE(warning);
    CHECK_THAT(*warning, ContainsSubstring("1.25 px") && ContainsSubstring("below 1.6 px") &&
                             ContainsSubstring("Drizzle Integration"));

    using starbench::test::FrameSettings;
    const auto field = starbench::test::star_field(320, 240, 160, 4);
    const auto aligned = [&](double fwhm) {
        FrameSettings settings;
        settings.fwhm = fwhm;
        const Image reference = starbench::test::render_frame(field, settings);
        settings.transform = starbench::test::matrix_transform(
            starbench::test::similarity_matrix(320, 240, 2.0, 1.0, 3.4, -1.7));
        settings.seed = 2;
        const Image image = starbench::test::render_frame(field, settings);
        return starbench::align_image(reference, image, starbench::RegistrationOptions{});
    };
    const auto undersampled = [](const std::vector<std::string>& warnings) {
        return std::count_if(warnings.begin(), warnings.end(), [](const std::string& text) {
            return text.find("undersampled") != std::string::npos;
        });
    };
    const auto sharp = aligned(1.2);
    INFO("median FWHM " << sharp.reference_stars.median_fwhm);
    CHECK(sharp.reference_stars.median_fwhm < starbench::undersampled_fwhm);
    CHECK(undersampled(sharp.warnings) == 1);
    const auto broad = aligned(3.0);
    CHECK(undersampled(broad.warnings) == 0);
}

TEST_CASE("the compensated clamp keeps the unclamped kernel's sum, computed here",
          "[registration][clamped_light]") {
    // Stars of 1 and 1.2 pixels on noise with a hot pixel, under a shift, a turn, reductions by
    // 2 and 3 (the interior reduced, every pixel within the frame) and an enlargement by 2.
    using starbench::test::similarity_matrix;
    struct Map {
        const char* name;
        std::array<double, 9> matrix;
        std::size_t width;
        std::size_t height;
    };
    const std::vector<Map> maps{
        {"shift", similarity_matrix(192, 192, 0.0, 1.0, 0.37, 0.61), 192, 192},
        {"rotation", similarity_matrix(192, 192, 10.0, 1.0, 0.3, -0.2), 192, 192},
        {"reduction by 2", {2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 1.0}, 96, 96},
        {"reduction by 3, turned", similarity_matrix(64, 64, 4.0, 3.0, 64.0, 64.0), 64, 64},
        {"enlargement by 2", {0.5, 0.0, 0.13, 0.0, 0.5, 0.29, 0.0, 0.0, 1.0}, 384, 384}};
    for (const double fwhm : {1.0, 1.2}) {
        const Image frame = noisy_stars(192, 192, fwhm, 21);
        for (const Interpolation interpolation :
             {Interpolation::lanczos3, Interpolation::bicubic}) {
            for (const double limit : {0.3, 1.0}) {
                for (const Map& map : maps) {
                    INFO("FWHM " << fwhm << ", "
                                 << starbench::interpolation_identifier(interpolation)
                                 << ", ringing limit " << limit << ", " << map.name);
                    const Image result = starbench::resample_frame(
                        frame, transform_of(map.matrix), map.width, map.height,
                        ResamplingOptions{interpolation, limit});
                    const double expected =
                        unclamped_sum(frame, 0, map.matrix, map.width, map.height, interpolation);
                    CHECK(finite_sum(result, 0) == Catch::Approx(expected).epsilon(1e-6));
                }
            }
        }
    }
}

TEST_CASE("the ringing limit takes its range as far as the kernel is widened",
          "[registration][clamped_light]") {
    // Columns 0, 1, 1, 0 reduced by four, the centres of the result's pixels on 2, 6, 10 and so
    // on: the widened kernel averages to 0.5, but the two nearest columns are both 1, and with
    // them alone the limit held every pixel to 0.7, with nothing to take the made light from.
    const Image frame = periodic_columns(256, 64);
    const std::array<double, 9> quarter{4.0, 0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 0.0, 1.0};
    for (const Interpolation interpolation : {Interpolation::bicubic, Interpolation::lanczos3}) {
        INFO(starbench::interpolation_identifier(interpolation));
        const ResamplingOptions options{interpolation, 0.3};
        const Image compensated =
            starbench::resample_frame(frame, transform_of(quarter), 64, 16, options);
        // The widened bicubic averages to 0.5 exactly, Lanczos-3 to 0.501.
        const double kernel = interpolation == Interpolation::bicubic ? 0.5 : 0.501;
        CHECK(interior_mean(compensated, 0, 4) == Catch::Approx(kernel).margin(2e-4));
        CHECK(finite_sum(compensated, 0) ==
              Catch::Approx(unclamped_sum(frame, 0, quarter, 64, 16, interpolation)).epsilon(1e-7));
        // The plain clamp, and the first result of a drizzle integration that equals it.
        const Image plain = starbench::detail::resample_frame_plain_clamp(
            frame, transform_of(quarter), 64, 16, options);
        CHECK(interior_mean(plain, 0, 4) == Catch::Approx(kernel).margin(2e-4));
        if (interpolation == Interpolation::lanczos3) {
            const std::array<FrameTransform, 1> one{transform_of(quarter)};
            CHECK(identical(starbench::detail::resample_first_pass(frame, one, 64, 16, 0.3, {}),
                            plain));
        }
    }
    // Reductions by 2, 2.5 and 3, turned and moved by a fraction of a pixel: the sum stays the
    // kernel's.
    for (const double reduction : {2.0, 2.5, 3.0}) {
        const std::array<double, 9> map{reduction, 0.02, 0.37, -0.02, reduction,
                                        0.21,      0.0,  0.0,  1.0};
        const auto w = static_cast<std::size_t>(250.0 / reduction);
        const auto h = static_cast<std::size_t>(60.0 / reduction);
        const Image result = starbench::resample_frame(
            frame, transform_of(map), w, h, ResamplingOptions{Interpolation::lanczos3, 0.3});
        CHECK(finite_sum(result, 0) ==
              Catch::Approx(unclamped_sum(frame, 0, map, w, h, Interpolation::lanczos3))
                  .epsilon(1e-6));
    }
}

TEST_CASE("the second pass takes no light across a hole", "[clamped_light]") {
    // Row 5 steps from 0 to 1 between columns 10 and 11, row 7 is 1, every other row has no
    // value. Moved by half a pixel along x with bicubic, the negative lobe of row 5 at column 9
    // makes light; row 7 lies within the reach, but none of its samples is one the lobe used.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Image frame(24, 12, 1);
    std::fill(frame.plane(0).begin(), frame.plane(0).end(), nan);
    for (std::size_t i = 0; i < 24; ++i) {
        frame.at(i, 5, 0) = i <= 10 ? 0.0F : 1.0F;
        frame.at(i, 7, 0) = 1.0F;
    }
    const std::array<double, 9> half{1.0, 0.0, 0.5, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    const Image result = starbench::resample_frame(frame, transform_of(half), 24, 12,
                                                   ResamplingOptions{Interpolation::bicubic, 0.3});
    for (std::size_t i = 0; i < 23; ++i) {
        INFO("column " << i);
        CHECK(result.at(i, 7, 0) == 1.0F);
        CHECK(result.at(i, 5, 0) >= 0.0F);
    }
    CHECK(std::isnan(result.at(3, 6, 0)));
    // Row 5 keeps its own unclamped sum: the light stays within it.
    double row = 0.0;
    for (std::size_t i = 0; i < 24; ++i) {
        if (std::isfinite(result.at(i, 5, 0))) {
            row += static_cast<double>(result.at(i, 5, 0));
        }
    }
    Image row_alone = frame;
    std::fill(row_alone.plane(0).begin(), row_alone.plane(0).end(), nan);
    for (std::size_t i = 0; i < 24; ++i) {
        row_alone.at(i, 5, 0) = frame.at(i, 5, 0);
    }
    CHECK(row == Catch::Approx(unclamped_sum(row_alone, 0, half, 24, 12, Interpolation::bicubic))
                     .epsilon(1e-7));
}

TEST_CASE("finite samples give a finite result up to the largest float", "[clamped_light]") {
    // A step from 0 to the largest float with a long plateau: the overshoot's light given back
    // to the plateau would pass the largest float, and stops at it.
    constexpr float largest = std::numeric_limits<float>::max();
    Image frame(64, 4, 1);
    for (std::size_t j = 0; j < 4; ++j) {
        for (std::size_t i = 0; i < 64; ++i) {
            frame.at(i, j, 0) = i < 16 ? 0.0F : largest;
        }
    }
    const std::array<double, 9> half{1.0, 0.0, 0.5, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    for (const Interpolation interpolation : {Interpolation::bicubic, Interpolation::lanczos3}) {
        INFO(starbench::interpolation_identifier(interpolation));
        const Image result = starbench::resample_frame(frame, transform_of(half), 64, 4,
                                                       ResamplingOptions{interpolation, 0.3});
        for (std::size_t j = 0; j < 4; ++j) {
            for (std::size_t i = 0; i < 63; ++i) {
                REQUIRE(std::isfinite(result.at(i, j, 0)));
            }
        }
    }
    // The second pass alone: a cut note whose light lifts a pixel beyond the largest float.
    std::vector<float> values{largest, largest};
    starbench::detail::ClampedLight light(2, 1, 1);
    light.note(0, 0, 0, 1.5 * static_cast<double>(largest), static_cast<double>(largest), 0.0);
    const std::array<float*, 1> planes{values.data()};
    light.give_back(planes, {1, 1}, ExecutionContext{});
    CHECK(values[0] == largest);
    CHECK(values[1] == largest);
}

TEST_CASE("notes that add and take light within one reach", "[clamped_light]") {
    using starbench::detail::ClampedLight;
    // A peak cut by 0.5 at column 2 and a ring lifted by 0.2 at column 4, both with the lower
    // bound 0 and the reach 2: the cut light goes to columns 0 to 4 by their heights (5 in all),
    // the made light comes from columns 2 to 6 (4 in all).
    std::vector<float> values{0.0F, 1.0F, 3.0F, 1.0F, 0.0F, 0.0F, 0.0F};
    ClampedLight light(values.size(), 1, 1);
    light.note(0, 0, 2, 3.5, 3.0, 0.0);
    light.note(0, 0, 4, -0.2, 0.0, 0.0);
    const std::array<float*, 1> planes{values.data()};
    light.give_back(planes, {2, 2}, ExecutionContext{});
    CHECK(values[0] == 0.0F);
    CHECK(values[1] == Catch::Approx(1.0 + 0.5 / 5.0));
    CHECK(values[2] == Catch::Approx(3.0 + 0.5 * 3.0 / 5.0 - 0.2 * 3.0 / 4.0));
    CHECK(values[3] == Catch::Approx(1.0 + 0.5 / 5.0 - 0.2 / 4.0));
    CHECK(values[4] == 0.0F);
    double sum = 0.0;
    for (const float value : values) {
        sum += static_cast<double>(value);
    }
    // The unclamped values' sum: 0 + 1 + 3.5 + 1 - 0.2.
    CHECK(sum == Catch::Approx(5.3));

    // Weights count each pixel's light by its weight: the weighted sum is kept.
    std::vector<float> covered{1.0F, 0.5F, 0.0F, 0.0F};
    const std::vector<float> weights{0.5F, 1.0F, 1.0F, 1.0F};
    ClampedLight weighted(4, 1, 1);
    weighted.note(0, 0, 0, 1.0625, 1.0, 0.0);
    weighted.note(0, 0, 2, -0.0625, 0.0, 0.0);
    const std::array<float*, 1> covered_planes{covered.data()};
    weighted.give_back(covered_planes, {2, 2}, ExecutionContext{}, weights.data());
    double weighted_sum = 0.0;
    for (std::size_t i = 0; i < 4; ++i) {
        weighted_sum += static_cast<double>(covered[i]) * static_cast<double>(weights[i]);
    }
    CHECK(weighted_sum == Catch::Approx(0.5 * 1.0625 + 0.5 - 0.0625));
}

TEST_CASE("the bottom layer keeps the coverage-weighted light of the unclamped kernel",
          "[clamped_light][document]") {
    // Rows 1, 0, 0, ... moved right by half a pixel with bicubic: the unclamped values of the
    // first three pixels are 1.0625, 0.5 and -0.0625, and the first pixel is half covered, so
    // the layer mixed with black holds 0.96875 per row in all.
    Image image(16, 4, 1);
    for (std::size_t j = 0; j < 4; ++j) {
        image.at(0, j, 0) = 1.0F;
    }
    Document document(image);
    document.transform_layer(document.active_layer(), LayerTransform::translation(0.5, 0.0),
                             Interpolation::bicubic);
    const Image& moved = *document.layer(document.active_layer()).pixels();
    // Light moves between the rows within the reach, so the whole layer is compared.
    double sum = 0.0;
    for (std::size_t j = 0; j < 4; ++j) {
        for (std::size_t i = 0; i < 16; ++i) {
            sum += static_cast<double>(moved.at(i, j, 0));
            CHECK(moved.at(i, j, 0) >= 0.0F);
        }
    }
    CHECK(sum == Catch::Approx(4.0 * 0.96875).epsilon(1e-6));
}

TEST_CASE("the reach allows for the distortion model", "[registration][clamped_light]") {
    // An enlargement by two along x, once by the matrix and once by a distortion whose affine
    // part is dx = -x/2 on the identity: the reach of Lanczos-3 is 6 pixels along x for both,
    // so the results agree, and both keep the unclamped kernel's sum.
    const Image frame = noisy_stars(96, 96, 1.0, 4);
    const std::array<double, 9> wider{0.5, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    const Image by_matrix =
        starbench::resample_frame(frame, transform_of(wider), 192, 96, ResamplingOptions{});
    auto model = std::make_shared<starbench::DistortionModel>();
    model->centre = {0.0, 0.0};
    model->scale = 1.0;
    model->bounds = {0.0, 0.0, 192.0, 96.0};
    model->affine_x = {0.0, -0.5, 0.0};
    FrameTransform distorted;
    distorted.distortion = model;
    const Image by_distortion =
        starbench::resample_frame(frame, distorted, 192, 96, ResamplingOptions{});
    double worst = 0.0;
    for (std::size_t j = 0; j < 96; ++j) {
        for (std::size_t i = 0; i < 192; ++i) {
            const float a = by_matrix.at(i, j, 0);
            const float b = by_distortion.at(i, j, 0);
            REQUIRE(std::isnan(a) == std::isnan(b));
            if (!std::isnan(a)) {
                worst = std::max(worst, std::abs(static_cast<double>(a) - b));
            }
        }
    }
    CHECK(worst < 1e-5);
    const Displacement half_x = [](double x, double) { return std::array<double, 2>{-0.5 * x, 0}; };
    const std::array<double, 9> identity{1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0};
    CHECK(finite_sum(by_distortion, 0) ==
          Catch::Approx(unclamped_sum(frame, 0, identity, 192, 96, Interpolation::lanczos3, half_x))
              .epsilon(1e-6));
}

TEST_CASE("masks and the selection keep the plain clamp in the geometry processes",
          "[clamped_light][geometry][document]") {
    // A mask that steps from 0 to 1, enlarged with bicubic and Lanczos-3 and turned: the
    // overshoot's light given back would lift pixels at 1 above it, which a mask may not hold.
    Image base(40, 30, 1);
    std::fill(base.plane(0).begin(), base.plane(0).end(), 0.2F);
    Image step(40, 30, 1);
    for (std::size_t j = 0; j < 30; ++j) {
        for (std::size_t i = 0; i < 40; ++i) {
            step.at(i, j, 0) = i < 17 ? 0.0F : 1.0F;
        }
    }
    for (const char* kernel : {"bicubic", "lanczos3"}) {
        INFO(kernel);
        const starbench::Process* resample = starbench::find_process("resample");
        REQUIRE(resample != nullptr);
        starbench::ParameterSet larger = resample->default_parameters();
        larger.set("size_by", std::string("scale"));
        larger.set("scale", 237.0);
        larger.set("interpolation", std::string(kernel));
        const starbench::Process* rotate = starbench::find_process("rotate");
        REQUIRE(rotate != nullptr);
        starbench::ParameterSet turn = rotate->default_parameters();
        turn.set("angle", 7.0);
        turn.set("interpolation", std::string(kernel));
        for (const auto* applied : {&larger, &turn}) {
            const starbench::Process& process = applied == &larger ? *resample : *rotate;
            Document document(base);
            document.set_layer_mask(document.active_layer(), step);
            document.set_selection(step);
            REQUIRE_NOTHROW(document.apply(process, *applied));
            const Image& mask = *document.layer(document.active_layer()).mask();
            const Image& selection = *document.selection()->image();
            for (const Image* weights : {&mask, &selection}) {
                for (const float value : weights->plane(0)) {
                    REQUIRE((value >= 0.0F && value <= 1.0F));
                }
            }
            // The same as the process applied to the mask alone with the plain clamp.
            Image alone = step;
            ExecutionContext as_mask;
            as_mask.mask = true;
            starbench::ParameterSet for_mask = *applied;
            for (const auto& [identifier, value] : process.declaration().mask_parameters) {
                for_mask.set(identifier, value);
            }
            process.apply(alone, for_mask, as_mask);
            alone.metadata() = {};
            CHECK(identical(alone, mask));
            // Undo and redo, which may compute the mask again, give it back the same.
            document.undo();
            document.redo();
            CHECK(identical(*document.layer(document.active_layer()).mask(), alone));
        }
    }
}

TEST_CASE("register_frames warns about undersampled stars only when it resamples",
          "[registration][clamped_light]") {
    using starbench::test::FrameSettings;
    const auto directory = starbench::test::fresh_directory("undersampled_warning");
    const auto field = starbench::test::star_field(320, 240, 160, 4);
    FrameSettings settings;
    settings.fwhm = 1.2;
    const auto reference = starbench::test::save_frame(
        starbench::test::render_frame(field, settings), directory / "reference.fits");
    settings.transform = starbench::test::matrix_transform(
        starbench::test::similarity_matrix(320, 240, 2.0, 1.0, 3.4, -1.7));
    settings.seed = 2;
    const auto moved = starbench::test::save_frame(starbench::test::render_frame(field, settings),
                                                   directory / "moved.fits");
    const auto blank = starbench::test::save_frame(
        starbench::test::render_frame({}, FrameSettings{}), directory / "blank.fits");
    const auto warnings = [&](std::vector<std::filesystem::path> frames, const char* folder) {
        starbench::RegistrationOutput output;
        output.directory = directory / folder;
        const starbench::RegistrationReport report =
            starbench::register_frames(frames, starbench::RegistrationOptions{}, output);
        INFO("median FWHM " << report.reference_stars.median_fwhm);
        CHECK(report.reference_stars.median_fwhm < starbench::undersampled_fwhm);
        return std::count_if(
            report.warnings.begin(), report.warnings.end(),
            [](const std::string& text) { return text.find("undersampled") != std::string::npos; });
    };
    // The reference alone is written as it is; the other frame fails before it is resampled.
    CHECK(warnings({reference}, "alone") == 0);
    CHECK(warnings({reference, blank}, "failed") == 0);
    CHECK(warnings({reference, moved}, "resampled") == 1);
}
