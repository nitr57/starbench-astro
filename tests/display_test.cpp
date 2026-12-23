// SPDX-License-Identifier: GPL-3.0-or-later

// Display conversion (starbench/display.h), checked against a straightforward implementation
// written here from the description in the header: one output pixel at a time, with the
// transfer formula written out.

#include "test_support.h"

#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using starbench::DisplayBuffer;
using starbench::DisplayStretchSettings;
using starbench::DisplayTransfer;
using starbench::DisplayView;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::render_display;

namespace {

constexpr std::uint32_t outside = 0xFF102030U;
constexpr std::uint32_t no_value = 0xFFFF00FFU;
constexpr float no_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinity = std::numeric_limits<float>::infinity();

/// The transfer as the header writes it: x = (v - black) * (1 / (white - black)) clipped to
/// 0..1, f(x) = ((m - 1) x) / ((2m - 1) x - m), with a range expansion (f(x) - low) /
/// (high - low), in double and rounded once to float; without a transfer the sample clipped to
/// 0..1.
float reference_transfer(float sample, const DisplayTransfer* transfer) {
    if (std::isnan(sample)) {
        return no_number;
    }
    if (transfer == nullptr) {
        return std::clamp(sample, 0.0F, 1.0F);
    }
    const auto v = static_cast<double>(sample);
    double x = 0.0;
    if (v >= transfer->white) {
        x = 1.0;
    } else if (v > transfer->black) {
        x = std::min(1.0, (v - transfer->black) * (1.0 / (transfer->white - transfer->black)));
    }
    const double m = transfer->midtone;
    const double f = ((m - 1.0) * x) / ((2.0 * m - 1.0) * x - m);
    if (transfer->low == 0.0 && transfer->high == 1.0) {
        return static_cast<float>(f);
    }
    return static_cast<float>((f - transfer->low) / (transfer->high - transfer->low));
}

std::uint32_t reference_level(double value) {
    return static_cast<std::uint32_t>(std::floor(value * 255.0 + 0.5));
}

/// One output pixel, from the header's definition.
std::uint32_t reference_pixel(const Image& image, const DisplayView& view,
                              std::span<const DisplayTransfer> transfers, std::size_t i,
                              std::size_t j) {
    const auto width = static_cast<std::int64_t>(image.width());
    const auto height = static_cast<std::int64_t>(image.height());
    std::int64_t x0 = 0;
    std::int64_t x1 = 0;
    std::int64_t y0 = 0;
    std::int64_t y1 = 0;
    const auto di = static_cast<double>(i);
    const auto dj = static_cast<double>(j);
    if (view.scale >= 1.0) {
        x0 = static_cast<std::int64_t>(std::floor(view.left + (di + 0.5) / view.scale));
        y0 = static_cast<std::int64_t>(std::floor(view.top + (dj + 0.5) / view.scale));
        x1 = x0 + 1;
        y1 = y0 + 1;
    } else {
        x0 = static_cast<std::int64_t>(std::floor(view.left + di / view.scale));
        x1 = static_cast<std::int64_t>(std::floor(view.left + (di + 1.0) / view.scale));
        y0 = static_cast<std::int64_t>(std::floor(view.top + dj / view.scale));
        y1 = static_cast<std::int64_t>(std::floor(view.top + (dj + 1.0) / view.scale));
    }
    x0 = std::clamp<std::int64_t>(x0, 0, width);
    x1 = std::clamp<std::int64_t>(x1, 0, width);
    y0 = std::clamp<std::int64_t>(y0, 0, height);
    y1 = std::clamp<std::int64_t>(y1, 0, height);
    if (x0 >= x1 || y0 >= y1) {
        return outside;
    }
    const std::size_t shown = image.channels() >= 3 ? 3 : 1;
    std::uint32_t levels[3] = {};
    for (std::size_t c = 0; c < shown; ++c) {
        const DisplayTransfer* transfer = transfers.empty() ? nullptr : &transfers[c];
        // The mean is summed row by row, each row's part first, as the engine does; the order
        // only matters for the last bit of the mean.
        double sum = 0.0;
        std::size_t count = 0;
        for (std::int64_t y = y0; y < y1; ++y) {
            double row_sum = 0.0;
            for (std::int64_t x = x0; x < x1; ++x) {
                const float value = reference_transfer(
                    image.at(static_cast<std::size_t>(x), static_cast<std::size_t>(y), c),
                    transfer);
                if (!std::isnan(value)) {
                    row_sum += static_cast<double>(value);
                    ++count;
                }
            }
            sum += row_sum;
        }
        if (count == 0) {
            return no_value;
        }
        levels[c] = reference_level(sum / static_cast<double>(count));
    }
    if (shown == 1) {
        return 0xFF000000U | (levels[0] << 16U) | (levels[0] << 8U) | levels[0];
    }
    return 0xFF000000U | (levels[0] << 16U) | (levels[1] << 8U) | levels[2];
}

/// Renders into a buffer with a stride larger than the width, whose padding must stay untouched.
std::vector<std::uint32_t> render(const Image& image, const DisplayView& view,
                                  std::span<const DisplayTransfer> transfers, std::size_t width,
                                  std::size_t height, const ExecutionContext& context = {}) {
    const std::size_t stride = width + 3;
    std::vector<std::uint32_t> pixels(stride * height, 0x12345678U);
    render_display(
        image, view, transfers,
        DisplayBuffer{.pixels = pixels, .width = width, .height = height, .stride = stride},
        outside, context);
    std::vector<std::uint32_t> result;
    for (std::size_t j = 0; j < height; ++j) {
        for (std::size_t i = 0; i < stride; ++i) {
            if (i < width) {
                result.push_back(pixels[j * stride + i]);
            } else {
                REQUIRE(pixels[j * stride + i] == 0x12345678U);
            }
        }
    }
    return result;
}

std::vector<std::uint32_t> reference(const Image& image, const DisplayView& view,
                                     std::span<const DisplayTransfer> transfers, std::size_t width,
                                     std::size_t height) {
    std::vector<std::uint32_t> result;
    for (std::size_t j = 0; j < height; ++j) {
        for (std::size_t i = 0; i < width; ++i) {
            result.push_back(reference_pixel(image, view, transfers, i, j));
        }
    }
    return result;
}

/// The first output pixel that differs, for the failure message.
std::string first_difference(const std::vector<std::uint32_t>& a,
                             const std::vector<std::uint32_t>& b, std::size_t width) {
    for (std::size_t k = 0; k < std::min(a.size(), b.size()); ++k) {
        if (a[k] != b[k]) {
            return "pixel (" + std::to_string(k % width) + ", " + std::to_string(k / width) +
                   "): " + std::to_string(a[k]) + " instead of " + std::to_string(b[k]);
        }
    }
    return a.size() == b.size() ? "none" : "sizes differ";
}

Image single_pixel(std::initializer_list<float> channels) {
    Image image(1, 1, channels.size());
    std::size_t c = 0;
    for (const float value : channels) {
        image.at(0, 0, c++) = value;
    }
    return image;
}

std::uint32_t one_pixel(const Image& image, std::span<const DisplayTransfer> transfers = {}) {
    std::uint32_t pixel = 0;
    render_display(
        image, {}, transfers,
        DisplayBuffer{.pixels = std::span(&pixel, 1), .width = 1, .height = 1, .stride = 1});
    return pixel;
}

/// A linear image like a stacked deep-sky image: a dim background with noise, per channel a
/// slightly different level, and a few bright stars.
Image linear_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    for (std::size_t c = 0; c < channels; ++c) {
        std::normal_distribution<float> noise(0.002F + 0.0003F * static_cast<float>(c), 0.0002F);
        for (float& sample : image.plane(c)) {
            sample = noise(generator);
        }
    }
    std::uniform_int_distribution<std::size_t> x(0, width - 1);
    std::uniform_int_distribution<std::size_t> y(0, height - 1);
    for (int star = 0; star < 40; ++star) {
        const std::size_t sx = x(generator);
        const std::size_t sy = y(generator);
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(sx, sy, c) = 0.9F;
        }
    }
    return image;
}

} // namespace

TEST_CASE("display: chosen samples give exact 8-bit values", "[display]") {
    CHECK(one_pixel(single_pixel({0.0F})) == 0xFF000000U);
    CHECK(one_pixel(single_pixel({1.0F})) == 0xFFFFFFFFU);
    // 0.5 * 255 + 0.5 = 128 exactly.
    CHECK(one_pixel(single_pixel({0.5F})) == 0xFF808080U);
    // 0.2F * 255 + 0.5 is just above 51.5 (0.2F is slightly above 0.2): 51.
    CHECK(one_pixel(single_pixel({0.2F})) == 0xFF333333U);
    // Clipping and infinities.
    CHECK(one_pixel(single_pixel({-0.5F})) == 0xFF000000U);
    CHECK(one_pixel(single_pixel({7.0F})) == 0xFFFFFFFFU);
    CHECK(one_pixel(single_pixel({infinity})) == 0xFFFFFFFFU);
    CHECK(one_pixel(single_pixel({-infinity})) == 0xFF000000U);
    // Colour: red, green, blue in that order; a fourth channel is not shown.
    CHECK(one_pixel(single_pixel({1.0F, 0.5F, 0.0F})) == 0xFFFF8000U);
    CHECK(one_pixel(single_pixel({0.0F, 0.0F, 1.0F, 0.5F})) == 0xFF0000FFU);
    // Two channels: grey from the first.
    CHECK(one_pixel(single_pixel({0.5F, 1.0F})) == 0xFF808080U);
    // No value in any shown channel: the no-value colour; a NaN in an unshown channel does not
    // matter.
    CHECK(one_pixel(single_pixel({no_number})) == no_value);
    CHECK(one_pixel(single_pixel({0.5F, no_number, 0.5F})) == no_value);
    CHECK(one_pixel(single_pixel({0.5F, 0.5F, 0.5F, no_number})) == 0xFF808080U);

    // Black 0.1, white 0.9, midtone 0.25: 0.5 normalises to x = 0.5, and
    // f(0.5) = (-0.75 * 0.5) / (-0.5 * 0.5 - 0.25) = 0.75; 0.75 * 255 + 0.5 = 191.75: 191.
    const DisplayTransfer transfer{.black = 0.1, .midtone = 0.25, .white = 0.9};
    const std::vector<DisplayTransfer> mono{transfer};
    CHECK(one_pixel(single_pixel({0.5F}), mono) == 0xFFBFBFBFU);
    CHECK(one_pixel(single_pixel({0.05F}), mono) == 0xFF000000U);
    CHECK(one_pixel(single_pixel({0.95F}), mono) == 0xFFFFFFFFU);
    CHECK(one_pixel(single_pixel({no_number}), mono) == no_value);
    // Per channel: the identity, the transfer above and a darkening midtone of 0.75, for which
    // f(0.5) = (-0.25 * 0.5) / (0.5 * 0.5 - 0.75) = 0.25: 64.25 gives 64.
    const std::vector<DisplayTransfer> colour{
        DisplayTransfer{}, transfer, DisplayTransfer{.black = 0.0, .midtone = 0.75, .white = 1.0}};
    CHECK(one_pixel(single_pixel({0.5F, 0.5F, 0.5F}), colour) == 0xFF80BF40U);
}

TEST_CASE("display: area averaging and nearest neighbour as defined", "[display]") {
    // A 4 x 2 mono image shown at scale 1/2: two output pixels, each the mean of 2 x 2 samples.
    Image image(4, 2, 1);
    const float values[] = {0.0F, 1.0F, 0.2F, 0.2F, 1.0F, 0.0F, no_number, 0.6F};
    std::copy(std::begin(values), std::end(values), image.samples().begin());
    std::uint32_t pixels[2] = {};
    render_display(image, DisplayView{.left = 0.0, .top = 0.0, .scale = 0.5}, {},
                   DisplayBuffer{.pixels = pixels, .width = 2, .height = 1, .stride = 2});
    // (0 + 1 + 1 + 0) / 4 = 0.5: 128. (0.2 + 0.2 + 0.6) / 3 (NaN left out) = 0.333...: 85.
    CHECK(pixels[0] == 0xFF808080U);
    CHECK(pixels[1] == 0xFF555555U);

    // Scale 2 from x = 0.5: output columns 0..3 cover x from 0.5 in steps of 0.5; their centres
    // are 0.75, 1.25, 1.75, 2.25: image columns 0, 1, 1, 2.
    std::uint32_t zoomed[4] = {};
    render_display(image, DisplayView{.left = 0.5, .top = 0.0, .scale = 2.0}, {},
                   DisplayBuffer{.pixels = zoomed, .width = 4, .height = 1, .stride = 4});
    CHECK(zoomed[0] == 0xFF000000U);
    CHECK(zoomed[1] == 0xFFFFFFFFU);
    CHECK(zoomed[2] == 0xFFFFFFFFU);
    CHECK(zoomed[3] == 0xFF333333U);

    // Left of the image and below it: the outside colour.
    std::uint32_t edge[3] = {};
    render_display(image, DisplayView{.left = -1.0, .top = 1.0, .scale = 1.0}, {},
                   DisplayBuffer{.pixels = edge, .width = 3, .height = 1, .stride = 3}, outside);
    CHECK(edge[0] == outside);
    CHECK(edge[1] == 0xFFFFFFFFU);
    CHECK(edge[2] == 0xFF000000U);
}

TEST_CASE("display: agrees with the straightforward implementation at every scale", "[display]") {
    const std::size_t channels = GENERATE(1U, 2U, 3U, 4U);
    Image image = starbench::test::varied_image(37, 23, channels, static_cast<unsigned>(channels));
    starbench::test::add_special_values(image, 5);
    // A block of NaN larger than one output pixel at the smallest scales.
    for (std::size_t y = 2; y < 14; ++y) {
        for (std::size_t x = 3; x < 17; ++x) {
            image.at(x, y, 0) = no_number;
        }
    }
    const std::size_t shown = channels >= 3 ? 3 : 1;
    const std::vector<DisplayTransfer> none;
    std::vector<DisplayTransfer> transfers;
    for (std::size_t c = 0; c < shown; ++c) {
        transfers.push_back(DisplayTransfer{.black = 0.02 * static_cast<double>(c),
                                            .midtone = 0.1 + 0.3 * static_cast<double>(c),
                                            .white = 0.95});
    }

    const double scale =
        GENERATE(0.07, 0.1, 0.25, 1.0 / 3.0, 0.5, 0.7, 0.999, 1.0, 1.5, 2.0, 3.7, 8.0);
    const double left = GENERATE(0.0, -2.5, 3.25, 30.0);
    const double top = GENERATE(0.0, -1.75, 4.5);
    const DisplayView view{.left = left, .top = top, .scale = scale};
    // Larger than the image at small scales, so that the edges and the outside are covered.
    const std::size_t width = static_cast<std::size_t>(std::ceil(45.0 * scale)) + 2;
    const std::size_t height = static_cast<std::size_t>(std::ceil(30.0 * scale)) + 2;
    INFO("channels " << channels << ", scale " << scale << ", left " << left << ", top " << top);

    const std::vector<const std::vector<DisplayTransfer>*> sets{&none, &transfers};
    for (const std::vector<DisplayTransfer>* set : sets) {
        const auto expected = reference(image, view, *set, width, height);
        const auto actual = render(image, view, *set, width, height);
        INFO("with transfer: " << (set == &transfers) << "; first difference "
                               << first_difference(actual, expected, width));
        CHECK(actual == expected);
    }
}

TEST_CASE("display: a range expansion lowers the contrast as defined", "[display]") {
    // The identity transfer with low -0.2 and high 1.3 (a range of 1.5): 0 is shown as
    // 0.2 / 1.5 = 0.1333 (34.5 before flooring: 34), 1 as 1.2 / 1.5 = 0.8 (204.5: 204), 0.5 as
    // 0.7 / 1.5 = 0.4667 (119.5: 119). Clipped samples and infinities take the ends; NaN stays
    // no value.
    const std::vector<DisplayTransfer> mono{DisplayTransfer{.low = -0.2, .high = 1.3}};
    CHECK(one_pixel(single_pixel({0.0F}), mono) == 0xFF222222U);
    CHECK(one_pixel(single_pixel({-3.0F}), mono) == 0xFF222222U);
    CHECK(one_pixel(single_pixel({-infinity}), mono) == 0xFF222222U);
    CHECK(one_pixel(single_pixel({1.0F}), mono) == 0xFFCCCCCCU);
    CHECK(one_pixel(single_pixel({infinity}), mono) == 0xFFCCCCCCU);
    CHECK(one_pixel(single_pixel({0.5F}), mono) == 0xFF777777U);
    CHECK(one_pixel(single_pixel({no_number}), mono) == no_value);
    // After the midtone transfer: black 0.1, white 0.9, midtone 0.25 take 0.5 to 0.75 (see
    // above); with low -0.25 and high 1: 1 / 1.25 = 0.8 (204.5: 204). Only the high end
    // expanded, with high 2: 0.75 / 2 = 0.375 (96.125: 96).
    const std::vector<DisplayTransfer> colour{
        DisplayTransfer{.black = 0.1, .midtone = 0.25, .white = 0.9, .low = -0.25},
        DisplayTransfer{.black = 0.1, .midtone = 0.25, .white = 0.9, .high = 2.0},
        DisplayTransfer{.black = 0.1, .midtone = 0.25, .white = 0.9}};
    CHECK(one_pixel(single_pixel({0.5F, 0.5F, 0.5F}), colour) == 0xFFCC60BFU);

    // The identity expansion is no expansion: the values of the midtone transfer, bit for bit.
    const Image image = starbench::test::varied_image(41, 29, 3, 4);
    const DisplayTransfer plain{.black = 0.03, .midtone = 0.2, .white = 0.97};
    DisplayTransfer signed_zero = plain;
    signed_zero.low = -0.0;
    const std::vector<DisplayTransfer> plain_set(3, plain);
    const std::vector<DisplayTransfer> zero_set(3, signed_zero);
    for (const double scale : {0.3, 1.0, 2.0}) {
        const DisplayView view{.left = 0.0, .top = 0.0, .scale = scale};
        CHECK(render(image, view, plain_set, 30, 20) == render(image, view, zero_set, 30, 20));
    }

    // Out of its range, it is refused.
    std::vector<std::uint32_t> pixels(64);
    const DisplayBuffer buffer{.pixels = pixels, .width = 8, .height = 8, .stride = 8};
    const Image small = starbench::test::varied_image(8, 8, 1);
    for (const DisplayTransfer& wrong :
         {DisplayTransfer{.low = 0.1}, DisplayTransfer{.high = 0.9},
          DisplayTransfer{.low = -infinity}, DisplayTransfer{.high = infinity},
          DisplayTransfer{.low = static_cast<double>(no_number)}}) {
        CHECK_FALSE(wrong.valid());
        CHECK_THROWS_AS(render_display(small, {}, std::vector{wrong}, buffer),
                        std::invalid_argument);
    }
}

TEST_CASE("display: a range expansion agrees with the straightforward implementation",
          "[display]") {
    const std::size_t channels = GENERATE(1U, 3U);
    Image image = starbench::test::varied_image(37, 23, channels, 11);
    starbench::test::add_special_values(image, 3);
    const std::size_t shown = channels >= 3 ? 3 : 1;
    std::vector<DisplayTransfer> transfers;
    for (std::size_t c = 0; c < shown; ++c) {
        const auto k = static_cast<double>(c);
        transfers.push_back(DisplayTransfer{.black = 0.01 * k,
                                            .midtone = 0.15 + 0.25 * k,
                                            .white = 0.9 + 0.05 * k,
                                            .low = -0.07 * (k + 1.0),
                                            .high = 1.0 + 0.4 * k});
    }
    for (const double scale : {0.1, 0.25, 0.7, 1.0, 2.0, 3.7}) {
        const DisplayView view{.left = -1.5, .top = 2.0, .scale = scale};
        const std::size_t width = static_cast<std::size_t>(std::ceil(45.0 * scale)) + 2;
        const std::size_t height = static_cast<std::size_t>(std::ceil(30.0 * scale)) + 2;
        const auto expected = reference(image, view, transfers, width, height);
        const auto actual = render(image, view, transfers, width, height);
        INFO("channels " << channels << ", scale " << scale << "; first difference "
                         << first_difference(actual, expected, width));
        CHECK(actual == expected);
    }
}

TEST_CASE("display: the values of samples are those the display takes", "[display]") {
    Image image = starbench::test::varied_image(41, 1, 1, 5);
    starbench::test::add_special_values(image, 2);
    const std::span<const float> samples = image.plane(0);
    for (const DisplayTransfer& transfer :
         {DisplayTransfer{}, DisplayTransfer{0.01, 0.2, 0.9},
          DisplayTransfer{
              .black = 0.02, .midtone = 0.3, .white = 0.95, .low = -0.1, .high = 1.2}}) {
        std::vector<float> values(samples.size());
        starbench::display_values(transfer, samples, values);
        // At 1:1 each output pixel shows one sample.
        const std::vector<DisplayTransfer> transfers{transfer};
        const auto shown = render(image, DisplayView{}, transfers, samples.size(), 1);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            INFO("sample " << samples[i] << ", value " << values[i]);
            const float expected = reference_transfer(samples[i], &transfer);
            CHECK((std::isnan(expected) ? std::isnan(values[i]) : values[i] == expected));
            if (!std::isnan(values[i])) {
                CHECK(shown[i] == (0xFF000000U | reference_level(values[i]) * 0x010101U));
            }
        }
        // In place.
        std::vector<float> same(samples.begin(), samples.end());
        starbench::display_values(transfer, same, same);
        CHECK(std::equal(
            same.begin(), same.end(), values.begin(), values.end(),
            [](float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }));
    }
    std::vector<float> short_values(3);
    CHECK_THROWS_AS(starbench::display_values(DisplayTransfer{}, samples, short_values),
                    std::invalid_argument);
    std::vector<float> values(samples.size());
    CHECK_THROWS_AS(starbench::display_values(DisplayTransfer{0.5, 0.2, 0.4}, samples, values),
                    std::invalid_argument);
}

TEST_CASE("display: the result does not depend on the number of threads", "[display]") {
    const Image image = starbench::test::varied_image(300, 211, 3, 9);
    const std::vector<DisplayTransfer> transfers(3, DisplayTransfer{0.01, 0.2, 0.9});
    for (const double scale : {0.13, 1.0, 2.5}) {
        const DisplayView view{.left = 1.5, .top = -3.0, .scale = scale};
        ExecutionContext one;
        one.thread_limit = 1;
        ExecutionContext many;
        many.thread_limit = 7;
        CHECK(render(image, view, transfers, 120, 97, one) ==
              render(image, view, transfers, 120, 97, many));
    }
}

TEST_CASE("display: a suggested transfer shows the image as auto_stretch makes it", "[display]") {
    const starbench::Process* auto_stretch = starbench::find_process("auto_stretch");
    REQUIRE(auto_stretch != nullptr);
    const std::size_t channels = GENERATE(1U, 3U);
    const bool linked = GENERATE(true, false);
    const double target = GENERATE(0.1, 0.25);
    INFO("channels " << channels << ", linked " << linked << ", target " << target);
    const Image image = linear_image(160, 120, channels, 3);

    const auto statistics = starbench::image_statistics(image);
    const DisplayStretchSettings settings{
        .background_target = target, .shadow_clipping = 2.8, .link_channels = linked};
    const auto transfers = starbench::suggest_display_transfers(statistics, settings);
    REQUIRE(transfers.size() == channels);
    for (const DisplayTransfer& transfer : transfers) {
        CHECK(transfer.valid());
        CHECK(transfer.midtone < 0.5);
    }

    Image stretched = image;
    starbench::ParameterSet parameters = auto_stretch->default_parameters();
    parameters.set("background_target", target);
    parameters.set("link_channels", linked);
    auto_stretch->apply(stretched, parameters);

    for (const double scale : {1.0, 0.3, 2.0}) {
        const DisplayView view{.left = 0.0, .top = 0.0, .scale = scale};
        const auto width = static_cast<std::size_t>(160.0 * scale);
        const auto height = static_cast<std::size_t>(120.0 * scale);
        CHECK(render(image, view, transfers, width, height) ==
              render(stretched, view, {}, width, height));
    }
}

TEST_CASE("display: suggested transfers for images that need no stretch", "[display]") {
    using starbench::ChannelStatistics;
    const auto channel = [](double median, double mad) {
        ChannelStatistics statistics;
        statistics.finite_count = 100;
        statistics.median = median;
        statistics.mad = mad;
        return statistics;
    };
    const DisplayTransfer identity{};
    for (const bool linked : {true, false}) {
        const DisplayStretchSettings settings{.link_channels = linked};
        // With the median itself at black, no midtone can bring it to the target.
        const DisplayStretchSettings zero{.shadow_clipping = 0.0, .link_channels = linked};
        CHECK(starbench::suggest_display_transfers(std::vector{channel(0.1, 0.01)}, zero) ==
              std::vector{identity});
        // Already stretched: background at or above the target.
        CHECK(starbench::suggest_display_transfers(std::vector{channel(0.3, 0.01)}, settings) ==
              std::vector{identity});
        CHECK(starbench::suggest_display_transfers(std::vector{channel(0.25, 0.01)}, settings) ==
              std::vector{identity});
        // Background at or below 0, or at or above 1 (not scaled to 0..1).
        CHECK(starbench::suggest_display_transfers(std::vector{channel(0.0, 0.0)}, settings) ==
              std::vector{identity});
        CHECK(starbench::suggest_display_transfers(std::vector{channel(-0.01, 0.001)}, settings) ==
              std::vector{identity});
        CHECK(starbench::suggest_display_transfers(std::vector{channel(70000.0, 20.0)}, settings) ==
              std::vector{identity});
        // In data numbers (below 65535), the transfer of the image scaled to 0..1, in data
        // numbers.
        const auto counts =
            starbench::suggest_display_transfers(std::vector{channel(1500.0, 20.0)}, settings);
        const auto scaled = starbench::suggest_display_transfers(
            std::vector{channel(1500.0 / 65535.0, 20.0 / 65535.0)}, settings);
        REQUIRE(counts.size() == 1);
        CHECK(counts[0].white == 65535.0);
        CHECK(counts[0].black / 65535.0 == Catch::Approx(scaled[0].black).margin(1e-12));
        CHECK(counts[0].midtone == Catch::Approx(scaled[0].midtone).epsilon(1e-9));
        // No finite sample.
        CHECK(starbench::suggest_display_transfers(std::vector{ChannelStatistics{}}, settings) ==
              std::vector{identity});
        // A MAD of 0: black point 0, and the median is still brought to the target.
        const auto flat =
            starbench::suggest_display_transfers(std::vector{channel(0.01, 0.0)}, settings);
        REQUIRE(flat.size() == 1);
        CHECK(flat[0].black == 0.0);
        CHECK(flat[0].white == 1.0);
        const double m = flat[0].midtone;
        CHECK(std::abs(((m - 1.0) * 0.01) / ((2.0 * m - 1.0) * 0.01 - m) - 0.25) < 1e-12);
    }
    // Linked: a channel without finite samples keeps the identity, the others share a transfer.
    const auto mixed = starbench::suggest_display_transfers(
        std::vector{channel(0.01, 0.001), ChannelStatistics{}, channel(0.02, 0.001)});
    REQUIRE(mixed.size() == 3);
    CHECK(mixed[0] == mixed[2]);
    CHECK(mixed[1] == identity);
    CHECK(mixed[0].black == 0.01 - 2.8 * 1.4826 * 0.001);

    CHECK_THROWS_AS(
        starbench::suggest_display_transfers(std::vector{channel(0.01, 0.001)},
                                             DisplayStretchSettings{.background_target = 1.0}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        starbench::suggest_display_transfers(std::vector{channel(0.01, 0.001)},
                                             DisplayStretchSettings{.shadow_clipping = -1.0}),
        std::invalid_argument);
}

TEST_CASE("display: unlinked channels are each stretched by their own statistics", "[display]") {
    using starbench::ChannelStatistics;
    const auto channel = [](double median, double mad) {
        ChannelStatistics statistics;
        statistics.finite_count = 100;
        statistics.median = median;
        statistics.mad = mad;
        return statistics;
    };
    // A strong cast: the backgrounds and their noise differ by a factor of six.
    const std::vector<ChannelStatistics> cast{channel(0.03, 0.002), channel(0.012, 0.0008),
                                              channel(0.005, 0.0003)};
    for (const double target : {0.1, 0.25, 0.4}) {
        CAPTURE(target);
        const DisplayStretchSettings settings{
            .background_target = target, .shadow_clipping = 2.8, .link_channels = false};
        const auto transfers = starbench::suggest_display_transfers(cast, settings);
        REQUIRE(transfers.size() == 3);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            const ChannelStatistics& own = cast[c];
            // Each transfer is the one the channel alone would get: its median and spread only.
            CHECK(transfers[c] ==
                  starbench::suggest_display_transfers(std::vector{own}, settings).front());
            CHECK(transfers[c].black ==
                  Catch::Approx(own.median - 2.8 * 1.4826 * own.mad).margin(1e-15));
            CHECK(transfers[c].white == 1.0);
            // ... and brings that median to the same target.
            const float median = static_cast<float>(own.median);
            float shown = 0.0F;
            starbench::display_values(transfers[c], std::span(&median, 1), std::span(&shown, 1));
            CHECK(static_cast<double>(shown) == Catch::Approx(target).margin(1e-6));
        }
        // Linked, one transfer, which leaves the medians apart.
        const auto linked = starbench::suggest_display_transfers(
            cast, DisplayStretchSettings{.background_target = target});
        CHECK(linked[0] == linked[1]);
        CHECK(linked[1] == linked[2]);
    }
    // Unlinked, a channel is decided by itself: one without finite samples, or with a
    // background at the target already, keeps the identity, and the others are stretched.
    const DisplayStretchSettings unlinked{.link_channels = false};
    const auto mixed = starbench::suggest_display_transfers(
        std::vector{channel(0.01, 0.001), ChannelStatistics{}, channel(0.3, 0.01)}, unlinked);
    REQUIRE(mixed.size() == 3);
    CHECK(mixed[0] != DisplayTransfer{});
    CHECK(mixed[1] == DisplayTransfer{});
    CHECK(mixed[2] == DisplayTransfer{});
    // In data numbers, each channel as the image scaled to 0..1 would show it.
    const auto counts = starbench::suggest_display_transfers(
        std::vector{channel(1500.0, 20.0), channel(800.0, 10.0), channel(400.0, 8.0)}, unlinked);
    REQUIRE(counts.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(counts[c].white == 65535.0);
    }
    CHECK(counts[0].midtone != counts[2].midtone);

    // Rendered: the cast image's background is grey unlinked and keeps its cast linked.
    Image image(64, 48, 3);
    std::mt19937 random(5);
    std::uniform_real_distribution<float> noise(0.8F, 1.2F);
    const std::array<float, 3> levels{0.03F, 0.012F, 0.005F};
    for (std::size_t c = 0; c < 3; ++c) {
        for (float& sample : image.plane(c)) {
            sample = levels[c] * noise(random);
        }
    }
    const auto statistics = starbench::image_statistics(image);
    const auto median_levels = [&](const std::vector<DisplayTransfer>& transfers) {
        const std::vector<std::uint32_t> pixels = render(image, {}, transfers, 64, 48);
        std::array<int, 3> medians{};
        for (std::size_t c = 0; c < 3; ++c) {
            std::vector<int> levels_of_channel;
            for (const std::uint32_t pixel : pixels) {
                levels_of_channel.push_back(static_cast<int>((pixel >> (16U - 8U * c)) & 0xFFU));
            }
            std::nth_element(levels_of_channel.begin(),
                             levels_of_channel.begin() +
                                 static_cast<std::ptrdiff_t>(levels_of_channel.size() / 2),
                             levels_of_channel.end());
            medians[c] = levels_of_channel[levels_of_channel.size() / 2];
        }
        return medians;
    };
    const auto apart = median_levels(starbench::suggest_display_transfers(statistics, unlinked));
    for (const int level : apart) {
        CHECK(std::abs(level - 64) <= 1);
    }
    const auto together = median_levels(starbench::suggest_display_transfers(statistics));
    CHECK(together[0] > together[2] + 40);
}

TEST_CASE("display: suggested transfers measure only the shown channels", "[display]") {
    const Image sky = linear_image(160, 120, 3, 3);
    const auto statistics = starbench::image_statistics(sky);
    for (const bool linked : {true, false}) {
        const DisplayStretchSettings settings{.link_channels = linked};
        for (const double alpha : {0.0, 0.5, 1.0}) {
            CAPTURE(linked, alpha);
            starbench::ChannelStatistics further;
            further.finite_count = sky.plane_size();
            further.median = alpha;
            // Colour and an alpha channel: the transfers of the colour image.
            auto four = statistics;
            four.push_back(further);
            const auto colour = starbench::suggest_display_transfers(statistics, settings);
            const auto with_alpha = starbench::suggest_display_transfers(four, settings);
            REQUIRE(with_alpha.size() == 4);
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK(with_alpha[c] == colour[c]);
            }
            CHECK(colour[0] != DisplayTransfer{});
            CHECK(with_alpha[3] == (linked ? colour[0] : DisplayTransfer{}));
            // Grey and an alpha channel: the transfer of the grey image.
            const auto grey =
                starbench::suggest_display_transfers(std::vector{statistics[0]}, settings);
            const auto two =
                starbench::suggest_display_transfers(std::vector{statistics[0], further}, settings);
            REQUIRE(two.size() == 2);
            CHECK(two[0] == grey[0]);
        }
    }
    // Kept in data numbers beside an alpha channel of 1, too.
    starbench::ChannelStatistics counts;
    counts.finite_count = 100;
    counts.median = 1500.0;
    counts.mad = 20.0;
    starbench::ChannelStatistics zero = counts;
    zero.median = 0.0;
    zero.mad = 0.0;
    CHECK(
        starbench::suggest_display_transfers(std::vector{counts, counts, counts, zero})[0].white ==
        65535.0);
}

TEST_CASE("display: wrong arguments are rejected", "[display]") {
    const Image image = starbench::test::varied_image(8, 8, 3);
    std::vector<std::uint32_t> pixels(64);
    const DisplayBuffer buffer{.pixels = pixels, .width = 8, .height = 8, .stride = 8};
    const std::vector<DisplayTransfer> three(3);
    CHECK_NOTHROW(render_display(image, {}, three, buffer));
    CHECK_THROWS_AS(
        render_display(image, {}, {},
                       DisplayBuffer{.pixels = pixels, .width = 8, .height = 9, .stride = 8}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        render_display(image, {}, {},
                       DisplayBuffer{.pixels = pixels, .width = 8, .height = 2, .stride = 7}),
        std::invalid_argument);
    CHECK_THROWS_AS(render_display(image, DisplayView{.scale = 0.0}, {}, buffer),
                    std::invalid_argument);
    CHECK_THROWS_AS(render_display(image,
                                   DisplayView{.scale = std::numeric_limits<double>::infinity()},
                                   {}, buffer),
                    std::invalid_argument);
    CHECK_THROWS_AS(render_display(image, {}, std::vector<DisplayTransfer>(1), buffer),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        render_display(image, {},
                       std::vector<DisplayTransfer>(3, DisplayTransfer{.black = 0.5, .white = 0.5}),
                       buffer),
        std::invalid_argument);
    CHECK_THROWS_AS(render_display(image, {},
                                   std::vector<DisplayTransfer>(3, DisplayTransfer{.midtone = 1.0}),
                                   buffer),
                    std::invalid_argument);

    // An empty image fills the buffer with the outside colour.
    render_display(Image(), {}, {}, buffer, outside);
    CHECK(std::all_of(pixels.begin(), pixels.end(), [](std::uint32_t p) { return p == outside; }));

    // Cancellation.
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(render_display(image, {}, {}, buffer, outside, context),
                    starbench::ProcessCancelled);
}

TEST_CASE("display: stored display functions and transfers", "[display][display_function]") {
    using starbench::display_function_of;
    using starbench::display_transfers_of;
    using starbench::DisplayFunction;
    using starbench::DisplayFunctionChannel;

    // Colour: each transfer to its component, the lightness the identity, and back exactly.
    const std::vector<DisplayTransfer> colour{{.black = 0.001, .midtone = 0.0123, .white = 1.0},
                                              {.black = 0.0, .midtone = 1.0 / 3.0, .white = 0.9},
                                              {.black = 0.1, .midtone = 0.25, .white = 0.2}};
    const DisplayFunction function = display_function_of(colour);
    CHECK(function.channels[0] == DisplayFunctionChannel{0.0123, 0.001, 1.0, 0.0, 1.0});
    CHECK(function.channels[2] == DisplayFunctionChannel{0.25, 0.1, 0.2, 0.0, 1.0});
    CHECK(function.channels[3].identity());
    CHECK(function.name.empty());
    CHECK(display_transfers_of(function, 3) == colour);

    // Grey: one transfer in the first three components, the first one shows it.
    const std::vector<DisplayTransfer> grey{{.black = 0.002, .midtone = 0.04, .white = 1.0}};
    const DisplayFunction grey_function = display_function_of(grey);
    CHECK(grey_function.channels[1] == grey_function.channels[0]);
    CHECK(grey_function.channels[2] == grey_function.channels[0]);
    CHECK(display_transfers_of(grey_function, 1) == grey);
    CHECK(display_transfers_of(function, 1) == std::vector{colour[0]});

    // The range expansion goes into the transfers and back, exactly; the lightness is left out.
    DisplayFunction expanded = function;
    expanded.channels[0].low = -0.2;
    expanded.channels[1].high = 1.5;
    expanded.channels[2].low = -1e-300;
    expanded.channels[2].high = 1e300;
    expanded.channels[3] = {0.1, 0.2, 0.3, -1.0, 2.0};
    const std::vector<DisplayTransfer> expanded_transfers = display_transfers_of(expanded, 3);
    REQUIRE(expanded_transfers.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const DisplayFunctionChannel& stored = expanded.channels[c];
        CHECK(expanded_transfers[c] == DisplayTransfer{.black = stored.shadows,
                                                       .midtone = stored.midtones,
                                                       .white = stored.highlights,
                                                       .low = stored.low,
                                                       .high = stored.high});
    }
    DisplayFunction back = display_function_of(expanded_transfers);
    CHECK(back.channels[3].identity());
    back.channels[3] = expanded.channels[3];
    CHECK(back == expanded);
    CHECK(display_transfers_of(expanded, 1) == std::vector{expanded_transfers[0]});
    // A grey transfer with an expansion is recorded in each of the first three components.
    const DisplayFunction grey_expanded = display_function_of(std::vector{expanded_transfers[0]});
    CHECK(grey_expanded.channels[2] == expanded.channels[0]);

    // The boundary values the specification allows and a transfer shows: m, s and h at the
    // ends of their ranges with s below h, the expansion at its identity.
    DisplayFunction ends;
    ends.channels[0] = {std::nextafter(0.0, 1.0), 0.0, std::nextafter(0.0, 1.0), 0.0, 1.0};
    ends.channels[1] = {std::nextafter(1.0, 0.0), std::nextafter(1.0, 0.0), 1.0, -0.0, 1.0};
    CHECK(display_transfers_of(ends, 3).size() == 3);

    // What shows nothing of the image gives none: equal clipping points (every sample is shown
    // as M(s)), and a midtones balance of 0 or 1 (every sample at one of two levels).
    DisplayFunction flat = function;
    flat.channels[1].shadows = flat.channels[1].highlights;
    CHECK(flat.valid());
    CHECK(display_transfers_of(flat, 3).empty());
    CHECK(display_transfers_of(flat, 1).size() == 1);
    DisplayFunction step = function;
    step.channels[0].midtones = 0.0;
    CHECK(step.valid());
    CHECK(display_transfers_of(step, 1).empty());
    step.channels[0].midtones = 1.0;
    CHECK(step.valid());
    CHECK(display_transfers_of(step, 3).empty());
    CHECK(display_transfers_of(function, 2).empty());
    CHECK(display_transfers_of(DisplayFunction{}, 3) == std::vector<DisplayTransfer>(3));

    CHECK_THROWS_AS(display_function_of(std::vector<DisplayTransfer>(2)), std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector<DisplayTransfer>{}), std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector{DisplayTransfer{.midtone = 0.0}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector{DisplayTransfer{.black = -0.1}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector{DisplayTransfer{.white = 1.5}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector{DisplayTransfer{.low = 0.5}}),
                    std::invalid_argument);
    CHECK_THROWS_AS(display_function_of(std::vector{DisplayTransfer{.high = 0.5}}),
                    std::invalid_argument);
}

// Speed on images of the sizes of the test images of the project (26 megapixels RGB, 61
// megapixels mono), for a 1920 x 1080 view at fit and at 1:1, with and without a transfer. Not
// part of the test run: run with
//     starbench_tests "[.display_speed]"
TEST_CASE("display: speed on large images", "[.display_speed]") {
    struct Case {
        const char* name;
        std::size_t width;
        std::size_t height;
        std::size_t channels;
    };
    for (const Case& size : {Case{"26 MP RGB", 6224, 4168, 3}, Case{"61 MP mono", 9576, 6388, 1}}) {
        const Image image = linear_image(size.width, size.height, size.channels, 1);
        const auto transfers =
            starbench::suggest_display_transfers(starbench::image_statistics(image));
        constexpr std::size_t view_width = 1920;
        constexpr std::size_t view_height = 1080;
        std::vector<std::uint32_t> pixels(view_width * view_height);
        const double fit =
            std::min(static_cast<double>(view_width) / static_cast<double>(size.width),
                     static_cast<double>(view_height) / static_cast<double>(size.height));
        struct Setting {
            const char* name;
            DisplayView view;
            std::size_t width;
            std::size_t height;
        };
        const Setting settings[] = {
            {"fit", DisplayView{.left = 0.0, .top = 0.0, .scale = fit},
             static_cast<std::size_t>(static_cast<double>(size.width) * fit),
             static_cast<std::size_t>(static_cast<double>(size.height) * fit)},
            {"1:1", DisplayView{.left = 1000.0, .top = 1000.0, .scale = 1.0}, view_width,
             view_height},
        };
        for (const Setting& setting : settings) {
            for (const bool stretched : {false, true}) {
                const std::span<const DisplayTransfer> used =
                    stretched ? std::span<const DisplayTransfer>(transfers)
                              : std::span<const DisplayTransfer>();
                std::vector<double> times;
                for (int run = 0; run < 7; ++run) {
                    const auto start = std::chrono::steady_clock::now();
                    render_display(image, setting.view, used,
                                   DisplayBuffer{.pixels = pixels,
                                                 .width = setting.width,
                                                 .height = setting.height,
                                                 .stride = view_width});
                    times.push_back(std::chrono::duration<double, std::milli>(
                                        std::chrono::steady_clock::now() - start)
                                        .count());
                }
                std::sort(times.begin(), times.end());
                std::cout << size.name << ", " << setting.name << " (" << setting.width << " x "
                          << setting.height << "), " << (stretched ? "stretched" : "unstretched")
                          << ": median " << times[times.size() / 2] << " ms, best " << times[0]
                          << " ms\n";
            }
        }
    }
    SUCCEED();
}
