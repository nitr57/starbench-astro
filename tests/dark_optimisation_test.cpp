// SPDX-License-Identifier: GPL-3.0-or-later

// Dark optimisation (DarkScaling::optimise) on synthetic nights: a dark current with warm and hot
// pixels of many strengths (and amplifier glow), lights of sky with a gradient, vignetting, an
// extended nebula and stars of many brightnesses that move from frame to frame, k x the dark
// current, shot and read noise. The plain least-squares slope over the pixels of strong dark
// current, which the stars and the nebula move, is computed here for comparison; the factor of
// the calibration must hold within about 1 % of the true one in every frame.

#include "frame_test_support.h"
#include "test_random.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#ifdef STARBENCH_TEST_XISF
#include <libxisf.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::DarkScaling;
using starbench::FrameCalibration;
using starbench::Image;

namespace {

// The dark time of the master dark.
constexpr double dark_time = 300.0;

// The sensor and the masters of one night.
struct Sensor {
    std::size_t width = 384;
    std::size_t height = 384;
    std::size_t channels = 1;
    bool cfa = false;
    // Share of warm and hot pixels; their dark current lies between these two, spread evenly in
    // its logarithm (in sample units over the master dark's time).
    double warm_share = 0.02;
    double weakest_warm = 0.003;
    double strongest_warm = 0.1;
    bool amplifier_glow = false;
    // Instead: a dark current that rises evenly from left to right, and masters without noise.
    bool ramp = false;
    // Hot pixels added to the ramp, at even steps through the frame.
    std::size_t ramp_hot_pixels = 0;

    std::vector<double> bias;    // the true bias
    std::vector<double> current; // the true dark current over dark_time
    std::vector<std::size_t> warm;

    void make(unsigned seed) {
        std::mt19937 random(seed);
        std::normal_distribution<double> gauss(0.0, 1.0);
        std::uniform_real_distribution<double> uniform(0.0, 1.0);
        const std::size_t plane = width * height;
        bias.assign(plane * channels, 0.0);
        current.assign(plane * channels, 0.0);
        warm.clear();
        for (std::size_t c = 0; c < channels; ++c) {
            for (std::size_t i = 0; i < plane; ++i) {
                const std::size_t x = i % width;
                const std::size_t y = i / width;
                const std::size_t n = c * plane + i;
                bias[n] = 0.02 + 0.0005 * static_cast<double>(x % 5);
                double value = 0.002 + 0.0002 * gauss(random);
                if (amplifier_glow) {
                    // A glow from the top right corner, smooth.
                    const double dx = static_cast<double>(width - x);
                    const double dy = static_cast<double>(y);
                    value += 0.02 * std::exp(-std::sqrt(dx * dx + dy * dy) / 40.0);
                }
                if (ramp) {
                    value = 0.002 + 0.004 * static_cast<double>(x) / static_cast<double>(width);
                } else if (uniform(random) < warm_share) {
                    value +=
                        weakest_warm * std::pow(strongest_warm / weakest_warm, uniform(random));
                    warm.push_back(n);
                }
                if (ramp && ramp_hot_pixels > 0 &&
                    i % (plane / ramp_hot_pixels) == plane / 3 % (plane / ramp_hot_pixels)) {
                    value += 0.05;
                    warm.push_back(n);
                }
                current[n] = value;
            }
        }
    }

    [[nodiscard]] Image image(const std::vector<double>& values) const {
        Image result(width, height, channels);
        auto samples = result.samples();
        for (std::size_t n = 0; n < values.size(); ++n) {
            samples[n] = static_cast<float>(values[n]);
        }
        if (cfa) {
            result.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        }
        return result;
    }

    // The master bias and the master dark (with the bias), each with the noise of a stack.
    [[nodiscard]] Image master_bias(unsigned seed) const {
        std::mt19937 random(seed);
        std::normal_distribution<double> gauss(0.0, 0.0002);
        std::vector<double> values = bias;
        for (double& value : values) {
            value += ramp ? 0.0 : gauss(random);
        }
        return image(values);
    }
    [[nodiscard]] Image master_dark(unsigned seed) const {
        std::mt19937 random(seed);
        std::normal_distribution<double> gauss(0.0, 0.0003);
        std::vector<double> values(bias.size());
        for (std::size_t n = 0; n < values.size(); ++n) {
            values[n] = bias[n] + current[n] + (ramp ? 0.0 : gauss(random));
        }
        Image result = image(values);
        starbench::test::set_keyword(result, "EXPTIME", dark_time);
        return result;
    }

    // The vignetting of the optics: 1 in the centre, 0.75 in the corners.
    [[nodiscard]] double vignetting(std::size_t x, std::size_t y) const {
        const double dx = (static_cast<double>(x) + 0.5) / static_cast<double>(width) - 0.5;
        const double dy = (static_cast<double>(y) + 0.5) / static_cast<double>(height) - 0.5;
        return 1.0 - 0.5 * (dx * dx + dy * dy);
    }
    [[nodiscard]] Image master_flat() const {
        std::vector<double> values(bias.size());
        const std::size_t plane = width * height;
        for (std::size_t n = 0; n < values.size(); ++n) {
            values[n] = 0.5 * vignetting(n % plane % width, n % plane / width);
        }
        return image(values);
    }
};

// What a light holds besides the dark current.
struct Sky {
    std::size_t stars = 1000;
    double brightest_star = 0.8;
    bool nebula = true;
    bool gradient = true;
    double read_noise = 0.001;
    double shot_noise = 1e-5; // variance per unit of signal
    // Star cores on this many of the strongest warm pixels.
    std::size_t stars_on_hot_pixels = 0;
};

// A raw light: bias + k x dark current + (sky x vignetting, per colour), with noise.
Image light_frame(const Sensor& sensor, const Sky& sky, double k, double exposure, unsigned seed) {
    starbench::test::TestRandom random(seed);
    const std::size_t width = sensor.width;
    const std::size_t height = sensor.height;
    const std::size_t plane = width * height;
    std::vector<double> signal(plane, 0.05);
    const auto w = static_cast<double>(width);
    const auto h = static_cast<double>(height);
    if (sky.gradient) {
        for (std::size_t i = 0; i < plane; ++i) {
            signal[i] += 0.06 * static_cast<double>(i % width) / w +
                         0.04 * static_cast<double>(i / width) / h;
        }
    }
    if (sky.nebula) {
        const double cx = (0.3 + 0.4 * random.unit()) * w;
        const double cy = (0.3 + 0.4 * random.unit()) * h;
        for (std::size_t i = 0; i < plane; ++i) {
            const double dx = static_cast<double>(i % width) - cx;
            const double dy = static_cast<double>(i / width) - cy;
            const double r2 = dx * dx + dy * dy;
            signal[i] +=
                0.2 * std::exp(-r2 / (2.0 * 0.15 * w * 0.15 * w)) +
                0.08 * std::exp(-r2 / (2.0 * 0.04 * w * 0.04 * w)) * (1.0 + std::cos(dx / 5.0));
        }
    }
    const auto add_star = [&](double cx, double cy, double peak) {
        constexpr double sigma = 1.2;
        const auto left = static_cast<std::ptrdiff_t>(cx) - 7;
        const auto top = static_cast<std::ptrdiff_t>(cy) - 7;
        for (std::ptrdiff_t y = std::max<std::ptrdiff_t>(0, top);
             y < std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(height), top + 16); ++y) {
            for (std::ptrdiff_t x = std::max<std::ptrdiff_t>(0, left);
                 x < std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(width), left + 16); ++x) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y) - cy;
                signal[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] +=
                    peak * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
            }
        }
    };
    for (std::size_t s = 0; s < sky.stars; ++s) {
        const double cx = random.unit() * w;
        const double cy = random.unit() * h;
        add_star(cx, cy, 0.005 * std::pow(sky.brightest_star / 0.005, random.unit()));
    }
    if (sky.stars_on_hot_pixels > 0) {
        std::vector<std::size_t> strongest = sensor.warm;
        std::sort(strongest.begin(), strongest.end(), [&](std::size_t a, std::size_t b) {
            return sensor.current[a] > sensor.current[b];
        });
        for (std::size_t s = 0; s < std::min(sky.stars_on_hot_pixels, strongest.size()); ++s) {
            const std::size_t i = strongest[s] % plane;
            add_star(static_cast<double>(i % width), static_cast<double>(i / width), 0.6);
        }
    }
    // Colours of the sky: the places of an RGGB cell, or the channels.
    constexpr std::array<double, 4> place_colour{0.6, 1.0, 1.0, 0.5};
    constexpr std::array<double, 3> channel_colour{0.7, 1.0, 0.6};
    std::vector<double> values(sensor.bias.size());
    for (std::size_t c = 0; c < sensor.channels; ++c) {
        for (std::size_t i = 0; i < plane; ++i) {
            const std::size_t x = i % width;
            const std::size_t y = i / width;
            double colour = sensor.channels == 3 ? channel_colour.at(c) : 1.0;
            if (sensor.cfa) {
                colour = place_colour.at((y % 2) * 2 + x % 2);
            }
            const std::size_t n = c * plane + i;
            const double light = signal[i] * colour * sensor.vignetting(x, y);
            const double total = light + k * sensor.current[n];
            const double value =
                sensor.bias[n] + total +
                std::sqrt(sky.read_noise * sky.read_noise + sky.shot_noise * total) *
                    random.normal();
            values[n] = std::min(1.0, value);
        }
    }
    Image result = sensor.image(values);
    if (exposure > 0.0) {
        starbench::test::set_keyword(result, "EXPTIME", exposure);
    }
    return result;
}

// The plain least-squares slope of light - bias against the dark current over the samples of
// the dark current more than threshold robust standard deviations above its median (each
// channel by its own median), with its standard error: the estimate the comparison takes.
std::pair<double, double> plain_slope(const Image& light, const Image& bias, const Image& dark,
                                      double threshold) {
    const std::size_t plane = light.width() * light.height();
    std::vector<double> x;
    std::vector<double> y;
    for (std::size_t c = 0; c < light.channels(); ++c) {
        std::vector<double> current(plane);
        for (std::size_t i = 0; i < plane; ++i) {
            current[i] = double{dark.plane(c)[i]} - double{bias.plane(c)[i]};
        }
        const double centre = starbench::test::median_of(current);
        std::vector<double> deviations(plane);
        for (std::size_t i = 0; i < plane; ++i) {
            deviations[i] = std::abs(current[i] - centre);
        }
        const double limit =
            centre + threshold * 1.482602218505602 * starbench::test::median_of(deviations);
        for (std::size_t i = 0; i < plane; ++i) {
            if (current[i] > limit) {
                x.push_back(current[i]);
                y.push_back(double{light.plane(c)[i]} - double{bias.plane(c)[i]});
            }
        }
    }
    const auto count = static_cast<double>(x.size());
    double mx = 0.0;
    double my = 0.0;
    for (std::size_t n = 0; n < x.size(); ++n) {
        mx += x[n];
        my += y[n];
    }
    mx /= count;
    my /= count;
    double sxx = 0.0;
    double sxy = 0.0;
    for (std::size_t n = 0; n < x.size(); ++n) {
        sxx += (x[n] - mx) * (x[n] - mx);
        sxy += (x[n] - mx) * (y[n] - my);
    }
    const double slope = sxy / sxx;
    double residuals = 0.0;
    for (std::size_t n = 0; n < x.size(); ++n) {
        const double e = y[n] - my - slope * (x[n] - mx);
        residuals += e * e;
    }
    return {std::max(0.0, slope), std::sqrt(residuals / (count - 2.0) / sxx)};
}

// A number as the HISTORY gives it.
std::string number_text(double value) {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(6) << value;
    return stream.str();
}

std::size_t history_count(const Image& image, const std::string& text) {
    return static_cast<std::size_t>(std::count_if(
        image.metadata().keywords.begin(), image.metadata().keywords.end(),
        [&](const starbench::HeaderKeyword& keyword) {
            return keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos;
        }));
}

// The masters of a sensor in a fresh folder and the options that use them.
struct Night {
    Sensor sensor;
    Image bias;
    Image dark;
    CalibrationOptions options;

    Night(const std::string& name, Sensor chosen, bool flat = true, unsigned seed = 7)
        : sensor(std::move(chosen)) {
        sensor.make(seed);
        bias = sensor.master_bias(seed + 1);
        dark = sensor.master_dark(seed + 2);
        const auto directory = starbench::test::fresh_directory("dark_optimisation_" + name);
        options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
        options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
        if (flat) {
            options.master_flat =
                starbench::test::save_frame(sensor.master_flat(), directory / "flat.fits");
        }
        options.measure_noise = false;
        options.dark_scaling = DarkScaling::optimise;
    }

    [[nodiscard]] std::pair<Image, FrameCalibration>
    calibrated(const Image& light, const starbench::ExecutionContext& context = {}) const {
        Image image = light;
        const FrameCalibration report =
            CalibrationMasters(options).calibrate(image, "light", context);
        return {std::move(image), report};
    }
};

} // namespace

TEST_CASE("Dark optimisation holds its factor over a night of moving star fields",
          "[calibration][dark_optimisation]") {
    // 10 lights of the same factor 0.72 whose stars, nebula and noise differ (dithered, other
    // fields). The plain slope over the pixels of strong dark current, which the stars, the
    // nebula and the gradient enter with their full signal, ranges by more than 0.1; the
    // optimised factor stays within 1 % in every frame.
    constexpr double k = 0.72;
    const Night night("night", Sensor{});
    std::vector<double> plain;
    std::vector<double> optimised;
    double pulls = 0.0;
    // The standard error of the plain slope over the strong pixels under an even sky without stars
    // or nebula. The factor uses each pixel against its neighbours, so with everything in the sky
    // it must be no less certain than that.
    Sky even;
    even.stars = 0;
    even.nebula = false;
    even.gradient = false;
    const double noise_error = plain_slope(light_frame(night.sensor, even, k, 0.72 * dark_time, 99),
                                           night.bias, night.dark, 3.0)
                                   .second;
    for (unsigned f = 0; f < 10; ++f) {
        const Image light = light_frame(night.sensor, Sky{}, k, 0.72 * dark_time, 100 + f);
        plain.push_back(plain_slope(light, night.bias, night.dark, 3.0).first);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(f, report.dark_scale, report.dark_scale_error);
        REQUIRE(report.dark_scaling == DarkScaling::optimise);
        optimised.push_back(report.dark_scale);
        CHECK_THAT(report.dark_scale, WithinRel(k, 0.01));
        // The standard error says how far the factor may lie from the true one.
        CAPTURE(noise_error);
        CHECK(report.dark_scale_error > 0.0);
        CHECK(report.dark_scale_error < noise_error);
        CHECK(std::abs(report.dark_scale - k) < 5.0 * report.dark_scale_error);
        pulls += std::pow((report.dark_scale - k) / report.dark_scale_error, 2.0);
        CHECK(history_count(image, "scaled by " + number_text(report.dark_scale) + " +- ") == 1);
    }
    const auto [plain_low, plain_high] = std::minmax_element(plain.begin(), plain.end());
    const auto [low, high] = std::minmax_element(optimised.begin(), optimised.end());
    CAPTURE(*plain_low, *plain_high, *low, *high);
    CHECK(*plain_high - *plain_low > 0.1);
    CHECK(*high - *low < 0.012);
    // The standard errors are not too small: of the errors in units of them, the sum of the ten
    // squares stays below 29.6 with a probability of 99.9 % (chi squared).
    CAPTURE(pulls);
    CHECK(pulls < 29.6);

    // The same with any number of threads.
    const Image light = light_frame(night.sensor, Sky{}, k, 0.0, 100);
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    const auto [single, single_report] = night.calibrated(light, one);
    const auto [many, many_report] = night.calibrated(light);
    CHECK(single_report.dark_scale == many_report.dark_scale);
    CHECK(single_report.dark_scale_error == many_report.dark_scale_error);
    CHECK(starbench::test::identical(single, many));
}

TEST_CASE("Dark optimisation finds known factors in mono and CFA frames",
          "[calibration][dark_optimisation]") {
    // Factors 0.5, 1 and 3 under stars, a nebula and a gradient, and in frames of very few
    // stars, within 2 % (the owner's requirement; here they come out much closer).
    for (const bool cfa : {false, true}) {
        Sensor sensor;
        sensor.width = 256;
        sensor.height = 256;
        sensor.cfa = cfa;
        const Night night(cfa ? "cfa" : "mono", sensor);
        for (const double k : {0.5, 1.0, 3.0}) {
            for (const std::size_t stars : {std::size_t{600}, std::size_t{3}}) {
                Sky sky;
                sky.stars = stars;
                const Image light = light_frame(night.sensor, sky, k, k * dark_time,
                                                static_cast<unsigned>(200.0 + 10.0 * k) +
                                                    static_cast<unsigned>(stars));
                const auto [image, report] = night.calibrated(light);
                CAPTURE(cfa, k, stars, report.dark_scale, report.dark_scale_error);
                CHECK(report.dark_scaling == DarkScaling::optimise);
                CHECK_THAT(report.dark_scale, WithinRel(k, 0.02));
                CHECK(report.warnings.empty());
            }
        }
    }
}

TEST_CASE("Dark optimisation is not moved by stars on hot pixels, a nebula or a gradient",
          "[calibration][dark_optimisation]") {
    constexpr double k = 0.72;
    const Night night("structures", Sensor{});
    const auto check = [&](const Sky& sky, double plain_off) {
        const Image light = light_frame(night.sensor, sky, k, 0.0, 300);
        const auto [plain, plain_error] = plain_slope(light, night.bias, night.dark, 3.0);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(plain, plain_error, report.dark_scale, report.dark_scale_error);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinRel(k, 0.01));
        // The plain slope is moved by at least plain_off.
        CHECK(std::abs(plain - k) > plain_off);
        return report;
    };
    SECTION("bright star cores on the strongest hot pixels") {
        Sky sky;
        sky.stars = 0;
        sky.nebula = false;
        sky.gradient = false;
        sky.stars_on_hot_pixels = 40;
        const FrameCalibration report = check(sky, 0.1);
        CHECK(report.dark_scale_error < 0.003);
    }
    SECTION("a bright nebula") {
        Sky sky;
        sky.stars = 0;
        sky.gradient = false;
        check(sky, 0.0);
    }
    SECTION("a strong gradient") {
        Sky sky;
        sky.stars = 0;
        sky.nebula = false;
        check(sky, 0.0);
    }
}

TEST_CASE("Dark optimisation measures several channels together and amplifier glow",
          "[calibration][dark_optimisation]") {
    constexpr double k = 1.4;
    SECTION("three channels") {
        Sensor sensor;
        sensor.width = 192;
        sensor.height = 192;
        sensor.channels = 3;
        const Night night("channels", sensor);
        const Image light = light_frame(night.sensor, Sky{}, k, 0.0, 400);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.dark_scale, report.dark_scale_error);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinRel(k, 0.01));
    }
    SECTION("amplifier glow, without a flat") {
        Sensor sensor;
        sensor.amplifier_glow = true;
        const Night night("glow", sensor, false);
        const Image light = light_frame(night.sensor, Sky{}, k, 0.0, 401);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.dark_scale, report.dark_scale_error);
        CHECK_THAT(report.dark_scale, WithinRel(k, 0.01));
    }
}

TEST_CASE("Dark optimisation gives the plain slope's factor on frames without stars",
          "[calibration][dark_optimisation]") {
    // A flat sky without stars, nebula or gradient: both estimates measure the same thing and
    // agree within their statistical errors.
    const Night night("starless", Sensor{}, false);
    Sky sky;
    sky.stars = 0;
    sky.nebula = false;
    sky.gradient = false;
    for (unsigned f = 0; f < 4; ++f) {
        const Image light = light_frame(night.sensor, sky, 0.9, 0.0, 500 + f);
        const auto [plain, plain_error] = plain_slope(light, night.bias, night.dark, 3.0);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(f, plain, plain_error, report.dark_scale, report.dark_scale_error);
        CHECK(std::abs(report.dark_scale - plain) <
              4.0 * std::hypot(plain_error, report.dark_scale_error));
    }
}

TEST_CASE("Dark optimisation falls back where the dark current cannot be measured",
          "[calibration][dark_optimisation]") {
    SECTION("a dark without warm pixels: the slope over all samples, as before") {
        // A smooth ramp of dark current and no noise in the masters: no sample lies above the
        // threshold.
        Sensor sensor;
        sensor.width = 96;
        sensor.height = 96;
        sensor.ramp = true;
        const Night night("no_warm", sensor, false);
        Sky sky;
        sky.stars = 0;
        sky.nebula = false;
        sky.gradient = false;
        const Image light = light_frame(night.sensor, sky, 2.0, 0.0, 600);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.dark_scale, report.dark_scale_error);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinRel(2.0, 0.01));
        CHECK(history_count(image, "(optimised over all 9216 samples, 0 above the threshold: "
                                   "too few to measure on their own)") == 1);
    }
    SECTION("few hot pixels: the slope over all samples") {
        Sensor sensor;
        sensor.width = 96;
        sensor.height = 96;
        sensor.ramp = true;
        sensor.ramp_hot_pixels = 10;
        const Night night("few_hot", sensor, false);
        REQUIRE(night.sensor.warm.size() == 10);
        Sky sky;
        sky.stars = 0;
        sky.nebula = false;
        sky.gradient = false;
        const Image light = light_frame(night.sensor, sky, 0.5, 0.0, 601);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.dark_scale, report.dark_scale_error);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinRel(0.5, 0.01));
        CHECK(history_count(image, "(optimised over all 9216 samples, 10 above the threshold: "
                                   "too few to measure on their own)") == 1);
    }
    SECTION("a factor too uncertain: the dark as it is, with a warning") {
        Sensor sensor;
        sensor.width = 128;
        sensor.height = 128;
        sensor.strongest_warm = 0.006;
        const Night night("uncertain", sensor, false);
        Sky sky;
        sky.read_noise = 0.05;
        for (const double exposure : {0.5 * dark_time, dark_time, 0.0}) {
            const Image light = light_frame(night.sensor, sky, 0.5, exposure, 602);
            const auto [image, report] = night.calibrated(light);
            CAPTURE(exposure, report.dark_scale, report.dark_scale_error);
            CHECK(report.dark_scaling == DarkScaling::none);
            CHECK(report.dark_scale == 1.0);
            CHECK(report.dark_scale_error > 0.0);
            CHECK(history_count(image, "not scaled: the optimised factor ") == 1);
            REQUIRE(report.warnings.size() == 1);
            CHECK_THAT(report.warnings[0], ContainsSubstring("is too uncertain; the dark is "
                                                             "subtracted as it is"));
            if (exposure == dark_time) {
                CHECK_THAT(report.warnings[0], !ContainsSubstring("exposure"));
            } else if (exposure > 0.0) {
                CHECK_THAT(report.warnings[0],
                           ContainsSubstring("although its exposure (150 s) differs from that "
                                             "of the master dark (300 s): the dark current "
                                             "subtracted is wrong by their ratio"));
            } else {
                CHECK_THAT(report.warnings[0],
                           ContainsSubstring("though without its exposure time it cannot be "
                                             "checked whether the dark current subtracted is "
                                             "wrong by the ratio of the exposures"));
            }
        }
    }
}

namespace {

// Masters and a light of 64 x 64 pixels with dark current only at 20 isolated pixels, 8 pixels
// apart: current[n] at the n-th, a flat sky, and light_extra[n] added to the light there.
struct FewPixels {
    Image bias;
    Image dark;
    Image light;
    std::vector<std::size_t> places;
    CalibrationOptions options;

    FewPixels(const std::string& name, const std::vector<double>& current,
              const std::vector<double>& light_extra)
        : bias(64, 64, 1), dark(64, 64, 1), light(64, 64, 1) {
        for (std::size_t i = 0; i < 64 * 64; ++i) {
            bias.samples()[i] = 0.02F;
            dark.samples()[i] = 0.02F;
            light.samples()[i] = static_cast<float>(0.02 + 0.1);
        }
        for (std::size_t n = 0; n < current.size(); ++n) {
            const std::size_t i = (4 + 8 * (n / 8)) * 64 + 4 + 8 * (n % 8);
            places.push_back(i);
            dark.samples()[i] = static_cast<float>(0.02 + current[n]);
            light.samples()[i] = static_cast<float>(0.02 + 0.1 + current[n] + light_extra[n]);
        }
        const auto directory = starbench::test::fresh_directory("dark_optimisation_" + name);
        options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
        options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
        options.measure_noise = false;
        options.dark_scaling = DarkScaling::optimise;
    }

    [[nodiscard]] std::pair<Image, FrameCalibration> calibrated() const {
        Image image = light;
        const FrameCalibration report = CalibrationMasters(options).calibrate(image, "light");
        return {std::move(image), report};
    }
};

} // namespace

TEST_CASE("Dark optimisation is not decided by one pixel of much stronger dark current",
          "[calibration][dark_optimisation]") {
    // 19 warm pixels of dark current 1 to 19 units and one of 1000, the true factor 1; at the
    // strongest a star or a cosmic ray adds another 1000 units to the light. That pixel would
    // carry more than half the weight of the start and of the least squares: 2.01 +- 0.006.
    constexpr double unit = 1e-4;
    std::vector<double> current;
    std::vector<double> extra;
    for (int n = 1; n <= 19; ++n) {
        current.push_back(unit * n);
        extra.push_back(0.0);
    }
    current.push_back(unit * 1000.0);
    SECTION("contaminated: the factor of the other 19") {
        extra.push_back(unit * 1000.0);
        const FewPixels pixels("leverage", current, extra);
        const auto [image, report] = pixels.calibrated();
        CAPTURE(report.dark_scale, report.dark_scale_error, report.warnings);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinAbs(1.0, 1e-3));
    }
    SECTION("not contaminated, but the 19 noisy: the error is theirs, not the leverage's") {
        // Noise of half a unit at the 19 and 1.5 units at the strongest, which the rejection
        // keeps: the classic standard error, which the strongest pixel decides alone, is 15
        // times smaller than the error of the slope without it.
        for (std::size_t n = 0; n < 19; ++n) {
            extra[n] = 0.5 * unit * static_cast<double>(static_cast<int>((7 * (n + 1)) % 3) - 1);
        }
        extra.push_back(1.5 * unit);
        const FewPixels pixels("leverage_error", current, extra);
        const auto [image, report] = pixels.calibrated();
        const auto [plain, plain_error] = plain_slope(pixels.light, pixels.bias, pixels.dark, 3.0);
        CAPTURE(report.dark_scale, report.dark_scale_error, plain, plain_error);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinAbs(1.0, 0.01));
        CHECK(report.dark_scale_error > 10.0 * plain_error);
        CHECK_THAT(report.dark_scale_error, WithinRel(0.0068, 0.05));
    }
}

TEST_CASE("Dark optimisation measures a colour light against its own colour without a pattern "
          "in the masters",
          "[calibration][dark_optimisation]") {
    // Masters of one channel that record no CFA pattern, and an RGGB light whose sky is 2 units
    // brighter in red than in green and blue; 12 red warm pixels of 1 unit of dark current and
    // 12 blue ones of 2, the true factor 1. Against the pixels next to them, which are of other
    // colours, the red ones would have a residual of 3 units in the light and the blue ones 1: a
    // slope below 0, so 0. Against those of their own colour, 2 pixels away, 1 and 2.
    constexpr double unit = 1e-3;
    Image bias(64, 64, 1);
    Image dark(64, 64, 1);
    Image light(64, 64, 1);
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            const std::size_t i = y * 64 + x;
            const bool red = x % 2 == 0 && y % 2 == 0;
            bias.samples()[i] = 0.02F;
            dark.samples()[i] = 0.02F;
            light.samples()[i] = static_cast<float>(0.02 + 0.1 + (red ? 2.0 * unit : 0.0));
        }
    }
    for (std::size_t n = 0; n < 24; ++n) {
        // Red places (even x and y) and blue ones (odd x and y), far apart.
        const bool red = n < 12;
        const std::size_t cell = n % 12;
        const std::size_t x = 16 * (cell % 4) + (red ? 4 : 13);
        const std::size_t y = 20 * (cell / 4) + (red ? 4 : 13);
        const double current = (red ? 1.0 : 2.0) * unit;
        dark.samples()[y * 64 + x] = static_cast<float>(0.02 + current);
        light.samples()[y * 64 + x] += static_cast<float>(current);
    }
    light.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    const auto directory = starbench::test::fresh_directory("dark_optimisation_cfa_light");
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.measure_noise = false;
    options.dark_scaling = DarkScaling::optimise;
    Image image = light;
    const FrameCalibration report = CalibrationMasters(options).calibrate(image, "light");
    CAPTURE(report.dark_scale, report.dark_scale_error, report.warnings);
    REQUIRE(report.cfa_pattern);
    CHECK(report.dark_scaling == DarkScaling::optimise);
    CHECK_THAT(report.dark_scale, WithinAbs(1.0, 1e-3));
    // The same light without its pattern is measured against the pixels next to it.
    Image plain = light;
    plain.metadata().keywords.clear();
    const FrameCalibration plain_report = CalibrationMasters(options).calibrate(plain, "light");
    CHECK(plain_report.dark_scale_error < 1e-3);
    CHECK(plain_report.dark_scale < 0.5);
}

TEST_CASE("Dark optimisation takes a factor with too few usable samples as too uncertain",
          "[calibration][dark_optimisation]") {
    // Too few pixels of strong dark current: the slope over all 4 samples of the frame, of which
    // the light has 2 finite ones. Their slope, 0.8, has no residual left to give its error.
    Image bias(4, 1, 1);
    Image dark(4, 1, 1);
    Image light(4, 1, 1);
    const std::array<double, 4> current{0.0, 0.001, 0.002, 0.003};
    const std::array<double, 4> values{0.0001, 0.0009, std::nan(""), std::nan("")};
    for (std::size_t i = 0; i < 4; ++i) {
        bias.samples()[i] = 0.02F;
        dark.samples()[i] = static_cast<float>(0.02 + current.at(i));
        light.samples()[i] = static_cast<float>(0.02 + values.at(i));
    }
    starbench::test::set_keyword(dark, "EXPTIME", 300.0);
    starbench::test::set_keyword(light, "EXPTIME", 150.0);
    const auto directory = starbench::test::fresh_directory("dark_optimisation_unknown_error");
    CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.measure_noise = false;
    options.dark_scaling = DarkScaling::optimise;
    Image image = light;
    const FrameCalibration report = CalibrationMasters(options).calibrate(image, "light");
    CAPTURE(report.dark_scale, report.dark_scale_error, report.warnings);
    CHECK(report.dark_scaling == DarkScaling::none);
    CHECK(report.dark_scale == 1.0);
    CHECK(std::isnan(report.dark_scale_error));
    REQUIRE(report.warnings.size() == 1);
    CHECK_THAT(report.warnings[0],
               ContainsSubstring("the optimised factor of the master dark, 0.8, is too uncertain: "
                                 "2 usable samples are too few to estimate it; the dark is "
                                 "subtracted as it is, although its exposure (150 s) differs from "
                                 "that of the master dark (300 s)"));
    // The HISTORY names the reason and the samples the fit could use.
    CHECK(history_count(image,
                        "not scaled: the optimised factor 0.8 is too uncertain: too few "
                        "usable samples (2 of 4 samples usable, 0 above the threshold") == 1);
}

TEST_CASE("Dark optimisation takes a factor that one sample or two decide as too uncertain",
          "[calibration][dark_optimisation]") {
    // Isolated warm pixels whose residuals lie exactly on the line r = 2 d - 1 (in units), the
    // contamination at the strongest giving a factor of 2 with no residual left: without enough
    // pixels of dark current that differs from the median, or with one pixel that alone gives
    // the dark current its spread, the factor has no support and its error is not known.
    constexpr double unit = 1.0 / 1024.0;
    const auto check_unsupported = [](const FrameCalibration& report, const std::string& reason) {
        CAPTURE(report.dark_scale, report.dark_scale_error, report.warnings);
        CHECK(report.dark_scaling == DarkScaling::none);
        CHECK(report.dark_scale == 1.0);
        CHECK(std::isnan(report.dark_scale_error));
        REQUIRE(report.warnings.size() == 1);
        CHECK_THAT(report.warnings[0], ContainsSubstring(reason));
    };
    SECTION("16 pixels, the last of leverage 1") {
        std::vector<double> current(16, unit);
        std::vector<double> extra(16, 0.0);
        current.back() = 2.0 * unit;
        extra.back() = unit;
        const FewPixels pixels("one_of_leverage", current, extra);
        const auto [image, report] = pixels.calibrated();
        check_unsupported(report, "the optimised factor of the master dark, 2, is too uncertain: "
                                  "the dark current varies too little among its 16 usable "
                                  "samples; the dark is subtracted as it is");
        CHECK(history_count(image, "not scaled: the optimised factor 2 is too uncertain: the dark "
                                   "current varies too little among the usable samples (16 of "
                                   "16 samples usable)") == 1);
    }
    SECTION("20 pixels, 18 of one dark current and 2 of another") {
        std::vector<double> current(20, unit);
        std::vector<double> extra(20, 0.0);
        for (std::size_t n = 18; n < 20; ++n) {
            current[n] = 2.0 * unit;
            extra[n] = unit;
        }
        const FewPixels pixels("two_of_twenty", current, extra);
        const auto [image, report] = pixels.calibrated();
        check_unsupported(report, "is too uncertain: the dark current varies too little among its "
                                  "20 usable samples");
    }
    SECTION("19 pixels of dark current that all differ: too few") {
        std::vector<double> current;
        for (int n = 1; n <= 19; ++n) {
            current.push_back(unit * n);
        }
        const FewPixels pixels("nineteen", current, std::vector<double>(19, 0.0));
        const auto [image, report] = pixels.calibrated();
        check_unsupported(report, "the optimised factor of the master dark, 1, is too uncertain: "
                                  "19 usable samples are too few to estimate it");
        CHECK(history_count(image, "is too uncertain: too few usable samples (19 of 19 samples "
                                   "usable)") == 1);
    }
    SECTION("20 such pixels are enough") {
        std::vector<double> current;
        for (int n = 1; n <= 20; ++n) {
            current.push_back(unit * n);
        }
        const FewPixels pixels("twenty", current, std::vector<double>(20, 0.0));
        const auto [image, report] = pixels.calibrated();
        CAPTURE(report.dark_scale, report.dark_scale_error, report.warnings);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinAbs(1.0, 1e-3));
        CHECK(report.warnings.empty());
    }
    SECTION("all samples, one of leverage 1") {
        // Too few warm pixels: the slope over all 32 samples, 31 of no dark current. The one
        // warm pixel decides the slope alone.
        Image bias(8, 4, 1);
        Image dark(8, 4, 1);
        Image light(8, 4, 1);
        for (std::size_t i = 0; i < 32; ++i) {
            bias.samples()[i] = 0.25F;
            dark.samples()[i] = 0.25F;
            light.samples()[i] = 0.5F;
        }
        dark.samples()[13] += static_cast<float>(unit);
        light.samples()[13] += static_cast<float>(2.0 * unit);
        const auto directory = starbench::test::fresh_directory("dark_optimisation_one_of_all");
        CalibrationOptions options;
        options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
        options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
        options.measure_noise = false;
        options.dark_scaling = DarkScaling::optimise;
        Image image = light;
        const FrameCalibration report = CalibrationMasters(options).calibrate(image, "light");
        check_unsupported(report, "the optimised factor of the master dark, 2, is too uncertain: "
                                  "the dark current varies too little among its 32 usable "
                                  "samples");
    }
    SECTION("all samples, four of equal dark current") {
        Image bias(4, 1, 1);
        Image dark(4, 1, 1);
        Image light(4, 1, 1);
        for (std::size_t i = 0; i < 4; ++i) {
            bias.samples()[i] = 0.25F;
            dark.samples()[i] = static_cast<float>(0.25 + unit);
            light.samples()[i] = static_cast<float>(0.5 + unit * static_cast<double>(i + 1));
        }
        const auto directory = starbench::test::fresh_directory("dark_optimisation_four_equal");
        CalibrationOptions options;
        options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
        options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
        options.measure_noise = false;
        options.dark_scaling = DarkScaling::optimise;
        Image image = light;
        const FrameCalibration report = CalibrationMasters(options).calibrate(image, "light");
        check_unsupported(report, "the optimised factor of the master dark, 1, is too uncertain: "
                                  "the dark current varies too little among its 4 usable "
                                  "samples");
        CHECK(history_count(image, "not scaled: the optimised factor 1 is too uncertain: the dark "
                                   "current varies too little among the usable samples (4 of 4 "
                                   "samples usable") == 1);
    }
}

TEST_CASE(
    "Automatic dark optimisation subtracts a dark that fits as it is and optimises the others",
    "[calibration][dark_optimisation]") {
    Sensor sensor;
    sensor.width = 256;
    sensor.height = 256;
    Night night("automatic", sensor);
    night.options.dark_scaling = DarkScaling::automatic;
    Sky sky;
    sky.stars = 300;

    SECTION("a dark of the light's exposure fits it: subtracted as it is, its factor measured") {
        const Image light = light_frame(night.sensor, sky, 1.0, dark_time, 900);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.measured_dark_scale, report.measured_dark_scale_error);
        REQUIRE(report.dark_fits.has_value());
        CHECK(*report.dark_fits);
        CHECK_FALSE(report.dark_fits_given);
        CHECK(report.dark_scaling == DarkScaling::none);
        CHECK(report.dark_scale == 1.0);
        CHECK_THAT(report.measured_dark_scale, WithinAbs(1.0, 0.03));
        CHECK(report.warnings.empty());
        CHECK(history_count(image, "not scaled: it fits the light by the headers") == 1);
        // The same as Never, but for the rounding of the dark current subtracted apart from
        // the bias.
        Night never = night;
        never.options.dark_scaling = DarkScaling::none;
        const Image as_it_is = never.calibrated(light).first;
        double largest = 0.0;
        for (std::size_t i = 0; i < image.samples().size(); ++i) {
            largest = std::max(
                largest, std::abs(double{image.samples()[i]} - double{as_it_is.samples()[i]}));
        }
        CHECK(largest < 1e-6);
    }
    SECTION("a dark that fits by its header, but whose dark current does not: a warning") {
        // The light's exposure says the dark fits; its dark current is 0.6 of the dark's (as
        // from a warmer dark).
        const Image light = light_frame(night.sensor, sky, 0.6, dark_time, 901);
        const auto [image, report] = night.calibrated(light);
        CAPTURE(report.measured_dark_scale, report.measured_dark_scale_error);
        CHECK(report.dark_scale == 1.0);
        CHECK_THAT(report.measured_dark_scale, WithinAbs(0.6, 0.03));
        REQUIRE(report.warnings.size() == 1);
        CHECK_THAT(report.warnings.front(),
                   ContainsSubstring("the master dark fits it by the headers, but the factor of "
                                     "its dark current measures"));
        CHECK_THAT(report.warnings.front(), ContainsSubstring("clearly not 1"));
        // Given by the caller (the assignment of masters), it names that.
        Night given = night;
        given.options.dark_fits = true;
        const auto [given_image, given_report] = given.calibrated(light);
        CHECK(given_report.dark_fits_given);
        REQUIRE(given_report.warnings.size() == 1);
        CHECK_THAT(given_report.warnings.front(),
                   ContainsSubstring("fits it by the assignment of masters"));
        CHECK(given_image.width() == image.width());
    }
    SECTION("a dark of another exposure does not fit: optimised as Always does") {
        const Image light = light_frame(night.sensor, sky, 0.5, 0.5 * dark_time, 902);
        const auto [image, report] = night.calibrated(light);
        REQUIRE(report.dark_fits.has_value());
        CHECK_FALSE(*report.dark_fits);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK_THAT(report.dark_scale, WithinRel(0.5, 0.03));
        CHECK(report.warnings.empty());
        Night always = night;
        always.options.dark_scaling = DarkScaling::optimise;
        const auto [always_image, always_report] = always.calibrated(light);
        CHECK(always_report.dark_scale == report.dark_scale);
        CHECK(starbench::test::identical(image, always_image));
        // The caller's word decides over the headers.
        Night told = night;
        told.options.dark_fits = true;
        const auto [told_image, told_report] = told.calibrated(light);
        CHECK(told_report.dark_scaling == DarkScaling::none);
        CHECK(told_report.dark_scale == 1.0);
    }
}

#ifdef STARBENCH_TEST_XISF
namespace {

// A grey image as an XISF file written with libXISF (as other programs write them): Float32
// samples of 0 to 1, the image type and one property of the exposure, no keyword.
std::filesystem::path save_xisf(const Image& image, const std::filesystem::path& path,
                                LibXISF::Image::Type type, const char* property, double seconds) {
    REQUIRE(image.channels() == 1);
    LibXISF::Image file(image.width(), image.height(), 1, LibXISF::Image::Float32,
                        LibXISF::Image::Gray);
    std::memcpy(file.imageData(), image.samples().data(), image.samples().size() * sizeof(float));
    file.setImageType(type);
    file.addProperty(LibXISF::Property(property, seconds));
    LibXISF::XISFWriter writer;
    writer.writeImage(file);
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    writer.save(stream);
    stream.close();
    REQUIRE(stream.good());
    return path;
}

} // namespace

TEST_CASE("Automatic dark optimisation reads the exposures of XISF masters and lights from "
          "their properties",
          "[calibration][dark_optimisation][xisf]") {
    Sensor sensor;
    sensor.width = 128;
    sensor.height = 128;
    Night night("xisf_properties", sensor);
    night.options.dark_scaling = DarkScaling::automatic;
    const auto directory = starbench::test::fresh_directory("dark_optimisation_xisf_files");
    Image dark = night.dark;
    dark.metadata().keywords.clear();
    // A light as cameras write it: its exposure as Instrument:ExposureTime.
    Image light = light_frame(night.sensor, Sky{}, 1.0, dark_time, 910);
    light.metadata().keywords.clear();
    const auto light_path = save_xisf(light, directory / "light.xisf", LibXISF::Image::Light,
                                      "Instrument:ExposureTime", dark_time);
    const auto calibrated = [&](const Night& with) {
        Image image = starbench::load_image(light_path);
        const FrameCalibration report = CalibrationMasters(with.options).calibrate(image, "light");
        return std::pair{image, report};
    };

    SECTION("the master gives the exposure of its frames as Instrument:FrameExposureTime") {
        night.options.master_dark =
            save_xisf(dark, directory / "dark.xisf", LibXISF::Image::MasterDark,
                      "Instrument:FrameExposureTime", dark_time);
        const auto [image, report] = calibrated(night);
        REQUIRE(report.dark_fits.has_value());
        CHECK(*report.dark_fits);
        CHECK(report.dark_scaling == DarkScaling::none);
        CHECK(report.dark_scale == 1.0);
        CHECK(report.warnings.empty());
        CHECK(history_count(image, "not scaled: it fits the light by the headers") == 1);
    }
    SECTION("the master gives only its total as Instrument:ExposureTime: optimised") {
        night.options.master_dark =
            save_xisf(dark, directory / "dark.xisf", LibXISF::Image::MasterDark,
                      "Instrument:ExposureTime", 20 * dark_time);
        const auto [image, report] = calibrated(night);
        REQUIRE(report.dark_fits.has_value());
        CHECK_FALSE(*report.dark_fits);
        CHECK(report.dark_scaling == DarkScaling::optimise);
        CHECK(image.width() == light.width());
    }
}
#endif

TEST_CASE("A master dark fits a light by exposure, temperature and gain",
          "[calibration][dark_optimisation]") {
    Image light(4, 4, 1);
    Image dark(4, 4, 1);
    starbench::test::set_keyword(light, "EXPTIME", 300.0);
    starbench::test::set_keyword(dark, "EXPTIME", 302.0);
    CHECK(starbench::dark_fits_light(light.metadata(), dark.metadata()));
    starbench::test::set_keyword(dark, "EXPTIME", 310.0);
    CHECK_FALSE(starbench::dark_fits_light(light.metadata(), dark.metadata()));
    starbench::test::set_keyword(dark, "EXPTIME", 300.0);
    starbench::test::set_keyword(dark, "CCD-TEMP", -10.0);
    starbench::test::set_keyword(light, "CCD-TEMP", -9.5);
    CHECK(starbench::dark_fits_light(light.metadata(), dark.metadata()));
    starbench::test::set_keyword(light, "CCD-TEMP", -5.0);
    CHECK_FALSE(starbench::dark_fits_light(light.metadata(), dark.metadata()));
    starbench::test::set_keyword(light, "CCD-TEMP", -10.0);
    starbench::test::set_keyword(dark, "GAIN", 100.0);
    starbench::test::set_keyword(light, "GAIN", 101.0);
    CHECK_FALSE(starbench::dark_fits_light(light.metadata(), dark.metadata()));
    // Without an exposure nothing fits.
    const Image bare(4, 4, 1);
    CHECK_FALSE(starbench::dark_fits_light(light.metadata(), bare.metadata()));
}

TEST_CASE("A measured factor of the dark current differs clearly from 1 beyond three standard "
          "errors and 0.1",
          "[calibration][dark_optimisation]") {
    using starbench::dark_scale_differs_clearly;
    CHECK(dark_scale_differs_clearly(0.6, 0.01));
    CHECK(dark_scale_differs_clearly(1.5, 0.1));
    // Within three standard errors.
    CHECK_FALSE(dark_scale_differs_clearly(0.6, 0.2));
    // Significant, but within 0.1.
    CHECK_FALSE(dark_scale_differs_clearly(0.95, 0.001));
    CHECK_FALSE(dark_scale_differs_clearly(1.09, 0.001));
    CHECK(dark_scale_differs_clearly(1.11, 0.001));
    // Without a finite error or factor.
    CHECK_FALSE(dark_scale_differs_clearly(0.5, std::nan("")));
    CHECK_FALSE(dark_scale_differs_clearly(std::nan(""), 0.01));
}
