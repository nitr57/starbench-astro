// SPDX-License-Identifier: GPL-3.0-or-later

// linear_fit. Test images are a synthetic field F (a background with a gentle gradient, a
// nebula and stars), the image T = (F - a) / b and the reference R = F plus Gaussian noise, so
// that the fit must find a and b again. (Noise in T would flatten the slope of any fit of R on
// T by var(T) / (var(T) + noise^2), which is not what these tests measure.) Outliers that only
// the reference has (stars of another filter, a satellite trail) must hardly move the fit, where
// they move the least-squares line far. Small hand-made images check which pairs the limits let
// in, with lines through exactly collinear points whose fit is known without error.

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/document.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/reference_fit.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ChannelLinearFit;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LinearFitResult;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;

namespace {

const Process& linear_fit() {
    const Process* process = starbench::find_process("linear_fit");
    REQUIRE(process != nullptr);
    return *process;
}

/// A reference field: background 0.05 with a gradient, a nebula and stars of up to 0.8,
/// different in each channel.
Image field(std::size_t width, std::size_t height, std::size_t channels, unsigned seed = 1) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    struct Star {
        double x, y, peak;
    };
    std::vector<Star> stars;
    for (int s = 0; s < 40; ++s) {
        stars.push_back({uniform(generator) * static_cast<double>(width),
                         uniform(generator) * static_cast<double>(height),
                         0.1 + 0.7 * uniform(generator)});
    }
    for (std::size_t c = 0; c < channels; ++c) {
        const double tint = 1.0 + 0.2 * static_cast<double>(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double u = static_cast<double>(x) / static_cast<double>(width);
                const double v = static_cast<double>(y) / static_cast<double>(height);
                double value =
                    0.05 + 0.02 * u +
                    0.25 / tint *
                        std::exp(-((u - 0.5) * (u - 0.5) + (v - 0.45) * (v - 0.45)) / 0.03);
                for (const Star& star : stars) {
                    const double dx = static_cast<double>(x) - star.x;
                    const double dy = static_cast<double>(y) - star.y;
                    value += star.peak * std::exp(-(dx * dx + dy * dy) / 4.0);
                }
                image.at(x, y, c) = static_cast<float>(std::min(value, 0.85));
            }
        }
    }
    return image;
}

/// The image (field - offset) / scale of each channel.
Image target_of(const Image& field, const std::vector<double>& offsets,
                const std::vector<double>& scales) {
    Image image = field;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (float& sample : image.plane(c)) {
            sample = static_cast<float>((static_cast<double>(sample) - offsets[c]) / scales[c]);
        }
    }
    return image;
}

/// The field plus Gaussian noise.
Image noisy(const Image& field, double noise, unsigned seed = 2) {
    Image image = field;
    std::mt19937 generator(seed);
    std::normal_distribution<double> gaussian(0.0, noise);
    for (float& sample : image.samples()) {
        sample = static_cast<float>(static_cast<double>(sample) + gaussian(generator));
    }
    return image;
}

/// A context whose images are those of the map.
ExecutionContext with_images(const std::map<std::string, Image>& images) {
    ExecutionContext context;
    context.images = [&images](std::string_view name) -> std::shared_ptr<const Image> {
        const auto found = images.find(std::string(name));
        if (found == images.end()) {
            throw ProcessError("no image " + std::string(name));
        }
        return std::make_shared<const Image>(found->second);
    };
    return context;
}

ParameterSet fit_to(const std::string& reference, double low = 0.0, double high = 0.92) {
    ParameterSet set = linear_fit().default_parameters();
    set.set("reference", reference);
    set.set("low_limit", low);
    set.set("high_limit", high);
    return set;
}

bool identical_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    const auto x = a.samples();
    const auto y = b.samples();
    return std::memcmp(x.data(), y.data(), x.size_bytes()) == 0;
}

/// Whether the samples have the same bits, NaN matching any NaN (whose payload the device need
/// not keep), as the GPU tests of the other processes compare.
bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    const auto x = a.samples();
    const auto y = b.samples();
    for (std::size_t i = 0; i < x.size(); ++i) {
        if (!(std::isnan(x[i]) && std::isnan(y[i])) &&
            std::memcmp(&x[i], &y[i], sizeof(float)) != 0) {
            return false;
        }
    }
    return true;
}

/// A one-row image of the samples.
Image row(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    std::copy(samples.begin(), samples.end(), image.plane(0).begin());
    return image;
}

} // namespace

TEST_CASE("linear_fit is declared as a process that reads a reference image", "[linear_fit]") {
    const starbench::ProcessDeclaration& declaration = linear_fit().declaration();
    CHECK(declaration.uses_images);
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    REQUIRE(declaration.gpu);
    CHECK(declaration.gpu->tolerance == 0.0);
    const ParameterSet defaults = linear_fit().default_parameters();
    CHECK(defaults.real("low_limit") == 0.0);
    CHECK(defaults.real("high_limit") == 0.92);
    CHECK_FALSE(defaults.boolean("clip"));
    CHECK(linear_fit().images_read(defaults) == std::vector<std::string>{""});
    CHECK(linear_fit().images_read(fit_to("Ha")) == std::vector<std::string>{"Ha"});
    ParameterSet given = fit_to("Ha");
    given.set("functions", std::string("given"));
    CHECK(linear_fit().images_read(given).empty());
    CHECK_FALSE(linear_fit().needs_images(given));
    // Other processes read no images.
    CHECK(starbench::find_process("invert")
              ->images_read(starbench::find_process("invert")->default_parameters())
              .empty());
}

TEST_CASE("linear_fit brings the image back to the reference's levels", "[linear_fit]") {
    const std::size_t channels = GENERATE(1U, 3U);
    CAPTURE(channels);
    const Image clean = field(160, 120, channels);
    const std::vector<double> offsets{0.012, -0.004, 0.02};
    const std::vector<double> scales{2.5, 0.8, 3.7};
    const double noise = 0.001;
    const Image image = target_of(clean, offsets, scales);
    const Image reference = noisy(clean, noise);

    const LinearFitResult fit = starbench::fit_linear(image, reference, 0.0, 0.92);
    REQUIRE(fit.channels.size() == channels);
    for (std::size_t c = 0; c < channels; ++c) {
        CAPTURE(c);
        const ChannelLinearFit& line = fit.channels[c];
        CAPTURE(line.scale - scales[c], line.offset - offsets[c]);
        // Over about 19000 pairs with noise 0.001 the slope is known to a few 1e-4 of itself
        // and the offset to a few 1e-5.
        CHECK_THAT(line.scale, WithinAbs(scales[c], 1e-3 * scales[c]));
        CHECK_THAT(line.offset, WithinAbs(offsets[c], 1e-4));
        // The mean absolute deviation of Gaussian noise is sqrt(2 / pi) sigma.
        CHECK_THAT(line.deviation,
                   WithinAbs(std::sqrt(2.0 / std::numbers::pi) * noise, 0.05 * noise));
        CHECK(line.pixels == 160 * 120);
        CHECK(line.pairs > line.pixels * 9 / 10);
    }

    // Applied, the image takes the reference's levels within the noise.
    std::map<std::string, Image> images{{"R", reference}};
    Image result = image;
    std::vector<std::string> messages;
    std::any found;
    ExecutionContext context = with_images(images);
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    context.findings = [&](const std::any& findings) { found = findings; };
    linear_fit().apply(result, fit_to("R"), context);
    for (std::size_t c = 0; c < channels; ++c) {
        double sum = 0.0;
        for (std::size_t i = 0; i < result.plane_size(); ++i) {
            sum += std::abs(static_cast<double>(result.plane(c)[i]) - reference.plane(c)[i]);
        }
        CHECK(sum / static_cast<double>(result.plane_size()) < 1.2 * noise);
        // Each sample is a + b x of the fitted line, rounded once.
        const ChannelLinearFit& line = fit.channels[c];
        CHECK(result.plane(c)[100] ==
              static_cast<float>(static_cast<double>(image.plane(c)[100]) * line.scale +
                                 line.offset));
    }
    // The lines go to the messages and the findings.
    REQUIRE(messages.size() == channels + 1);
    CHECK_THAT(messages[0], ContainsSubstring("fitted to R") && ContainsSubstring("0.92"));
    CHECK_THAT(messages[1], ContainsSubstring("mean absolute deviation") &&
                                ContainsSubstring("% of the pixels"));
    using Findings = std::shared_ptr<const LinearFitResult>;
    REQUIRE(std::any_cast<Findings>(&found) != nullptr);
    const LinearFitResult& reported = *std::any_cast<Findings>(found);
    CHECK(reported.reference == "R");
    REQUIRE(reported.channels.size() == channels);
    for (std::size_t c = 0; c < channels; ++c) {
        CHECK(reported.channels[c].scale == fit.channels[c].scale);
        CHECK(reported.channels[c].offset == fit.channels[c].offset);
    }
}

TEST_CASE("linear_fit is hardly pulled by pairs that only the reference explains", "[linear_fit]") {
    // A mono field with outliers in the reference only: stars of another filter on 3 % of the
    // pixels, and a satellite trail of 0.6.
    const Image clean = field(200, 150, 1, 7);
    const double offset = 0.01;
    const double scale = 2.0;
    const Image image = target_of(clean, {offset}, {scale});
    Image reference = noisy(clean, 0.0005, 8);
    std::mt19937 generator(9);
    std::uniform_int_distribution<std::size_t> pixel(0, image.plane_size() - 1);
    std::uniform_real_distribution<double> brightness(0.2, 0.6);
    for (int s = 0; s < 900; ++s) {
        float& sample = reference.plane(0)[pixel(generator)];
        sample = static_cast<float>(static_cast<double>(sample) + brightness(generator));
    }
    for (std::size_t x = 0; x < reference.width(); ++x) {
        const std::size_t y = 20 + x / 3;
        reference.at(x, y) = 0.6F;
        reference.at(x, y + 1) = 0.6F;
    }
    const LinearFitResult fit = starbench::fit_linear(image, reference, 0.0, 0.92);
    const ChannelLinearFit& line = fit.channels[0];
    const double fit_error = std::abs(line.scale - scale);
    const double least_squares_error = std::abs(line.least_squares_scale - scale);
    CAPTURE(line.scale, line.offset, line.least_squares_scale, line.least_squares_offset);
    CHECK(fit_error < 1e-3 * scale);
    CHECK_THAT(line.offset, WithinAbs(offset, 2e-4));
    // The least-squares line of the same pairs is far off.
    // (Measured: 1.5e-4 against 0.031 for the slope, 2e-5 against 0.016 for the offset.)
    CHECK(least_squares_error > 0.01 * scale);
    CHECK(least_squares_error > 50.0 * fit_error);
    CHECK(std::abs(line.least_squares_offset - offset) > 0.01);
}

TEST_CASE("linear_fit fits only the pairs whose samples both lie between the limits",
          "[linear_fit]") {
    // Three pairs on y = 0.1 + 2 x, and pairs that would move the line if they were fitted:
    // a sample of either image exactly at a limit, beyond it, NaN or infinite.
    const double low = 0.05;
    const double high = 0.9;
    const std::vector<float> x{0.1F,
                               0.2F,
                               0.3F,
                               0.05F,
                               0.4F,
                               0.2F,
                               0.95F,
                               0.3F,
                               std::numeric_limits<float>::quiet_NaN(),
                               0.25F,
                               std::numeric_limits<float>::infinity(),
                               0.33F};
    std::vector<float> y(x.size());
    for (std::size_t i = 0; i < 3; ++i) {
        y[i] = static_cast<float>(0.1 + 2.0 * static_cast<double>(x[i]));
    }
    y[3] = 0.5F;                                     // x at the low limit
    y[4] = 0.9F;                                     // y at the high limit
    y[5] = 0.05F;                                    // y at the low limit
    y[6] = 0.5F;                                     // x beyond the high limit
    y[7] = 0.01F;                                    // y below the low limit
    y[8] = 0.5F;                                     // x NaN
    y[9] = std::numeric_limits<float>::quiet_NaN();  // y NaN
    y[10] = 0.5F;                                    // x infinite
    y[11] = -std::numeric_limits<float>::infinity(); // y infinite
    const LinearFitResult fit = starbench::fit_linear(row(x), row(y), low, high);
    const ChannelLinearFit& line = fit.channels[0];
    CHECK(line.pairs == 3);
    CHECK(line.pixels == x.size());
    // The three points lie on one line (within the rounding of y to float).
    CHECK_THAT(line.scale, WithinAbs(2.0, 1e-6));
    CHECK_THAT(line.offset, WithinAbs(0.1, 1e-6));
    CHECK(line.deviation < 1e-7);

    // Just inside the limits, the pairs count.
    std::vector<float> x_inside = x;
    std::vector<float> y_inside = y;
    x_inside[3] = std::nextafter(0.05F, 1.0F);
    y_inside[3] = static_cast<float>(0.1 + 2.0 * static_cast<double>(x_inside[3]));
    y_inside[4] = std::nextafter(0.9F, 0.0F);
    x_inside[4] = static_cast<float>((static_cast<double>(y_inside[4]) - 0.1) / 2.0);
    const LinearFitResult inside = starbench::fit_linear(row(x_inside), row(y_inside), low, high);
    CHECK(inside.channels[0].pairs == 5);
    // The limits are rounded to float: a sample that shows 0.92 is at the limit 0.92, although
    // float(0.92) lies below the double 0.92.
    const LinearFitResult limit = starbench::fit_linear(
        row({0.1F, 0.2F, 0.3F, 0.92F, 0.4F}), row({0.3F, 0.5F, 0.7F, 0.5F, 0.92F}), 0.0, 0.92);
    CHECK(limit.channels[0].pairs == 3);
}

TEST_CASE("linear_fit refuses what it cannot fit, with what to do", "[linear_fit]") {
    const Image reference = field(40, 30, 3);
    const Image image = target_of(reference, {0.0, 0.0, 0.0}, {2.0, 2.0, 2.0});

    // Other sizes and other numbers of channels.
    CHECK_THROWS_WITH(starbench::fit_linear(image, field(41, 30, 3), 0.0, 0.92),
                      ContainsSubstring("41 x 30 pixels") && ContainsSubstring("40 x 30") &&
                          ContainsSubstring("Register"));
    CHECK_THROWS_WITH(starbench::fit_linear(image, field(40, 30, 1), 0.0, 0.92),
                      ContainsSubstring("1 channel and the image 3 channels") &&
                          ContainsSubstring("split"));
    CHECK_THROWS_WITH(starbench::fit_linear(image, field(40, 30, 2), 0.0, 0.92),
                      ContainsSubstring("2 channels and the image 3 channels"));
    CHECK_THROWS_WITH(starbench::fit_linear_to_channel(image, 3, 0.0, 0.92),
                      ContainsSubstring("no channel 4"));
    ParameterSet own_blue = linear_fit().default_parameters();
    own_blue.set("fit_to", std::string("blue"));
    CHECK_THAT(*linear_fit().check_for(own_blue, {40, 30, 2}),
               ContainsSubstring("no blue channel"));
    CHECK_FALSE(linear_fit().check_for(own_blue, {40, 30, 1}));

    // Fewer than three pairs within the limits.
    CHECK_THROWS_WITH(
        starbench::fit_linear(row({0.1F, 0.2F, 0.95F}), row({0.3F, 0.5F, 0.5F}), 0.0, 0.92),
        ContainsSubstring("2 pairs") && ContainsSubstring("at least 3"));
    CHECK_THROWS_WITH(
        starbench::fit_linear(row({0.0F, 0.0F, 1.0F}), row({0.3F, 0.5F, 0.5F}), 0.0, 0.92),
        ContainsSubstring("0 pairs"));
    // The same sample of the image in every pair.
    CHECK_THROWS_WITH(
        starbench::fit_linear(row({0.2F, 0.2F, 0.2F}), row({0.3F, 0.5F, 0.4F}), 0.0, 0.92),
        ContainsSubstring("same value"));

    // Limits in the wrong order, as parameters and as arguments.
    ParameterSet crossed = fit_to("R", 0.5, 0.5);
    CHECK_THAT(*linear_fit().check(crossed), ContainsSubstring("must be below High limit"));
    CHECK_THROWS_AS(starbench::fit_linear(image, reference, 0.6, 0.5), ProcessError);

    // Through the process: the reference by its name, a missing one, none chosen, none given.
    std::map<std::string, Image> images{{"Small", field(20, 30, 3)}, {"R", reference}};
    const ExecutionContext context = with_images(images);
    Image copy = image;
    CHECK_THROWS_WITH(linear_fit().apply(copy, fit_to("Small"), context),
                      ContainsSubstring("the reference image Small is 20 x 30 pixels"));
    CHECK_THROWS_WITH(linear_fit().apply(copy, fit_to("Missing"), context),
                      ContainsSubstring("no image Missing"));
    CHECK_THROWS_WITH(linear_fit().apply(copy, linear_fit().default_parameters(), context),
                      ContainsSubstring("choose the reference image"));
    CHECK_THROWS_WITH(linear_fit().apply(copy, fit_to("R")),
                      ContainsSubstring("read another image (R)") &&
                          ContainsSubstring("starbench-cli apply"));
    CHECK(identical_samples(copy, image));
}

TEST_CASE("linear_fit applies given functions without a reference", "[linear_fit]") {
    Image image(4, 1, 3);
    const std::vector<float> samples{0.1F, 0.5F, std::numeric_limits<float>::quiet_NaN(), -0.2F,
                                     0.2F, 0.4F, std::numeric_limits<float>::infinity(),  0.0F,
                                     0.3F, 0.6F, std::numeric_limits<float>::quiet_NaN(), -0.0F};
    std::copy(samples.begin(), samples.end(), image.samples().begin());
    ParameterSet given = linear_fit().default_parameters();
    given.set("functions", std::string("given"));
    given.set("given_functions", std::string(" 0.01, 2 ;-0.5,1.5;0, 1"));
    REQUIRE_FALSE(linear_fit().check(given));
    Image result = image;
    linear_fit().apply(result, given);
    const auto out = result.samples();
    CHECK(out[0] == static_cast<float>(static_cast<double>(0.1F) * 2.0 + 0.01));
    CHECK(out[1] == static_cast<float>(static_cast<double>(0.5F) * 2.0 + 0.01));
    CHECK(std::isnan(out[2]));
    CHECK(out[3] == static_cast<float>(static_cast<double>(-0.2F) * 2.0 + 0.01));
    CHECK(out[4] == static_cast<float>(static_cast<double>(0.2F) * 1.5 - 0.5));
    CHECK(out[6] == std::numeric_limits<float>::infinity());
    // The function 0, 1 copies the channel bit for bit, NaN and -0 included.
    for (std::size_t i = 8; i < 12; ++i) {
        CHECK(std::memcmp(&out[i], &samples[i], sizeof(float)) == 0);
    }

    // Clipped to 0..1 where asked for; NaN stays NaN.
    given.set("clip", true);
    Image clipped = image;
    linear_fit().apply(clipped, given);
    CHECK(clipped.samples()[3] == 0.0F);
    CHECK(clipped.samples()[6] == 1.0F);
    CHECK(clipped.samples()[1] == 1.0F);
    CHECK(std::isnan(clipped.samples()[2]));

    // One function for every channel; a count that fits neither is refused.
    given.set("clip", false);
    given.set("given_functions", std::string("0, 2"));
    Image doubled = image;
    linear_fit().apply(doubled, given);
    CHECK(doubled.samples()[9] == static_cast<float>(static_cast<double>(0.6F) * 2.0));
    given.set("given_functions", std::string("0, 2; 0, 3"));
    CHECK_THAT(*linear_fit().check_for(given, {4, 1, 3}),
               ContainsSubstring("2 functions, but the image has 3 channels"));
    CHECK_FALSE(linear_fit().check_for(given, {4, 1, 2}));
    for (const char* wrong : {"", "1", "0.1, x", "0, 1;", "0, 1; ; 0, 1", "1e999, 1"}) {
        CAPTURE(wrong);
        given.set("given_functions", std::string(wrong));
        CHECK_THAT(*linear_fit().check(given), ContainsSubstring("Given functions"));
    }
}

TEST_CASE("linear_fit does not depend on the number of threads", "[linear_fit]") {
    // More pixels than a block of the parallel loops and of the selection holds.
    const Image clean = field(300, 260, 3, 4);
    const Image image = target_of(clean, {0.01, 0.0, -0.01}, {1.7, 2.2, 0.9});
    const Image reference = noisy(clean, 0.002);
    std::map<std::string, Image> images{{"R", reference}};
    ExecutionContext one = with_images(images);
    one.thread_limit = 1;
    Image single = image;
    linear_fit().apply(single, fit_to("R"), one);
    const LinearFitResult first = starbench::fit_linear(image, reference, 0.0, 0.92, one);
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const unsigned threads : {2U, 5U, cores, 0U}) {
        CAPTURE(threads);
        ExecutionContext context = with_images(images);
        context.thread_limit = threads;
        Image result = image;
        linear_fit().apply(result, fit_to("R"), context);
        CHECK(identical_samples(result, single));
        const LinearFitResult again = starbench::fit_linear(image, reference, 0.0, 0.92, context);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(again.channels[c].scale == first.channels[c].scale);
            CHECK(again.channels[c].offset == first.channels[c].offset);
            CHECK(again.channels[c].deviation == first.channels[c].deviation);
        }
    }
}

TEST_CASE("linear_fit can be cancelled and reports progress", "[linear_fit]") {
    const Image clean = field(120, 90, 3);
    const Image image = target_of(clean, {0.0, 0.0, 0.0}, {2.0, 2.0, 2.0});
    const Image reference = noisy(clean, 0.001);
    std::map<std::string, Image> images{{"R", reference}};
    ExecutionContext context = with_images(images);
    std::vector<double> fractions;
    context.progress = [&](double fraction) { fractions.push_back(fraction); };
    Image result = image;
    linear_fit().apply(result, fit_to("R"), context);
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));

    std::atomic<bool> cancel{false};
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.3) {
            cancel = true;
        }
    };
    Image cancelled = image;
    CHECK_THROWS_AS(linear_fit().apply(cancelled, fit_to("R"), context),
                    starbench::ProcessCancelled);
    CHECK(identical_samples(cancelled, image));
}

TEST_CASE("the history keeps the fitted functions and needs the reference no more",
          "[linear_fit][document]") {
    const Image clean = field(64, 48, 3, 3);
    const Image image = target_of(clean, {0.01, 0.02, 0.0}, {2.0, 1.5, 3.0});
    const Image reference = noisy(clean, 0.001);
    std::map<std::string, Image> images{{"Ha", reference}};
    const LinearFitResult fit = starbench::fit_linear(image, reference, 0.0, 0.92);

    const std::size_t bytes = image.samples().size() * sizeof(float);
    starbench::HistorySettings history;
    history.memory_budget = bytes;
    history.recompute_limit = 1000.0;
    starbench::HistoryStorage storage(history);
    starbench::Document document(image, storage);
    ExecutionContext context = with_images(images);
    std::any found;
    context.findings = [&](const std::any& findings) { found = findings; };
    document.apply(linear_fit(), fit_to("Ha"), context);
    const Image after = *document.layer_at(0).pixels();
    REQUIRE(std::any_cast<std::shared_ptr<const LinearFitResult>>(&found) != nullptr);

    // The step holds the fitted functions; the reference's name stays as it was.
    const starbench::ProcessSequence sequence = document.process_sequence();
    REQUIRE(sequence.steps.size() == 1);
    const ParameterSet recorded = sequence.steps[0].parameter_set(linear_fit());
    CHECK(recorded.choice("functions") == "given");
    CHECK(recorded.text("given_functions") == starbench::linear_functions_text(fit.channels));
    CHECK(recorded.text("reference") == "Ha");
    CHECK_FALSE(linear_fit().needs_images(recorded));
    Image expected = image;
    linear_fit().apply(expected, recorded);
    CHECK(identical_samples(after, expected));
    Image fitted = image;
    linear_fit().apply(fitted, fit_to("Ha"), with_images(images));
    CHECK(identical_samples(after, fitted));

    // Computed again on undo and redo, without the reference.
    const ParameterSet invert = starbench::find_process("invert")->default_parameters();
    document.apply(*starbench::find_process("invert"), invert);
    storage.wait_until_idle();
    CHECK(document.state_info(1).location == starbench::StateLocation::recomputed);
    document.undo();
    CHECK(identical_samples(*document.layer_at(0).pixels(), after));
    document.undo();
    document.redo();
    CHECK(identical_samples(*document.layer_at(0).pixels(), after));
    document.redo();

    // Replayed on another document, the recorded steps give the same pixels without it.
    starbench::Document other(image);
    other.replay(document.process_sequence());
    Image inverted = after;
    starbench::find_process("invert")->apply(inverted, invert);
    CHECK(identical_samples(*other.layer_at(0).pixels(), inverted));

    // A sequence that fits (a process icon's settings) fits again where the images are given,
    // and is refused where they are not.
    starbench::ProcessSequence fitting;
    fitting.steps.push_back(starbench::ProcessStep::from_parameters(fit_to("Ha"), "Linear Fit"));
    starbench::Document replayed(image);
    replayed.replay(fitting, with_images(images));
    CHECK(identical_samples(*replayed.layer_at(0).pixels(), after));
    starbench::Document refused(image);
    CHECK_THROWS_WITH(refused.replay(fitting), ContainsSubstring("no images were given"));
    CHECK(refused.history().empty());

    // Not an adjustment layer: it would read the reference at every render.
    CHECK_THROWS_WITH(document.add_adjustment_layer(linear_fit(), fit_to("Ha"), "Fit", 1),
                      ContainsSubstring("cannot be an adjustment layer"));
}

TEST_CASE("linear_fit fits a colour image to one of its own channels", "[linear_fit]") {
    // Green is the field with noise; red and blue are lines of it.
    const Image clean = field(120, 90, 1, 6);
    const Image green = noisy(clean, 0.001, 4);
    const Image red = target_of(clean, {0.02}, {1.6});
    const Image blue = target_of(clean, {-0.01}, {0.7});
    Image image(120, 90, 3);
    std::copy(red.plane(0).begin(), red.plane(0).end(), image.plane(0).begin());
    std::copy(green.plane(0).begin(), green.plane(0).end(), image.plane(1).begin());
    std::copy(blue.plane(0).begin(), blue.plane(0).end(), image.plane(2).begin());

    const LinearFitResult fit = starbench::fit_linear_to_channel(image, 1, 0.0, 0.92);
    REQUIRE(fit.channels.size() == 3);
    CHECK_FALSE(fit.channels[0].unchanged);
    CHECK(fit.channels[1].unchanged);
    CHECK(fit.channels[1].scale == 1.0);
    CHECK(fit.channels[1].offset == 0.0);
    CHECK_THAT(fit.channels[0].scale, WithinAbs(1.6, 2e-3));
    CHECK_THAT(fit.channels[0].offset, WithinAbs(0.02, 2e-4));
    CHECK_THAT(fit.channels[2].scale, WithinAbs(0.7, 1e-3));
    CHECK_THAT(fit.channels[2].offset, WithinAbs(-0.01, 2e-4));

    // Through the process: no other image is read, green stays bit for bit.
    ParameterSet own_green = linear_fit().default_parameters();
    own_green.set("fit_to", std::string("green"));
    CHECK(linear_fit().images_read(own_green).empty());
    CHECK_FALSE(linear_fit().needs_images(own_green));
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    Image result = image;
    linear_fit().apply(result, own_green, context);
    CHECK(std::memcmp(result.plane(1).data(), image.plane(1).data(),
                      image.plane_size() * sizeof(float)) == 0);
    REQUIRE(messages.size() == 4);
    CHECK_THAT(messages[0], ContainsSubstring("fitted to the green channel of the image"));
    CHECK_THAT(messages[2], ContainsSubstring("unchanged"));
    double deviation = 0.0;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        deviation += std::abs(static_cast<double>(result.plane(0)[i]) - green.plane(0)[i]);
    }
    CHECK(deviation / static_cast<double>(image.plane_size()) < 1.2e-3);

    // A grey image is its own channel: it stays as it is.
    Image grey = green;
    linear_fit().apply(grey, own_green);
    CHECK(identical_samples(grey, green));
}

TEST_CASE("linear_fit fits a grey image to the luminance of a colour reference", "[linear_fit]") {
    const Image clean = field(120, 90, 3, 2);
    const Image luminance =
        starbench::extract_luminance(clean, "luminance", starbench::LuminanceKind::luminance);
    const Image image = target_of(luminance, {0.005}, {2.2});
    const Image reference = noisy(clean, 0.001, 5);
    const LinearFitResult fit = starbench::fit_linear(image, reference, 0.0, 0.92);
    REQUIRE(fit.channels.size() == 1);
    CHECK(fit.reference_luminance);
    CHECK_THAT(fit.channels[0].scale, WithinAbs(2.2, 2e-3));
    CHECK_THAT(fit.channels[0].offset, WithinAbs(0.005, 2e-4));

    std::map<std::string, Image> images{{"RGB", reference}};
    ExecutionContext context = with_images(images);
    std::vector<std::string> messages;
    context.messages = [&](std::string_view text) { messages.emplace_back(text); };
    Image result = image;
    linear_fit().apply(result, fit_to("RGB"), context);
    REQUIRE_FALSE(messages.empty());
    CHECK_THAT(messages[0], ContainsSubstring("fitted to the luminance of RGB"));
}

TEST_CASE("linear_fit gives the CPU's results on a GPU device", "[linear_fit][gpu]") {
    const Image clean = field(130, 70, 3, 5);
    Image image = target_of(clean, {0.01, 0.0, -0.02}, {2.5, 1.1, 0.7});
    const Image reference = noisy(clean, 0.001);
    starbench::test::add_special_values(image, 3);
    std::map<std::string, Image> images{{"R", reference}};
    starbench::test::on_each_device([&](starbench::GpuDevice& device) {
        for (const bool clip : {false, true}) {
            CAPTURE(clip);
            ParameterSet settings = fit_to("R");
            settings.set("clip", clip);
            Image cpu = image;
            linear_fit().apply(cpu, settings, with_images(images));
            ExecutionContext context = with_images(images);
            context.gpu.device = &device;
            Image gpu = image;
            linear_fit().apply(gpu, settings, context);
            CHECK(same_samples(gpu, cpu));
        }
    });
}
