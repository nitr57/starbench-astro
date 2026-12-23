// SPDX-License-Identifier: GPL-3.0-or-later

// dynamic_range_compression. The results are compared with those of a plain NumPy implementation
// of the method (tests/make_dynamic_range_compression_reference.py, which wrote
// dynamic_range_compression_reference.h from synthetic images of its own) for the defaults and
// every setting, and checked against what follows from the method without a reference: a flat
// image gives black, plateaus of a staircase are all scaled by one factor, an image narrower than
// every kernel is stretched linearly, layers beyond a kernel wider than the image change nothing,
// the automatic midtones balance keeps the median, two iterations are two single ones with the
// image inverted in between, one iteration is the same with and without inverting, the amount
// mixes linearly, the ringing corrections act on flat images and on a scene too small for their
// smoothings as they are defined and scale a result that leaves 0..1 back into it, samples are
// clipped to 0..1 and special values keep their values, with and without corrections. The result
// depends on the whole image, which the declaration says (not pointwise) and a test shows; it
// does not depend on the number of threads.

#include "dynamic_range_compression_reference.h"
#include "near_grey_images.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
namespace reference = starbench::test::compression_reference;

namespace {

const Process& compression() {
    const Process* process = starbench::find_process("dynamic_range_compression");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters_with(const std::vector<std::pair<std::string, std::string>>& values) {
    ParameterSet set = compression().default_parameters();
    for (const auto& [identifier, text] : values) {
        set.set_from_text(identifier, text);
    }
    return set;
}

Image applied(Image image, const ParameterSet& set, const ExecutionContext& context = {}) {
    compression().apply(image, set, context);
    return image;
}

/// A test image of the reference.
Image reference_image(std::string_view name) {
    for (const reference::Input& input : reference::inputs) {
        if (input.name == name) {
            Image image(input.width, input.height, input.channels);
            REQUIRE(input.codes.size() == image.samples().size());
            for (std::size_t i = 0; i < input.codes.size(); ++i) {
                image.samples()[i] = static_cast<float>(input.codes[i]) / 65536.0F;
            }
            return image;
        }
    }
    FAIL("no reference image " << name);
    return {};
}

ParameterSet case_parameters(const reference::Case& test) {
    ParameterSet set = compression().default_parameters();
    set.set("layers", test.layers);
    set.set("iterations", test.iterations);
    set.set("inverted_iterations", test.inverted_iterations);
    set.set("overdrive", test.overdrive);
    set.set("lightness_mask", test.lightness_mask);
    set.set("midtones", std::string(test.midtones));
    set.set("midtones_balance", test.midtones_balance);
    set.set("fine_ringing", test.fine_ringing);
    set.set("broad_ringing", test.broad_ringing);
    set.set("amount", test.amount);
    set.set("colour", std::string(test.colour));
    set.set("preserve_hue", test.preserve_hue);
    set.set("smoothing", std::string(test.smoothing));
    return set;
}

/// The largest absolute difference and the root mean square difference between two lists.
struct Difference {
    double largest = 0.0;
    double rms = 0.0;
};

Difference difference(std::span<const float> a, std::span<const float> b) {
    REQUIRE(a.size() == b.size());
    Difference result;
    double squares = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const double d = std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
        result.largest = std::max(result.largest, d);
        squares += d * d;
    }
    result.rms = std::sqrt(squares / static_cast<double>(a.size()));
    return result;
}

/// The median of the samples, as the mean of the two middle ones for an even number.
double median_of(std::span<const float> samples) {
    std::vector<float> sorted(samples.begin(), samples.end());
    std::sort(sorted.begin(), sorted.end());
    const std::size_t n = sorted.size();
    return n % 2 == 1 ? static_cast<double>(sorted[n / 2])
                      : (static_cast<double>(sorted[n / 2 - 1]) + sorted[n / 2]) / 2.0;
}

/// A mono image of random samples from 0.1 to 0.9.
Image random_image(std::size_t width, std::size_t height, unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> uniform(0.1F, 0.9F);
    Image image(width, height, 1);
    for (float& v : image.samples()) {
        v = uniform(generator);
    }
    return image;
}

/// Coloured blobs on a dark sky, 96 x 80 pixels, with grey pixels among them: every fourth pixel
/// of every fourth row is grey, one in seven of these pure white. The pixels two further on are
/// grey but for red, which is one step of a 16-bit image brighter.
Image greys_in_colour() {
    Image image(96, 80, 3);
    std::mt19937 generator(21);
    std::uniform_real_distribution<float> level(0.02F, 0.98F);
    const auto blob = [](double x, double y, double cx, double cy, double s) {
        return std::exp(-0.5 * ((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (s * s));
    };
    std::size_t greys = 0;
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const auto fx = static_cast<double>(x);
            const auto fy = static_cast<double>(y);
            image.at(x, y, 0) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 25.0, 30.0, 12.0));
            image.at(x, y, 1) = static_cast<float>(0.1 + 0.7 * blob(fx, fy, 60.0, 25.0, 10.0));
            image.at(x, y, 2) = static_cast<float>(0.1 + 0.8 * blob(fx, fy, 50.0, 58.0, 14.0));
            const bool grey = x % 4 == 0 && y % 4 == 0;
            if (grey || (x % 4 == 2 && y % 4 == 2)) {
                const float value = grey && ++greys % 7 == 0 ? 1.0F : level(generator);
                for (std::size_t c = 0; c < 3; ++c) {
                    image.at(x, y, c) = value;
                }
                if (!grey) {
                    image.at(x, y, 0) += 1.0F / 65535.0F;
                }
            }
        }
    }
    return image;
}

} // namespace

TEST_CASE("dynamic_range_compression declares its parameters", "[dynamic_range_compression]") {
    const starbench::ProcessDeclaration& declaration = compression().declaration();
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    CHECK(identifiers == std::vector<std::string>{
                             "layers", "smoothing", "iterations", "inverted_iterations",
                             "overdrive", "lightness_mask", "midtones", "midtones_balance",
                             "fine_ringing", "broad_ringing", "amount", "colour", "preserve_hue"});
    const ParameterSet defaults = compression().default_parameters();
    CHECK(defaults.integer("layers") == 6);
    CHECK(defaults.choice("smoothing") == "wavelet");
    // Settings stored before the choice existed name no smoothing: they keep the wavelets.
    CHECK(starbench::stored_defaults(declaration).choice("smoothing") == "wavelet");
    CHECK(defaults.integer("iterations") == 1);
    CHECK(defaults.boolean("inverted_iterations"));
    CHECK(defaults.real("overdrive") == 0.0);
    CHECK_FALSE(defaults.boolean("lightness_mask"));
    CHECK(defaults.choice("midtones") == "automatic");
    CHECK(defaults.real("midtones_balance") == 0.5);
    CHECK(defaults.real("fine_ringing") == 0.0);
    CHECK(defaults.real("broad_ringing") == 0.0);
    CHECK(defaults.real("amount") == 1.0);
    CHECK(defaults.choice("colour") == "rgb");
    CHECK_FALSE(defaults.boolean("preserve_hue"));
    // The result depends on the whole image: not pointwise. The GPU implementation gives the
    // CPU's result within 2e-7, bit for bit without the power, the cube root and the hue
    // (dynamic_range_compression_gpu_test.cpp); no fast variant.
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.gpu);
    CHECK(declaration.gpu->tolerance == 2e-7);
    CHECK_FALSE(declaration.fast_gpu);
    // The parameters of the earlier method are gone.
    for (const char* old : {"scales", "strength", "protection", "balance", "passes"}) {
        CHECK(declaration.find_parameter(old) == nullptr);
    }
}

TEST_CASE("dynamic_range_compression matches the reference implementation",
          "[dynamic_range_compression]") {
    for (const reference::Case& test : reference::cases) {
        CAPTURE(std::string(test.name));
        const Image input = reference_image(test.input);
        const Image result = applied(input, case_parameters(test));
        const Difference d = difference(result.samples(), test.expected);
        CAPTURE(d.largest, d.rms);
        // Within the rounding to float, with room for other compilers and libraries: the
        // differences measured were at most 2.4e-7 (root mean square 9e-8) where a kernel is
        // wider than the image, whose J of about -1e7 is kept as float, and 1.8e-7 otherwise,
        // the colour modes included.
        CHECK(d.largest <= 1e-6);
        CHECK(d.rms <= 1e-7);
    }
}

TEST_CASE("dynamic_range_compression makes a flat image black", "[dynamic_range_compression]") {
    // A flat image has the same sum everywhere, which the scaling over the whole image takes to
    // 0; the automatic balance then has a median of 0 and is left out.
    Image flat(23, 17, 3);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.4F);
    for (const char* midtones : {"automatic", "none", "manual"}) {
        CAPTURE(midtones);
        const Image result =
            applied(flat, parameters_with({{"midtones", midtones}, {"midtones_balance", "0.2"}}));
        CHECK(std::all_of(result.samples().begin(), result.samples().end(),
                          [](float v) { return v == 0.0F; }));
    }
    const Image half = applied(flat, parameters_with({{"amount", "0.5"}}));
    CHECK(std::all_of(half.samples().begin(), half.samples().end(),
                      [](float v) { return v == 0.2F; }));
}

TEST_CASE("dynamic_range_compression scales the plateaus of a staircase by one factor",
          "[dynamic_range_compression]") {
    // Plateaus of 0.1 to 0.8, 64 pixels wide, each with an impulse of +0.02. With two layers the
    // sums are 0 on a plateau away from its edges and impulses, so every such pixel becomes
    // level * k with one k for all plateaus; the impulse gains more the closer to white its
    // plateau is.
    constexpr std::size_t width = 8 * 64;
    constexpr std::size_t height = 40;
    Image stairs(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double level = 0.1 * static_cast<double>(x / 64 + 1);
            const bool impulse = x % 64 == 32 && y == 20;
            stairs.plane(0)[y * width + x] = static_cast<float>(level + (impulse ? 0.02 : 0.0));
        }
    }
    const Image result = applied(stairs, parameters_with({{"layers", "2"}, {"midtones", "none"}}));
    std::vector<double> factors;
    std::vector<double> impulse_gains;
    for (std::size_t step = 0; step < 8; ++step) {
        const double level = static_cast<double>(stairs.plane(0)[step * 64 + 16]);
        const double plateau = static_cast<double>(result.plane(0)[5 * width + step * 64 + 16]);
        factors.push_back(plateau / level);
        const std::size_t at = 20 * width + step * 64 + 32;
        const double impulse = static_cast<double>(result.plane(0)[at]);
        impulse_gains.push_back(impulse / static_cast<double>(stairs.plane(0)[at]) -
                                plateau / level);
    }
    for (std::size_t step = 1; step < 8; ++step) {
        CAPTURE(step);
        CHECK(std::abs(factors[step] - factors[0]) < 1e-6);
        // Impulse gain minus plateau gain grows as 1 / (1 - level), to first order in the
        // impulse.
        const double level = 0.1 * (static_cast<double>(step) + 1.0);
        const double expected = impulse_gains[0] * (1.0 - 0.1) / (1.0 - level);
        CHECK(std::abs(impulse_gains[step] - expected) < 0.02 * expected);
    }
    CHECK(factors[0] > 0.0);
    CHECK(factors[0] < 1.0);
}

TEST_CASE("dynamic_range_compression stretches an image narrower than every kernel linearly",
          "[dynamic_range_compression]") {
    // Four samples wide, narrower than the smallest kernel (5 samples): c_1 = 0, so J = 1 -
    // (1 - y) / 1e-7 + (layers - 1) is linear in y, and N = (y - min y) / (max y - min y) up to
    // the rounding of J to float (J reaches about -1e7). With overdrive 1 the result is N.
    const Image narrow = random_image(4, 50, 7);
    const auto [low, high] = std::minmax_element(narrow.samples().begin(), narrow.samples().end());
    const double range = static_cast<double>(*high) - static_cast<double>(*low);
    REQUIRE(range > 0.5);
    for (const char* layers : {"2", "6", "10"}) {
        CAPTURE(layers);
        const Image result = applied(
            narrow,
            parameters_with({{"layers", layers}, {"overdrive", "1"}, {"midtones", "none"}}));
        for (std::size_t i = 0; i < narrow.samples().size(); ++i) {
            const double expected =
                (static_cast<double>(narrow.samples()[i]) - static_cast<double>(*low)) / range;
            CHECK(std::abs(static_cast<double>(result.samples()[i]) - expected) < 1e-6);
        }
    }
}

TEST_CASE("dynamic_range_compression gains nothing from layers beyond a kernel wider than the "
          "image",
          "[dynamic_range_compression]") {
    // 100 samples high: the kernel of layer 6 (129 samples) is the first one wider than the
    // image. Its smoothing is 0, so every further layer adds 1 to J everywhere, which N does
    // not see (up to the rounding of J to float).
    const Image image = random_image(160, 100, 4);
    const Image six = applied(image, parameters_with({{"layers", "6"}, {"midtones", "none"}}));
    const Image five = applied(image, parameters_with({{"layers", "5"}, {"midtones", "none"}}));
    CHECK(difference(six.samples(), five.samples()).largest > 0.01);
    for (const char* layers : {"7", "8", "10"}) {
        CAPTURE(layers);
        const Image more =
            applied(image, parameters_with({{"layers", layers}, {"midtones", "none"}}));
        CHECK(difference(more.samples(), six.samples()).largest < 1e-6);
    }
}

TEST_CASE("dynamic_range_compression keeps the median with the automatic balance",
          "[dynamic_range_compression]") {
    for (const char* name : {"scene", "white", "colour"}) {
        CAPTURE(name);
        const Image input = reference_image(name);
        const Image result = applied(input, compression().default_parameters());
        CHECK(std::abs(median_of(result.samples()) - median_of(input.samples())) < 1e-5);
        const Image unbalanced = applied(input, parameters_with({{"midtones", "none"}}));
        CHECK(median_of(unbalanced.samples()) < median_of(input.samples()) - 0.01);
        // Each iteration brings the median of its result back to that of its input, so several
        // keep it as well; less closely, as the median of an even number of samples is the mean
        // of two, which the balance maps to their mean only approximately.
        for (const char* iterations : {"2", "3"}) {
            CAPTURE(iterations);
            const Image repeated = applied(input, parameters_with({{"iterations", iterations}}));
            CHECK(std::abs(median_of(repeated.samples()) - median_of(input.samples())) < 5e-4);
        }
    }
}

TEST_CASE("dynamic_range_compression repeats the whole pass, balance included, each iteration",
          "[dynamic_range_compression]") {
    // Two iterations, the second on the negative, are two single iterations with the image
    // inverted in between: the midtones balance (automatic: to the median of the pass's input)
    // and then the lightness mask belong to each pass. Three layers fit into the scene. The two
    // differ by the rounding of the image to float in between.
    const Image input = reference_image("scene");
    const auto inverted = [](Image image) {
        for (float& v : image.samples()) {
            v = static_cast<float>(1.0 - static_cast<double>(v));
        }
        return image;
    };
    for (const char* midtones : {"automatic", "manual", "none"}) {
        for (const char* mask : {"false", "true"}) {
            CAPTURE(midtones, mask);
            const std::vector<std::pair<std::string, std::string>> common{
                {"layers", "3"},
                {"midtones", midtones},
                {"midtones_balance", "0.3"},
                {"lightness_mask", mask}};
            std::vector<std::pair<std::string, std::string>> twice = common;
            twice.emplace_back("iterations", "2");
            const Image whole = applied(input, parameters_with(twice));
            const ParameterSet once = parameters_with(common);
            const Image composed = inverted(applied(inverted(applied(input, once)), once));
            CHECK(difference(whole.samples(), composed.samples()).largest < 1e-5);
        }
    }
}

TEST_CASE("dynamic_range_compression inverts nothing with one iteration and mixes linearly",
          "[dynamic_range_compression]") {
    const Image input = reference_image("scene");
    CHECK(starbench::test::identical(
        applied(input, parameters_with({{"inverted_iterations", "false"}})),
        applied(input, parameters_with({{"inverted_iterations", "true"}}))));
    const Image full = applied(input, compression().default_parameters());
    const Image half = applied(input, parameters_with({{"amount", "0.5"}}));
    const Image none = applied(input, parameters_with({{"amount", "0"}}));
    for (std::size_t i = 0; i < input.samples().size(); ++i) {
        const double mean =
            (static_cast<double>(full.samples()[i]) + static_cast<double>(input.samples()[i])) /
            2.0;
        CHECK(std::abs(static_cast<double>(half.samples()[i]) - mean) < 1e-7);
        CHECK(none.samples()[i] == input.samples()[i]);
    }
    // A manual midtone of 0.5 is the same as no balance.
    CHECK(starbench::test::identical(applied(input, parameters_with({{"midtones", "manual"}})),
                                     applied(input, parameters_with({{"midtones", "none"}}))));
}

TEST_CASE("dynamic_range_compression treats mono images and other channel counts together",
          "[dynamic_range_compression]") {
    const Image mono = reference_image("scene");
    // The colour settings do not apply to one channel.
    const Image plain = applied(mono, compression().default_parameters());
    for (const char* colour : {"lightness", "intensity"}) {
        CHECK(starbench::test::identical(applied(mono, parameters_with({{"colour", colour}})),
                                         plain));
    }
    CHECK(starbench::test::identical(applied(mono, parameters_with({{"preserve_hue", "true"}})),
                                     plain));
    // Two channels: one scale for both, so the second, a copy of the first, comes out as the
    // first does, and the result differs from that of one channel alone only through the
    // pooled median (here the same).
    Image two(mono.width(), mono.height(), 2);
    std::copy(mono.samples().begin(), mono.samples().end(), two.plane(0).begin());
    std::copy(mono.samples().begin(), mono.samples().end(), two.plane(1).begin());
    const Image both = applied(two, compression().default_parameters());
    CHECK(difference(both.plane(0), plain.samples()).largest < 1e-6);
    CHECK(std::equal(both.plane(0).begin(), both.plane(0).end(), both.plane(1).begin()));
    // The lightness mask weights each sample of other channel counts by its own value, as in one
    // channel (only red, green and blue have the pixel's lightness).
    const ParameterSet masked = parameters_with({{"lightness_mask", "true"}, {"iterations", "2"}});
    const Image one_masked = applied(mono, masked);
    const Image both_masked = applied(two, masked);
    CHECK(difference(both_masked.plane(0), one_masked.samples()).largest < 1e-6);
    CHECK(std::equal(both_masked.plane(0).begin(), both_masked.plane(0).end(),
                     both_masked.plane(1).begin()));
}

TEST_CASE("dynamic_range_compression keeps greys grey with preserve_hue",
          "[dynamic_range_compression]") {
    const Image input = greys_in_colour();
    const Image plain = applied(input, compression().default_parameters());
    const Image kept = applied(input, parameters_with({{"preserve_hue", "true"}}));
    const auto pixel = [](const Image& image, std::size_t x, std::size_t y) {
        return std::array<float, 3>{image.at(x, y, 0), image.at(x, y, 1), image.at(x, y, 2)};
    };
    const auto spread = [](const std::array<float, 3>& rgb) {
        return std::max({rgb[0], rgb[1], rgb[2]}) - std::min({rgb[0], rgb[1], rgb[2]});
    };
    // The luminance Y with the D50 white, which L* is made of.
    const auto luminance = [](const std::array<float, 3>& rgb) {
        const auto linear = [](float v) {
            const auto value = static_cast<double>(v);
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2225045 * linear(rgb[0]) + 0.7168786 * linear(rgb[1]) + 0.0606169 * linear(rgb[2]);
    };
    std::size_t coloured = 0;
    std::size_t nearly_grey = 0;
    for (std::size_t y = 0; y < input.height(); y += 2) {
        for (std::size_t x = y % 4; x < input.width(); x += 4) {
            CAPTURE(x, y, input.at(x, y, 0));
            const auto treated = pixel(plain, x, y);
            const auto result = pixel(kept, x, y);
            if (y % 4 == 0) {
                // A grey or white pixel: no colour, whatever its surroundings gave it, and the
                // lightness of the treatment.
                CHECK(spread(result) <= 1.2e-7F);
                CHECK(std::abs(luminance(result) - luminance(treated)) <= 1e-6);
                coloured += spread(treated) > 0.02F ? 1U : 0U;
            } else if (spread(treated) > 0.02F) {
                // One step of a 16-bit image off grey: next to no colour.
                CHECK(spread(result) <= 1e-4F);
                ++nearly_grey;
            }
        }
    }
    // The treatment does give such pixels colour.
    CHECK(coloured > 100);
    CHECK(nearly_grey > 100);
}

TEST_CASE("dynamic_range_compression fades the colour of nearly grey pixels with preserve_hue",
          "[dynamic_range_compression]") {
    const auto spread = [](const Image& image, std::size_t x, std::size_t y) {
        const auto [low, high] =
            std::minmax({image.at(x, y, 0), image.at(x, y, 1), image.at(x, y, 2)});
        return high - low;
    };
    // a* and b* with the D50 white.
    const auto a_and_b = [](const Image& image, std::size_t x, std::size_t y) {
        constexpr std::array<std::array<double, 3>, 3> matrix{{{0.4360747, 0.3850649, 0.1430804},
                                                               {0.2225045, 0.7168786, 0.0606169},
                                                               {0.0139322, 0.0971045, 0.7141733}}};
        std::array<double, 3> f{};
        for (std::size_t row = 0; row < 3; ++row) {
            double sum = 0.0;
            for (std::size_t c = 0; c < 3; ++c) {
                const auto v = static_cast<double>(image.at(x, y, c));
                sum += matrix[row][c] *
                       (v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4));
            }
            const double t = sum / (matrix[row][0] + matrix[row][1] + matrix[row][2]);
            f[row] = t > 216.0 / 24389.0 ? std::cbrt(t) : (24389.0 / 27.0 * t + 16.0) / 116.0;
        }
        return std::array<double, 2>{500.0 * (f[0] - f[1]), 200.0 * (f[1] - f[2])};
    };

    // The colour rises smoothly from none at 2^-20 to that of the treatment at 2^-8.
    const Image input = starbench::test::off_grey_pixels();
    const Image plain = applied(input, compression().default_parameters());
    const Image kept = applied(input, parameters_with({{"preserve_hue", "true"}}));
    std::array<std::size_t, starbench::test::off_grey_ranges.size()> checked{};
    std::size_t number = 0;
    for (std::size_t y = 0; y < input.height(); y += 4) {
        for (std::size_t x = 0; x < input.width(); x += 4) {
            const std::size_t kind = number++ % checked.size();
            const auto treated = a_and_b(plain, x, y);
            const double chroma = std::hypot(treated[0], treated[1]);
            const auto clipped = [&](std::size_t c) {
                return kept.at(x, y, c) <= 0.0F || kept.at(x, y, c) >= 1.0F;
            };
            if (chroma < 1.0 || clipped(0) || clipped(1) || clipped(2)) {
                continue;
            }
            const double range = static_cast<double>(spread(input, x, y));
            CAPTURE(x, y, range, chroma);
            const double t = std::clamp((range - 0x1p-20) / (0x1p-8 - 0x1p-20), 0.0, 1.0);
            const double weight = t * t * (3.0 - 2.0 * t);
            const auto result = a_and_b(kept, x, y);
            const auto before = a_and_b(input, x, y);
            const double scale = weight * chroma / std::hypot(before[0], before[1]);
            CHECK(std::abs(result[0] - scale * before[0]) <= 2e-3);
            CHECK(std::abs(result[1] - scale * before[1]) <= 2e-3);
            // From one step of an 8-bit image on nothing is taken away.
            CHECK((weight == 1.0) == (kind >= 6));
            ++checked[kind];
        }
    }
    for (const std::size_t count : checked) {
        CHECK(count > 10);
    }

    // The noise of a bright core does not choose its colours.
    const Image core = starbench::test::near_grey_core();
    const Image core_plain = applied(core, compression().default_parameters());
    const Image core_kept = applied(core, parameters_with({{"preserve_hue", "true"}}));
    float largest = 0.0F;
    float largest_plain = 0.0F;
    for (std::size_t y = 0; y < core.height(); ++y) {
        for (std::size_t x = 0; x < core.width(); ++x) {
            if (starbench::test::in_near_grey_core(x, y)) {
                largest = std::max(largest, spread(core_kept, x, y));
                largest_plain = std::max(largest_plain, spread(core_plain, x, y));
            }
        }
    }
    CHECK(largest_plain > 0.05F);
    CHECK(largest <= 1e-3F);
}

TEST_CASE("dynamic_range_compression clips to 0..1 and keeps special values",
          "[dynamic_range_compression]") {
    const Image input = reference_image("colour");
    // The mask in RGB: a pixel with a special sample has no lightness, its other samples weight
    // by their own values.
    for (const auto& [colour, fine, broad, mask] :
         {std::tuple{"rgb", "0", "0", "false"}, std::tuple{"lightness", "0", "0", "false"},
          std::tuple{"intensity", "0", "0", "false"}, std::tuple{"rgb", "0.03", "0.4", "false"},
          std::tuple{"lightness", "0.5", "0", "false"}, std::tuple{"intensity", "0", "1", "false"},
          std::tuple{"rgb", "0", "0", "true"}, std::tuple{"rgb", "0.03", "0.4", "true"}}) {
        CAPTURE(colour, fine, broad, mask);
        const ParameterSet set = parameters_with({{"colour", colour},
                                                  {"fine_ringing", fine},
                                                  {"broad_ringing", broad},
                                                  {"lightness_mask", mask},
                                                  {"iterations", "2"}});
        // Samples beyond 0..1 count as 0 and 1, where they are.
        Image beyond = input;
        Image limits = input;
        beyond.plane(0)[40] = 1.7F;
        limits.plane(0)[40] = 1.0F;
        beyond.plane(2)[200] = -0.3F;
        limits.plane(2)[200] = 0.0F;
        CHECK(starbench::test::identical(applied(beyond, set), applied(limits, set)));

        // NaN and infinities keep their values and do not spread.
        Image special = input;
        special.plane(1)[100] = std::numeric_limits<float>::quiet_NaN();
        special.plane(0)[300] = std::numeric_limits<float>::infinity();
        special.plane(2)[301] = -std::numeric_limits<float>::infinity();
        const Image result = applied(special, set);
        const bool whole_pixels = std::string(colour) != "rgb";
        const std::size_t count = input.plane_size();
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < count; ++i) {
                const float before = special.plane(c)[i];
                const float after = result.plane(c)[i];
                const bool kept =
                    !std::isfinite(before) || (whole_pixels && (i == 100 || i == 300 || i == 301));
                if (kept) {
                    CHECK((after == before || (std::isnan(after) && std::isnan(before))));
                } else {
                    CHECK(std::isfinite(after));
                    CHECK(after >= 0.0F);
                    CHECK(after <= 1.0F);
                }
            }
        }
    }
}

TEST_CASE("dynamic_range_compression corrects ringing as the corrections are defined",
          "[dynamic_range_compression]") {
    // A flat image becomes black (the test above). Its ratio of result to input is the same
    // everywhere, so the fine correction changes nothing; its measure A of the broad correction
    // is the same everywhere, so the broad correction adds its whole value, up to white.
    Image flat(23, 17, 3);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.4F);
    const auto all_equal = [](const Image& image, float value) {
        return std::all_of(image.samples().begin(), image.samples().end(),
                           [value](float v) { return v == value; });
    };
    CHECK(all_equal(applied(flat, parameters_with({{"fine_ringing", "0.5"}})), 0.0F));
    CHECK(all_equal(applied(flat, parameters_with({{"broad_ringing", "0.3"}})), 0.3F));
    CHECK(all_equal(
        applied(flat, parameters_with({{"fine_ringing", "0.2"}, {"broad_ringing", "1"}})), 1.0F));

    // Where every smoothing of the broad correction is wider than the image (six layers on 36 x
    // 24 pixels), A is 3 x, and the correction maps the result x linearly: the least x gains
    // the whole value, the greatest nothing.
    const Image scene = reference_image("scene");
    const Image plain = applied(scene, parameters_with({{"midtones", "none"}}));
    const Image broad =
        applied(scene, parameters_with({{"midtones", "none"}, {"broad_ringing", "0.2"}}));
    const auto [least, greatest] =
        std::minmax_element(plain.samples().begin(), plain.samples().end());
    const double low = *least;
    const double high = *greatest;
    REQUIRE(high > low);
    REQUIRE(low + 0.2 <= 1.0);
    double largest = 0.0;
    for (std::size_t i = 0; i < plain.sample_count(); ++i) {
        const double x = plain.samples()[i];
        const double expected = x + 0.2 * (1.0 - (x - low) / (high - low));
        largest = std::max(largest, std::abs(expected - broad.samples()[i]));
    }
    CHECK(largest <= 1e-6);

    // A strong fine correction leaves the range from black to white, and the result is scaled
    // back to exactly that range.
    const Image strong =
        applied(scene, parameters_with({{"midtones", "none"}, {"fine_ringing", "0.4"}}));
    const auto [darkest, brightest] =
        std::minmax_element(strong.samples().begin(), strong.samples().end());
    CHECK(*darkest >= 0.0F);
    CHECK(*darkest <= 1e-6F);
    CHECK(*brightest <= 1.0F);
    CHECK(*brightest >= 1.0F - 1e-6F);
}

TEST_CASE("dynamic_range_compression gives the same result with any number of threads",
          "[dynamic_range_compression]") {
    // Large enough for several blocks of the parallel loops.
    Image colour = starbench::test::varied_image(301, 257, 3, 9);
    Image special = colour;
    starbench::test::add_special_values(special, 4);
    for (const auto& set : {compression().default_parameters(),
                            parameters_with({{"colour", "lightness"}, {"iterations", "2"}}),
                            parameters_with({{"colour", "intensity"}, {"lightness_mask", "true"}}),
                            parameters_with({{"preserve_hue", "true"}, {"layers", "3"}}),
                            parameters_with({{"fine_ringing", "0.02"}, {"broad_ringing", "0.3"}}),
                            parameters_with({{"colour", "lightness"}, {"fine_ringing", "0.3"}})}) {
        for (const Image* image : {&colour, &special}) {
            ExecutionContext one;
            one.thread_limit = 1;
            const Image single = applied(*image, set, one);
            CHECK_FALSE(starbench::test::identical(single, *image));
            for (const unsigned threads : {2U, 5U, 0U}) {
                CAPTURE(threads);
                ExecutionContext context;
                context.thread_limit = threads;
                CHECK(starbench::test::identical(applied(*image, set, context), single));
            }
        }
    }
}

TEST_CASE("dynamic_range_compression depends on the whole image", "[dynamic_range_compression]") {
    // A part of the image treated alone is not the same part of the image treated whole: the
    // sums are scaled by their extremes over the whole image and the balance measures its
    // median. A preview therefore has to be computed on the whole image (the program does so
    // for every process that is not pointwise; app/tests/quick_preview_test.cpp checks it).
    // Three layers, whose kernels all fit into the scene.
    const ParameterSet set = parameters_with({{"layers", "3"}});
    const Image input = reference_image("scene");
    const Image whole = applied(input, set);
    constexpr std::size_t left = 2;
    constexpr std::size_t top = 3;
    constexpr std::size_t width = 14;
    constexpr std::size_t height = 10;
    Image part(width, height, 1);
    Image expected(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            part.plane(0)[y * width + x] = input.plane(0)[(y + top) * input.width() + x + left];
            expected.plane(0)[y * width + x] = whole.plane(0)[(y + top) * input.width() + x + left];
        }
    }
    const Image alone = applied(part, set);
    CHECK(difference(alone.samples(), expected.samples()).largest > 0.01);
    // One dark pixel far from the part, in the corner, changes the part: it sets the smallest
    // sum.
    Image darker = input;
    darker.plane(0)[(input.height() - 1) * input.width() + input.width() - 1] = 0.0F;
    const Image changed = applied(darker, set);
    double largest = 0.0;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = (y + top) * input.width() + x + left;
            largest = std::max(largest, std::abs(static_cast<double>(changed.plane(0)[i]) -
                                                 static_cast<double>(whole.plane(0)[i])));
        }
    }
    CHECK(largest > 0.01);
}

// --- The median smoothing -----------------------------------------------------------------------

namespace {

constexpr std::size_t field_side = 160;

/// The places of the stars of the made-up field: a grid of 4 x 3, the middle ones on the core.
std::vector<std::pair<double, double>> field_stars() {
    std::vector<std::pair<double, double>> stars;
    for (std::size_t k = 0; k < 12; ++k) {
        stars.emplace_back(22.0 + 38.0 * static_cast<double>(k % 4),
                           35.0 + 45.0 * static_cast<double>(k / 4));
    }
    return stars;
}

/// A made-up field: a sky with a slope and noise, the core of a galaxy of the given peak, and,
/// with stars, stars close to white of a Gaussian profile (sigma 1.4 pixels) at field_stars.
Image star_field(std::size_t channels, double core, bool stars) {
    Image image(field_side, field_side, channels);
    std::mt19937 generator(31);
    std::uniform_real_distribution<double> noise(-0.004, 0.004);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < field_side; ++y) {
            for (std::size_t x = 0; x < field_side; ++x) {
                const double dx = static_cast<double>(x) - 80.0;
                const double dy = static_cast<double>(y) - 80.0;
                double v = 0.1 + 0.03 * static_cast<double>(x) / 159.0 +
                           core * std::exp(-(dx * dx + dy * dy) / (2.0 * 40.0 * 40.0));
                if (stars) {
                    for (const auto& [sx, sy] : field_stars()) {
                        const double rx = static_cast<double>(x) - sx;
                        const double ry = static_cast<double>(y) - sy;
                        v += 0.9 * std::exp(-(rx * rx + ry * ry) / (2.0 * 1.4 * 1.4));
                    }
                }
                v += noise(generator) + 0.02 * static_cast<double>(c);
                image.plane(c)[y * field_side + x] = static_cast<float>(std::clamp(v, 0.0, 1.0));
            }
        }
    }
    return image;
}

/// The dark rings the stars leave, without the midtones balance. Then the result is y N, N an
/// affine function of the sums J whose coefficients depend on the extremes of J over the image,
/// which the stars change; where a star does not reach, the result with stars is therefore
/// a w + b y of the result w of the same field without stars and its input y. a and b are fitted
/// by least squares farther than 20 pixels from every star; the rest, averaged over rings one
/// pixel wide from 5 to 12 pixels around each star (where a star adds less than 0.002 to the
/// input), is what the star did to its surroundings. For each star the deepest ring below 0,
/// summed over the stars and the channels.
double ring_depth(const Image& with, const Image& without, const Image& input) {
    const std::vector<std::pair<double, double>> stars = field_stars();
    const std::size_t count = with.plane_size();
    double total = 0.0;
    for (std::size_t c = 0; c < with.channels(); ++c) {
        const auto at = [&](const Image& image, std::size_t i) {
            return static_cast<double>(image.plane(c)[i]);
        };
        // The normal equations of with = a without + b input far from the stars.
        double ww = 0.0;
        double wy = 0.0;
        double yy = 0.0;
        double tw = 0.0;
        double ty = 0.0;
        std::vector<double> nearest(count, 1e9);
        for (std::size_t i = 0; i < count; ++i) {
            const auto x = static_cast<double>(i % field_side);
            const auto y = static_cast<double>(i / field_side);
            for (const auto& [sx, sy] : stars) {
                nearest[i] = std::min(nearest[i], std::hypot(x - sx, y - sy));
            }
            if (nearest[i] > 20.0) {
                const double w = at(without, i);
                const double v = at(input, i);
                const double t = at(with, i);
                ww += w * w;
                wy += w * v;
                yy += v * v;
                tw += t * w;
                ty += t * v;
            }
        }
        const double determinant = ww * yy - wy * wy;
        const double a = (tw * yy - ty * wy) / determinant;
        const double b = (ww * ty - wy * tw) / determinant;
        for (const auto& [sx, sy] : stars) {
            std::array<double, 13> sums{};
            std::array<double, 13> counts{};
            for (std::size_t i = 0; i < count; ++i) {
                const double distance = std::hypot(static_cast<double>(i % field_side) - sx,
                                                   static_cast<double>(i / field_side) - sy);
                const auto ring = static_cast<std::size_t>(distance);
                if (ring >= 5 && ring <= 12) {
                    sums[ring] += at(with, i) - (a * at(without, i) + b * at(input, i));
                    counts[ring] += 1.0;
                }
            }
            double deepest = 0.0;
            for (std::size_t ring = 5; ring <= 12; ++ring) {
                deepest = std::max(deepest, -sums[ring] / counts[ring]);
            }
            total += deepest;
        }
    }
    return total;
}

} // namespace

TEST_CASE("dynamic_range_compression with medians leaves fewer dark rings around stars",
          "[dynamic_range_compression][median]") {
    // Stars close to white: the wavelets smooth each star into its surroundings, which then lie
    // closer to white than they are, and the treatment darkens them into a ring; the medians of
    // the discs leave the star out of the surroundings once it fills less than half a disc. On
    // the sky the rings were 6 to 30 times shallower with the medians (4 to 6 layers). On the
    // slope of a bright core a star that fills part of a disc moves its median by a few ranks
    // along the slope: with 4 layers the rings were still 3 times shallower, with 5 layers 1.5
    // times deeper and with 6 a little shallower than with the wavelets.
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const double core : {0.0, 0.4}) {
            for (const char* layers : {"4", "5", "6"}) {
                CAPTURE(channels, core, layers);
                const Image with = star_field(channels, core, true);
                const Image without = star_field(channels, core, false);
                const auto depth = [&](const char* smoothing) {
                    const ParameterSet set = parameters_with(
                        {{"layers", layers}, {"smoothing", smoothing}, {"midtones", "none"}});
                    return ring_depth(applied(with, set), applied(without, set), without);
                };
                const double wavelets = depth("wavelet");
                const double medians = depth("median");
                CAPTURE(wavelets, medians);
                CHECK(wavelets > 0.0);
                if (core == 0.0) {
                    CHECK(medians < 0.25 * wavelets);
                } else if (std::string(layers) == "4") {
                    CHECK(medians < 0.5 * wavelets);
                } else {
                    CHECK(medians < 2.0 * wavelets);
                }
            }
        }
    }
}

TEST_CASE("dynamic_range_compression with medians: flat images, special values, threads",
          "[dynamic_range_compression][median]") {
    // The wavelets stay the default, and naming them changes nothing.
    const Image scene = reference_image("scene");
    CHECK(starbench::test::identical(applied(scene, parameters_with({{"smoothing", "wavelet"}})),
                                     applied(scene, compression().default_parameters())));
    CHECK_FALSE(
        starbench::test::identical(applied(scene, parameters_with({{"smoothing", "median"}})),
                                   applied(scene, compression().default_parameters())));

    // A flat image has the same sums everywhere: black, and the broad correction adds its value.
    Image flat(23, 17, 3);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.4F);
    for (const char* midtones : {"automatic", "none", "manual"}) {
        CAPTURE(midtones);
        const Image result =
            applied(flat, parameters_with({{"smoothing", "median"}, {"midtones", midtones}}));
        CHECK(std::all_of(result.samples().begin(), result.samples().end(),
                          [](float v) { return v == 0.0F; }));
    }
    const Image lifted =
        applied(flat, parameters_with({{"smoothing", "median"}, {"broad_ringing", "0.3"}}));
    CHECK(std::all_of(lifted.samples().begin(), lifted.samples().end(),
                      [](float v) { return v == 0.3F; }));

    // NaN and infinities keep their values, in every colour mode, with the mask and the
    // corrections; the other samples stay finite within 0..1.
    const Image input = reference_image("colour");
    for (const char* colour : {"rgb", "lightness", "intensity"}) {
        CAPTURE(colour);
        const ParameterSet set = parameters_with({{"smoothing", "median"},
                                                  {"layers", "4"},
                                                  {"colour", colour},
                                                  {"lightness_mask", "true"},
                                                  {"iterations", "2"},
                                                  {"fine_ringing", "0.02"},
                                                  {"broad_ringing", "0.3"}});
        Image special = input;
        special.plane(1)[100] = std::numeric_limits<float>::quiet_NaN();
        special.plane(0)[300] = std::numeric_limits<float>::infinity();
        special.plane(2)[301] = -std::numeric_limits<float>::infinity();
        const Image result = applied(special, set);
        const bool whole_pixels = std::string(colour) != "rgb";
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < input.plane_size(); ++i) {
                const float before = special.plane(c)[i];
                const float after = result.plane(c)[i];
                if (!std::isfinite(before) ||
                    (whole_pixels && (i == 100 || i == 300 || i == 301))) {
                    CHECK((after == before || (std::isnan(after) && std::isnan(before))));
                } else {
                    CHECK(std::isfinite(after));
                    CHECK(after >= 0.0F);
                    CHECK(after <= 1.0F);
                }
            }
        }
    }

    // The same result with any number of threads, with and without special values.
    const Image colour = starbench::test::varied_image(301, 257, 3, 9);
    Image special = colour;
    starbench::test::add_special_values(special, 4);
    for (const auto& set : {parameters_with({{"smoothing", "median"}, {"layers", "5"}}),
                            parameters_with({{"smoothing", "median"},
                                             {"colour", "lightness"},
                                             {"layers", "3"},
                                             {"fine_ringing", "0.02"},
                                             {"broad_ringing", "0.3"}})}) {
        for (const Image* image : {&colour, static_cast<const Image*>(&special)}) {
            ExecutionContext one;
            one.thread_limit = 1;
            const Image single = applied(*image, set, one);
            CHECK_FALSE(starbench::test::identical(single, *image));
            for (const unsigned threads : {3U, 0U}) {
                CAPTURE(threads);
                ExecutionContext context;
                context.thread_limit = threads;
                CHECK(starbench::test::identical(applied(*image, set, context), single));
            }
        }
    }
}
