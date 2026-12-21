// SPDX-License-Identifier: GPL-3.0-or-later

// green_cast_removal (SCNR). Expected values follow from the definition at the top of
// engine/src/processes/green_cast_removal.cpp, worked out by hand or in double precision in the
// test: G' = G - amount max(0, G - m) with m the average or the larger of red and blue, and with
// Keep luminance the BT.709 luminance given back by a grey shift or a common factor. The tests
// after those of the first version add red and blue, the mask methods and the CIE lightness.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;

namespace {

using Pixel = std::array<float, 3>;

const Process& removal() {
    const Process* process = starbench::find_process("green_cast_removal");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet settings(double amount, const std::string& reference = "average",
                      const std::string& keep = "off") {
    ParameterSet set = removal().default_parameters();
    set.set("amount", amount);
    set.set("reference", reference);
    set.set("keep_luminance", keep);
    return set;
}

std::vector<Pixel> corrected(const std::vector<Pixel>& pixels, const ParameterSet& set) {
    Image image(pixels.size(), 1, 3);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.at(i, 0, c) = pixels[i][c];
        }
    }
    removal().apply(image, set);
    std::vector<Pixel> result(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            result[i][c] = image.at(i, 0, c);
        }
    }
    return result;
}

Pixel corrected(const Pixel& pixel, const ParameterSet& set) {
    return corrected(std::vector<Pixel>{pixel}, set).front();
}

bool same_bits(const Pixel& a, const Pixel& b) {
    for (std::size_t c = 0; c < 3; ++c) {
        if (std::bit_cast<std::uint32_t>(a[c]) != std::bit_cast<std::uint32_t>(b[c])) {
            return false;
        }
    }
    return true;
}

double luminance(const Pixel& p) {
    return 0.2126 * static_cast<double>(p[0]) + 0.7152 * static_cast<double>(p[1]) +
           0.0722 * static_cast<double>(p[2]);
}

double reference_of(const Pixel& p, const std::string& reference) {
    const auto r = static_cast<double>(p[0]);
    const auto b = static_cast<double>(p[2]);
    return reference == "average" ? (r + b) * 0.5 : std::max(r, b);
}

/// Pixels with random channels from the given range, from the portable bits of mt19937.
std::vector<Pixel> random_pixels(std::size_t count, float low, float high, unsigned seed) {
    std::mt19937 generator(seed);
    std::vector<Pixel> pixels(count);
    for (Pixel& pixel : pixels) {
        for (float& channel : pixel) {
            const double unit = static_cast<double>(generator()) / 4294967296.0;
            channel = static_cast<float>(static_cast<double>(low) +
                                         unit * static_cast<double>(high - low));
        }
    }
    return pixels;
}

double largest(const Pixel& p) {
    return std::max({std::abs(static_cast<double>(p[0])), std::abs(static_cast<double>(p[1])),
                     std::abs(static_cast<double>(p[2]))});
}

const std::vector<std::string> references{"average", "maximum"};
const std::vector<std::string> keeps{"off", "shift", "scale"};

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

} // namespace

TEST_CASE("green_cast_removal declares colour, amount, method and lightness",
          "[green_cast_removal]") {
    const auto& declaration = removal().declaration();
    CHECK(declaration.label == "SCNR");
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);
    REQUIRE(declaration.parameters.size() == 5);
    CHECK(declaration.parameters[0].identifier == "colour");
    CHECK(declaration.parameters[1].identifier == "amount");
    CHECK(declaration.parameters[2].identifier == "reference");
    CHECK(declaration.parameters[3].identifier == "preserve_lightness");
    CHECK(declaration.parameters[4].identifier == "keep_luminance");
    CHECK(declaration.parameters[4].advanced);
    const ParameterSet defaults = removal().default_parameters();
    CHECK(defaults.choice("colour") == "green");
    CHECK(defaults.real("amount") == 1.0);
    CHECK(defaults.choice("reference") == "average");
    CHECK(defaults.boolean("preserve_lightness"));
    CHECK(defaults.choice("keep_luminance") == "lightness");
    ParameterSet set = defaults;
    CHECK_THROWS_AS(set.set("amount", 1.01), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("reference", std::string("green")), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("colour", std::string("yellow")), starbench::ParameterError);
}

TEST_CASE("green_cast_removal with amount 0 changes nothing, bit for bit", "[green_cast_removal]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image image = starbench::test::varied_image(37, 23, channels, 6);
        starbench::test::add_special_values(image, 6);
        const Image original = image;
        for (const auto& reference : references) {
            for (const auto& keep : keeps) {
                removal().apply(image, settings(0.0, reference, keep));
                CHECK(starbench::test::identical(image, original));
            }
        }
    }
}

TEST_CASE("green_cast_removal never changes a pixel with no more green than the reference",
          "[green_cast_removal]") {
    std::vector<Pixel> pixels = random_pixels(3000, -0.3F, 1.3F, 7);
    pixels.push_back({0.4F, 0.4F, 0.4F});
    pixels.push_back({0.2F, 0.3F, 0.4F});
    pixels.push_back({0.6F, 0.6F, 0.1F});
    for (const auto& reference : references) {
        for (const auto& keep : keeps) {
            for (const double amount : {0.5, 1.0}) {
                CAPTURE(reference, keep, amount);
                const auto out = corrected(pixels, settings(amount, reference, keep));
                std::size_t changed = 0;
                for (std::size_t i = 0; i < pixels.size(); ++i) {
                    const auto g = static_cast<double>(pixels[i][1]);
                    if (g <= reference_of(pixels[i], reference)) {
                        CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
                        CHECK(same_bits(out[i], pixels[i]));
                    } else {
                        ++changed;
                    }
                }
                CHECK(changed > 300);
            }
        }
    }
}

TEST_CASE("green_cast_removal lowers green to the reference by the amount",
          "[green_cast_removal]") {
    // Average: m = 0.3, excess 0.2. Maximum: m = 0.4, excess 0.1.
    const Pixel pixel{0.2F, 0.5F, 0.4F};
    const auto expected = [&](double m, double amount) {
        const auto g = static_cast<double>(pixel[1]);
        return static_cast<float>(g - amount * (g - m));
    };
    const double average = (static_cast<double>(pixel[0]) + static_cast<double>(pixel[2])) * 0.5;
    const auto maximum = static_cast<double>(pixel[2]);
    for (const double amount : {1.0, 0.5, 0.25}) {
        CAPTURE(amount);
        CHECK(corrected(pixel, settings(amount)) ==
              Pixel{pixel[0], expected(average, amount), pixel[2]});
        CHECK(corrected(pixel, settings(amount, "maximum")) ==
              Pixel{pixel[0], expected(maximum, amount), pixel[2]});
    }
    // With amount 1 green ends at the reference, up to the rounding of the result.
    const std::vector<Pixel> pixels = random_pixels(3000, 0.0F, 1.0F, 8);
    for (const auto& reference : references) {
        const auto out = corrected(pixels, settings(1.0, reference));
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            CAPTURE(i, reference);
            CHECK(same_bits({out[i][0], 0.0F, out[i][2]}, {pixels[i][0], 0.0F, pixels[i][2]}));
            const double m = reference_of(pixels[i], reference);
            CHECK(static_cast<double>(out[i][1]) <=
                  std::max(m, static_cast<double>(std::nextafter(static_cast<float>(m), 2.0F))));
        }
    }
}

TEST_CASE("green_cast_removal keeps the luminance by a grey shift or a common factor",
          "[green_cast_removal]") {
    const std::vector<Pixel> pixels = random_pixels(3000, 0.0F, 1.0F, 9);
    for (const auto& reference : references) {
        CAPTURE(reference);
        const auto plain = corrected(pixels, settings(0.8, reference));
        const auto shifted = corrected(pixels, settings(0.8, reference, "shift"));
        const auto scaled = corrected(pixels, settings(0.8, reference, "scale"));
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            if (same_bits(plain[i], pixels[i])) {
                continue;
            }
            CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
            const double y = luminance(pixels[i]);
            CHECK(luminance(plain[i]) < y);
            // The stated bound: the rounding of the three results to float.
            CHECK(std::abs(luminance(shifted[i]) - y) <= 0x1p-24 * largest(shifted[i]) + 1e-15);
            CHECK(std::abs(luminance(scaled[i]) - y) <= 0x1p-24 * largest(scaled[i]) + 1e-15);
            // The shift adds the same grey to the corrected pixel: 0.7152 times the green
            // removed.
            const double shift = 0.7152 * (static_cast<double>(pixels[i][1]) - plain[i][1]);
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK_THAT(static_cast<double>(shifted[i][c]) - plain[i][c],
                           Catch::Matchers::WithinAbs(shift, 1e-6));
            }
            // The scale keeps the ratios of the corrected pixel.
            if (pixels[i][0] > 0.01F && pixels[i][2] > 0.01F) {
                CHECK_THAT(static_cast<double>(scaled[i][0]) / scaled[i][2],
                           WithinRel(static_cast<double>(pixels[i][0]) / pixels[i][2], 1e-5));
                CHECK_THAT(static_cast<double>(scaled[i][1]) / scaled[i][0],
                           WithinRel(static_cast<double>(plain[i][1]) / plain[i][0], 1e-5));
            }
        }
    }
    // Where the corrected pixel has no positive luminance, the scale gives way to the shift.
    const Pixel dark{-0.5F, 0.4F, -0.5F};
    const Pixel out = corrected(dark, settings(1.0, "average", "scale"));
    CHECK(out == corrected(dark, settings(1.0, "average", "shift")));
    CHECK(out[0] == out[1]);
    CHECK(out[1] == out[2]);
    CHECK(std::abs(luminance(out) - luminance(dark)) <= 1e-7);
}

TEST_CASE("green_cast_removal keeps NaN and infinities and does not clip", "[green_cast_removal]") {
    for (const auto& keep : keeps) {
        CAPTURE(keep);
        const ParameterSet set = settings(1.0, "average", keep);
        for (const Pixel& pixel : std::vector<Pixel>{{not_a_number, 0.9F, 0.1F},
                                                     {0.1F, infinite, 0.1F},
                                                     {0.1F, 0.9F, -infinite},
                                                     {0.2F, -not_a_number, 0.1F}}) {
            CHECK(same_bits(corrected(pixel, set), pixel));
        }
    }
    // Above 1 and below 0: corrected like any other pixel.
    CHECK(corrected(Pixel{1.25F, 2.0F, 1.75F}, settings(1.0)) == Pixel{1.25F, 1.5F, 1.75F});
    CHECK(corrected(Pixel{-0.5F, 0.0F, -0.25F}, settings(1.0, "maximum")) ==
          Pixel{-0.5F, -0.25F, -0.25F});
    // Not clipped: the scale takes red above 1.
    const Pixel bright = corrected(Pixel{0.9F, 1.0F, 0.1F}, settings(1.0, "average", "scale"));
    CHECK(bright[0] > 1.0F);
    // Too large for a float: infinite.
    const Pixel huge = corrected(Pixel{3e38F, 3.4e38F, 0.0F}, settings(1.0, "average", "scale"));
    CHECK(huge[0] == infinite);
    CHECK(huge[2] == 0.0F);
}

TEST_CASE("green_cast_removal leaves mono images and channels after the third as they are",
          "[green_cast_removal]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        Image image = starbench::test::varied_image(29, 19, channels, 4);
        starbench::test::add_special_values(image, 4);
        const Image before = image;
        removal().apply(image, settings(1.0, "average", "scale"));
        CHECK(starbench::test::identical(image, before));
    }
    Image four(2, 1, 4);
    const std::array<float, 8> samples{0.2F, 0.1F, 0.5F, 0.1F, 0.4F, 0.1F, 0.7F, 0.6F};
    std::copy(samples.begin(), samples.end(), four.samples().begin());
    removal().apply(four, settings(1.0));
    // Pixel 0 becomes (0.2, 0.3, 0.4); pixel 1 has no excess; the fourth channel stays.
    CHECK(four.at(0, 0, 1) ==
          static_cast<float>((static_cast<double>(0.2F) + static_cast<double>(0.4F)) * 0.5));
    CHECK(four.at(1, 0, 1) == 0.1F);
    CHECK(four.at(0, 0, 3) == 0.7F);
    CHECK(four.at(1, 0, 3) == 0.6F);
}

// --- The colour to remove, the protection methods and Preserve lightness ----------------------

namespace {

const std::vector<std::string> colours{"green", "red", "blue"};
const std::vector<std::string> methods{"average", "maximum", "additive_mask", "maximum_mask"};
const std::vector<std::string> all_keeps{"off", "lightness", "shift", "scale"};

/// Settings with Preserve lightness on (keep "lightness", "shift" or "scale") or off ("off").
ParameterSet scnr(const std::string& colour, double amount, const std::string& method,
                  const std::string& keep = "off") {
    ParameterSet set = removal().default_parameters();
    set.set("colour", colour);
    set.set("amount", amount);
    set.set("reference", method);
    set.set("preserve_lightness", keep != "off");
    if (keep != "off") {
        set.set("keep_luminance", keep);
    }
    return set;
}

std::size_t channel_of(const std::string& colour) {
    return colour == "red" ? 0 : (colour == "green" ? 1 : 2);
}

/// The pixel with two channels exchanged.
Pixel swapped(Pixel pixel, std::size_t i, std::size_t j) {
    std::swap(pixel[i], pixel[j]);
    return pixel;
}

/// CIE L*, a* and b* of linear samples with the sRGB matrix of IEC 61966-2-1 and D65, written
/// out here with std::cbrt, independently of the process.
std::array<double, 3> lab_of(const Pixel& p) {
    const auto r = static_cast<double>(p[0]);
    const auto g = static_cast<double>(p[1]);
    const auto b = static_cast<double>(p[2]);
    const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / (0.4124 + 0.3576 + 0.1805);
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / (0.0193 + 0.1192 + 0.9505);
    const double delta = 6.0 / 29.0;
    const auto f = [&](double t) {
        return t > delta * delta * delta ? std::cbrt(t) : t / (3.0 * delta * delta) + 4.0 / 29.0;
    };
    return {116.0 * f(y) - 16.0, 500.0 * (f(x) - f(y)), 200.0 * (f(y) - f(z))};
}

/// The computation of the first version of the process (green only, Reference and Keep
/// luminance), as it was, rounded to float: the reference for settings it stored.
Pixel first_version(const Pixel& pixel, double amount, const std::string& reference,
                    const std::string& keep) {
    const auto r = static_cast<double>(pixel[0]);
    const auto g = static_cast<double>(pixel[1]);
    const auto b = static_cast<double>(pixel[2]);
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
        return pixel;
    }
    const double m = reference == "average" ? (r + b) * 0.5 : std::max(r, b);
    const double excess = g - m;
    if (!(excess > 0.0)) {
        return pixel;
    }
    const double d = amount * excess;
    if (d == 0.0) {
        return pixel;
    }
    const double lowered = g - d;
    if (keep == "scale") {
        const double before = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        const double after = 0.2126 * r + 0.7152 * lowered + 0.0722 * b;
        if (after > 0.0) {
            const double factor = before / after;
            return {static_cast<float>(r * factor), static_cast<float>(lowered * factor),
                    static_cast<float>(b * factor)};
        }
    }
    if (keep != "off") {
        const double shift = 0.7152 * d;
        return {static_cast<float>(r + shift), static_cast<float>(lowered + shift),
                static_cast<float>(b + shift)};
    }
    return {pixel[0], static_cast<float>(lowered), pixel[2]};
}

} // namespace

TEST_CASE("SCNR removes every colour by every method as worked out by hand",
          "[green_cast_removal]") {
    // The removed channel c with the other two a and b (in the order of the image) and amount k:
    // average neutral c - k max(0, c - (a + b) / 2), maximum neutral c - k max(0, c - max(a, b)),
    // the masks w = min(1, a + b) and w = max(a, b) with c (1 - k) (1 - w) + w c. The samples
    // are fractions of powers of 2, so that every step is exact.
    struct Case {
        std::string colour;
        Pixel pixel;
        double amount;
        std::array<float, 4> expected; // average, maximum, additive mask, maximum mask
    };
    const std::vector<Case> cases{
        // c = 0.75, a = 0.25, b = 0.5, k = 0.5: m = 0.375 or 0.5, w = 0.75 or 0.5.
        {"green", {0.25F, 0.75F, 0.5F}, 0.5, {0.5625F, 0.625F, 0.65625F, 0.5625F}},
        {"red", {0.75F, 0.25F, 0.5F}, 0.5, {0.5625F, 0.625F, 0.65625F, 0.5625F}},
        {"blue", {0.25F, 0.5F, 0.75F}, 0.5, {0.5625F, 0.625F, 0.65625F, 0.5625F}},
        // c = 0.875, a = 0.75, b = 0.5, k = 0.5: the additive mask reaches 1 and keeps c.
        {"green", {0.75F, 0.875F, 0.5F}, 0.5, {0.75F, 0.8125F, 0.875F, 0.765625F}},
        {"red", {0.875F, 0.75F, 0.5F}, 0.5, {0.75F, 0.8125F, 0.875F, 0.765625F}},
        {"blue", {0.75F, 0.5F, 0.875F}, 0.5, {0.75F, 0.8125F, 0.875F, 0.765625F}},
        // One pixel (0.5, 0.75, 0.25) with k = 1: each colour has its own level.
        {"green", {0.5F, 0.75F, 0.25F}, 1.0, {0.375F, 0.5F, 0.5625F, 0.375F}},
        {"red", {0.5F, 0.75F, 0.25F}, 1.0, {0.5F, 0.5F, 0.5F, 0.375F}},
        {"blue", {0.5F, 0.75F, 0.25F}, 1.0, {0.25F, 0.25F, 0.25F, 0.1875F}},
    };
    for (const Case& given : cases) {
        for (std::size_t m = 0; m < methods.size(); ++m) {
            CAPTURE(given.colour, given.pixel[0], given.pixel[1], given.pixel[2], methods[m]);
            const Pixel out = corrected(given.pixel, scnr(given.colour, given.amount, methods[m]));
            Pixel expected = given.pixel;
            expected[channel_of(given.colour)] = given.expected[m];
            CHECK(same_bits(out, expected));
        }
    }
}

TEST_CASE("SCNR limits the masks to 0 to 1 and never raises a colour", "[green_cast_removal]") {
    for (const std::string method : {"additive_mask", "maximum_mask"}) {
        CAPTURE(method);
        // Masks below 0 count as 0: c (1 - k), here 0.5 x 0.5.
        CHECK(corrected(Pixel{-0.25F, 0.5F, -0.5F}, scnr("green", 0.5, method)) ==
              Pixel{-0.25F, 0.25F, -0.5F});
        // Masks above 1 count as 1: the colour stays, bit for bit.
        const Pixel bright{1.5F, 0.5F, 2.0F};
        CHECK(same_bits(corrected(bright, scnr("green", 1.0, method)), bright));
        CHECK(same_bits(corrected(bright, scnr("blue", 1.0, method)), bright));
    }
    // A negative colour moves towards 0 and keeps its sign: w = 0.25, -0.5 x 0.5 x 0.75 - 0.125.
    CHECK(corrected(Pixel{0.25F, -0.5F, 0.25F}, scnr("green", 0.5, "maximum_mask")) ==
          Pixel{0.25F, -0.3125F, 0.25F});
    // On random pixels inside and outside 0 to 1 the colour never moves away from 0 and keeps at
    // least 1 - amount of itself.
    const std::vector<Pixel> pixels = random_pixels(3000, -0.5F, 1.5F, 21);
    for (const auto& colour : colours) {
        const std::size_t c = channel_of(colour);
        for (const std::string method : {"additive_mask", "maximum_mask"}) {
            const auto out = corrected(pixels, scnr(colour, 0.7, method));
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                CAPTURE(colour, method, i);
                const auto before = static_cast<double>(pixels[i][c]);
                const auto after = static_cast<double>(out[i][c]);
                CHECK(std::abs(after) <= std::abs(before));
                CHECK(std::abs(after) >= 0.3 * std::abs(before) * (1.0 - 1e-6));
                CHECK((after == 0.0 || (after > 0.0) == (before > 0.0)));
            }
        }
    }
}

TEST_CASE("SCNR on red or blue is SCNR on green with the channels exchanged, bit for bit",
          "[green_cast_removal]") {
    std::vector<Pixel> pixels = random_pixels(3000, -0.3F, 1.3F, 22);
    pixels.push_back({not_a_number, 0.9F, 0.1F});
    pixels.push_back({0.1F, 0.9F, infinite});
    pixels.push_back({0.0F, -0.0F, 0.0F});
    pixels.push_back({0.4F, 0.4F, 0.4F});
    // Exchanging red and green (or green and blue) keeps the order of the other two, so that
    // the average, the maximum and the masks see the same pair. Without Preserve lightness: the
    // ways of keeping it weigh the channels differently.
    for (const auto& method : methods) {
        for (const double amount : {0.4, 1.0}) {
            CAPTURE(method, amount);
            const auto green = corrected(pixels, scnr("green", amount, method));
            for (const auto& [colour, other] :
                 std::vector<std::pair<std::string, std::size_t>>{{"red", 0}, {"blue", 2}}) {
                std::vector<Pixel> exchanged;
                for (const Pixel& pixel : pixels) {
                    exchanged.push_back(swapped(pixel, 1, other));
                }
                const auto out = corrected(exchanged, scnr(colour, amount, method));
                for (std::size_t i = 0; i < pixels.size(); ++i) {
                    CAPTURE(colour, i);
                    CHECK(same_bits(swapped(out[i], 1, other), green[i]));
                }
            }
        }
    }
}

TEST_CASE("SCNR with amount 0 changes nothing for any colour, method or lightness",
          "[green_cast_removal]") {
    for (const std::size_t channels : {std::size_t{3}, std::size_t{4}}) {
        Image image = starbench::test::varied_image(31, 17, channels, 23);
        starbench::test::add_special_values(image, 23);
        const Image original = image;
        for (const auto& colour : colours) {
            for (const auto& method : methods) {
                for (const auto& keep : all_keeps) {
                    CAPTURE(channels, colour, method, keep);
                    removal().apply(image, scnr(colour, 0.0, method, keep));
                    CHECK(starbench::test::identical(image, original));
                }
            }
        }
    }
}

TEST_CASE("SCNR keeps NaN, infinities, mono images and further channels for every setting",
          "[green_cast_removal]") {
    for (const auto& colour : colours) {
        for (const auto& method : methods) {
            for (const auto& keep : all_keeps) {
                CAPTURE(colour, method, keep);
                const ParameterSet set = scnr(colour, 1.0, method, keep);
                for (const Pixel& pixel : std::vector<Pixel>{{not_a_number, 0.9F, 0.1F},
                                                             {0.9F, infinite, 0.1F},
                                                             {0.1F, 0.1F, -infinite},
                                                             {0.2F, -not_a_number, 0.9F}}) {
                    CHECK(same_bits(corrected(pixel, set), pixel));
                }
                Image mono = starbench::test::varied_image(13, 7, 1, 24);
                starbench::test::add_special_values(mono, 24);
                const Image before = mono;
                removal().apply(mono, set);
                CHECK(starbench::test::identical(mono, before));
                Image four(1, 1, 4);
                const std::array<float, 4> samples{0.9F, 0.1F, 0.2F, 0.7F};
                std::copy(samples.begin(), samples.end(), four.samples().begin());
                removal().apply(four, set);
                CHECK(four.at(0, 0, 3) == 0.7F);
            }
        }
    }
}

TEST_CASE("SCNR gives back the luminance with the weight of the removed colour",
          "[green_cast_removal]") {
    // Red: c = 0.75, a = 0.25, b = 0.5, k = 0.5, average: d = 0.1875; blue alike.
    for (const auto& [colour, pixel] : std::vector<std::pair<std::string, Pixel>>{
             {"red", {0.75F, 0.25F, 0.5F}}, {"blue", {0.25F, 0.5F, 0.75F}}}) {
        CAPTURE(colour);
        const std::size_t c = channel_of(colour);
        const double weight = colour == "red" ? 0.2126 : 0.0722;
        Pixel lowered = pixel;
        lowered[c] = 0.5625F;
        const double shift = weight * 0.1875;
        const Pixel shifted = corrected(pixel, scnr(colour, 0.5, "average", "shift"));
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(shifted[i] == static_cast<float>(static_cast<double>(lowered[i]) + shift));
        }
        const double factor = luminance(pixel) / luminance(lowered);
        const Pixel scaled = corrected(pixel, scnr(colour, 0.5, "average", "scale"));
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(scaled[i] == static_cast<float>(static_cast<double>(lowered[i]) * factor));
        }
    }
    // Every colour, method and way: the luminance up to the rounding of the results.
    const std::vector<Pixel> pixels = random_pixels(2000, 0.0F, 1.0F, 25);
    for (const auto& colour : colours) {
        for (const auto& method : methods) {
            for (const std::string keep : {"lightness", "shift", "scale"}) {
                CAPTURE(colour, method, keep);
                const auto out = corrected(pixels, scnr(colour, 0.8, method, keep));
                for (std::size_t i = 0; i < pixels.size(); ++i) {
                    CAPTURE(i);
                    CHECK(std::abs(luminance(out[i]) - luminance(pixels[i])) <=
                          0x1p-22 * largest(out[i]) + 1e-15);
                }
            }
        }
    }
}

TEST_CASE("SCNR preserves CIE L* and keeps a* and b* of the corrected colour",
          "[green_cast_removal]") {
    const std::vector<Pixel> pixels = random_pixels(3000, 0.0F, 1.0F, 26);
    for (const auto& colour : colours) {
        for (const auto& method : methods) {
            CAPTURE(colour, method);
            const auto plain = corrected(pixels, scnr(colour, 0.9, method));
            const auto kept = corrected(pixels, scnr(colour, 0.9, method, "lightness"));
            std::size_t changed = 0;
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                if (same_bits(plain[i], pixels[i])) {
                    CHECK(same_bits(kept[i], pixels[i]));
                    continue;
                }
                ++changed;
                CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
                const auto original = lab_of(pixels[i]);
                const auto lowered = lab_of(plain[i]);
                const auto result = lab_of(kept[i]);
                // Up to the rounding of the samples to float, which f magnifies by up to
                // 116 / (3 (6/29)^2), about 900, in L* (a* and b*: 500 and 200 times f).
                CHECK(lowered[0] < original[0]);
                CHECK(std::abs(result[0] - original[0]) <= 1e-3);
                CHECK(std::abs(result[1] - lowered[1]) <= 5e-3);
                CHECK(std::abs(result[2] - lowered[2]) <= 5e-3);
            }
            CHECK(changed > 300);
        }
    }
    // A corrected grey stays grey, with the luminance of the original.
    const Pixel green{0.5F, 0.75F, 0.5F};
    const Pixel grey = corrected(green, scnr("green", 1.0, "average", "lightness"));
    CHECK_THAT(static_cast<double>(grey[0]), WithinRel(luminance(green), 1e-6));
    CHECK(grey[0] == grey[1]);
    CHECK(grey[1] == grey[2]);
    // In dark pixels, where f of CIE L*a*b* is a straight line, it adds the same grey as the
    // shift, up to rounding.
    const std::vector<Pixel> dark = random_pixels(2000, 0.0F, 0.004F, 27);
    for (const auto& method : methods) {
        const auto lightness = corrected(dark, scnr("green", 1.0, method, "lightness"));
        const auto shifted = corrected(dark, scnr("green", 1.0, method, "shift"));
        for (std::size_t i = 0; i < dark.size(); ++i) {
            CAPTURE(method, i);
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK(std::abs(static_cast<double>(lightness[i][c]) - shifted[i][c]) <= 1e-9);
            }
        }
    }
}

TEST_CASE("SCNR reads settings stored by the first version and gives its results bit for bit",
          "[green_cast_removal]") {
    std::vector<Pixel> pixels = random_pixels(3000, -0.3F, 1.3F, 28);
    pixels.push_back({-0.5F, 0.4F, -0.5F});
    pixels.push_back({3e38F, 3.4e38F, 0.0F});
    pixels.push_back({not_a_number, 0.9F, 0.1F});
    for (const std::string reference : {"average", "maximum"}) {
        for (const std::string keep : {"off", "shift", "scale"}) {
            for (const double amount : {0.3, 1.0}) {
                CAPTURE(reference, keep, amount);
                // A history step of the first version names its three parameters.
                starbench::ProcessStep step;
                step.process = "green_cast_removal";
                step.parameters = {
                    {"amount", amount}, {"reference", reference}, {"keep_luminance", keep}};
                const ParameterSet set = step.parameter_set(removal());
                CHECK(set.choice("colour") == "green");
                CHECK(set.boolean("preserve_lightness") == (keep != "off"));
                CHECK(set.choice("keep_luminance") == (keep == "off" ? "lightness" : keep));
                // A process icon stores them as text, in the order of their names.
                ParameterSet from_text = removal().default_parameters();
                from_text.set_from_text("amount", starbench::parameter_value_text(amount));
                from_text.set_from_text("keep_luminance", keep);
                from_text.set_from_text("reference", reference);
                CHECK(from_text == set);
                const auto out = corrected(pixels, set);
                for (std::size_t i = 0; i < pixels.size(); ++i) {
                    CAPTURE(i, pixels[i][0], pixels[i][1], pixels[i][2]);
                    CHECK(same_bits(out[i], first_version(pixels[i], amount, reference, keep)));
                }
            }
        }
    }
    // "off" is no option of the current version: a set never holds it, and an unknown value is
    // still refused.
    ParameterSet set = removal().default_parameters();
    set.set("keep_luminance", std::string("off"));
    CHECK_FALSE(set.boolean("preserve_lightness"));
    CHECK(set.to_text("keep_luminance") == "lightness");
    CHECK_THROWS_AS(set.set("keep_luminance", std::string("none")), starbench::ParameterError);
}
