// SPDX-License-Identifier: GPL-3.0-or-later

// adaptive_histogram_equalisation. The results are compared bit for bit with those of a plain
// NumPy implementation of the rule (tests/make_adaptive_histogram_equalisation_reference.py,
// which wrote adaptive_histogram_equalisation_reference.h from synthetic images of its own), and
// checked against what follows from the rule without a reference: neutral settings return the
// image, a constant image stays constant at the level the rule gives, a contrast limit just above
// 1 changes little, a sample rises with its value within its bin at a limited slope, the result
// has no edges along the lines of the nodes and moves with the image by a node spacing, special
// values and values outside 0..1 keep their values, an image smaller than the region is
// equalised as a whole, mono, grey and colour images agree, the colour rule keeps every channel
// at or below max(1, input) and follows with_brightness near black, Region Automatic is Region
// Fixed with the size it computes, the parameter check refuses sizes that are no multiple of 4,
// and the result does not depend on the number of threads.

#include "adaptive_histogram_equalisation_reference.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale_reference.h"
#include "processes/adaptive_histogram_equalisation.h"
#include "test_random.h"
#include "test_support.h"

#include <starbench/flux_scale.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::identical;
using starbench::test::TestRandom;
namespace reference = starbench::test::equalisation_reference;

namespace {

const Process& equalisation() {
    const Process* process = starbench::find_process("adaptive_histogram_equalisation");
    REQUIRE(process != nullptr);
    return *process;
}

/// The defaults with the given values, as the command line reads them.
ParameterSet parameters_with(const std::vector<std::pair<std::string, std::string>>& values) {
    ParameterSet set = equalisation().default_parameters();
    for (const auto& [identifier, text] : values) {
        set.set_from_text(identifier, text);
    }
    return set;
}

Image applied(Image image, const ParameterSet& set, const ExecutionContext& context = {}) {
    equalisation().apply(image, set, context);
    return image;
}

std::uint32_t bits(float value) { return std::bit_cast<std::uint32_t>(value); }

/// A test image of the reference.
Image reference_image(std::string_view name) {
    for (const reference::Input& input : reference::inputs) {
        if (input.name != name) {
            continue;
        }
        Image image(input.width, input.height, input.channels);
        REQUIRE(input.codes.size() == image.samples().size());
        for (std::size_t i = 0; i < input.codes.size(); ++i) {
            const std::int32_t code = input.codes[i];
            float& sample = image.samples()[i];
            if (code == reference::nan_code) {
                sample = std::numeric_limits<float>::quiet_NaN();
            } else if (code == reference::positive_infinity_code) {
                sample = std::numeric_limits<float>::infinity();
            } else if (code == reference::negative_infinity_code) {
                sample = -std::numeric_limits<float>::infinity();
            } else {
                sample = static_cast<float>(code) / 65536.0F;
            }
        }
        return image;
    }
    FAIL("no reference image " << name);
    return {};
}

/// A sample from low to high, scaled and rounded as libstdc++ does for a uniform float, so
/// that the images the limits were measured on stay.
float uniform(TestRandom& random, float low, float high) {
    return random.unit_float() * (high - low) + low;
}

/// A mono or colour image of random samples from low to high.
Image random_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                   float low = 0.05F, float high = 0.95F) {
    TestRandom random(seed);
    Image image(width, height, channels);
    for (float& sample : image.samples()) {
        sample = uniform(random, low, high);
    }
    return image;
}

/// A smooth mono image with areas of different structure: a slope, waves of two lengths that
/// grow towards one side, and a bright extended object.
Image smooth_scene(std::size_t width, std::size_t height) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            const double dx = fx - 0.6 * static_cast<double>(width);
            const double dy = fy - 0.4 * static_cast<double>(height);
            const double share = fx / static_cast<double>(width);
            const double value =
                0.25 + 0.15 * share + 0.08 * share * std::sin(fx / 7.3) * std::cos(fy / 11.1) +
                0.05 * std::sin((fx + 2.0 * fy) / 23.0) +
                0.35 * std::exp(-(dx * dx + dy * dy) / (2.0 * 30.0 * 30.0));
            image.plane(0)[y * width + x] = static_cast<float>(value);
        }
    }
    return image;
}

/// The level of a constant image of value v (or of a single valid sample) after the rule: one
/// occupied bin b, the fraction f in it, P / N = (S - 1) / (n - 1), so that the curve at v is
/// v + (S - 1) / (n - 1) (f - v), mixed with the amount.
double constant_level(double v, std::size_t bins, double limit, double amount) {
    const double n = static_cast<double>(bins);
    const double f = v * n - std::floor(v * n);
    const double mapped = v + (limit - 1.0) / (n - 1.0) * (f - v);
    return v + amount * (mapped - v);
}

/// The largest and smallest sample of a plane.
std::pair<float, float> range_of(std::span<const float> plane) {
    const auto [low, high] = std::minmax_element(plane.begin(), plane.end());
    return {*low, *high};
}

} // namespace

TEST_CASE("adaptive_histogram_equalisation declares its parameters",
          "[adaptive_histogram_equalisation]") {
    const starbench::ProcessDeclaration& declaration = equalisation().declaration();
    CHECK(declaration.label == "Adaptive Histogram Equalisation");
    CHECK(declaration.description.find(
              "contrast-limited adaptive histogram equalisation (CLAHE)") != std::string::npos);
    // Linear and flux calibrated only with the neutral settings (tested below).
    CHECK(declaration.keeps_linearity);
    CHECK(declaration.keeps_flux_scale);
    CHECK(declaration.changes_linearity_with);
    CHECK(declaration.changes_flux_scale_with);
    CHECK(declaration.assumes_unit_range);
    CHECK_FALSE(declaration.pointwise);
    CHECK(declaration.keeps_size);
    CHECK(declaration.reduced_preview == starbench::ReducedPreview::full);
    // On a GPU device bit for bit (adaptive_histogram_equalisation_gpu_test.cpp).
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);
    REQUIRE(declaration.parameters.size() == 5);
    const std::array<std::string_view, 5> identifiers{"region", "region_size", "contrast_limit",
                                                      "amount", "colour"};
    const std::array<bool, 5> advanced{false, false, false, true, true};
    for (std::size_t i = 0; i < identifiers.size(); ++i) {
        CHECK(declaration.parameters[i].identifier == identifiers[i]);
        CHECK(declaration.parameters[i].advanced == advanced[i]);
    }
    const ParameterSet defaults = equalisation().default_parameters();
    CHECK(defaults.choice("region") == "fixed");
    CHECK(defaults.integer("region_size") == 256);
    CHECK(defaults.real("contrast_limit") == 2.0);
    CHECK(defaults.real("amount") == 0.5);
    CHECK(defaults.choice("colour") == "brightness");
    const auto& size = std::get<starbench::IntegerParameter>(declaration.parameters[1].kind);
    CHECK(size.minimum == 64);
    CHECK(size.maximum == 4096);
    CHECK(size.step == 4);
    CHECK(size.unit == "px");
    REQUIRE(declaration.parameters[1].used_when.has_value());
    CHECK(declaration.parameters[1].used_when->parameter == "region");
    CHECK(declaration.parameters[1].used_when->options == std::vector<std::string>{"fixed"});
    const auto& limit = std::get<starbench::RealParameter>(declaration.parameters[2].kind);
    CHECK(limit.minimum == 1.0);
    CHECK(limit.maximum == 10.0);
    CHECK(limit.step == 0.1);
    const auto& amount = std::get<starbench::RealParameter>(declaration.parameters[3].kind);
    CHECK(amount.minimum == 0.0);
    CHECK(amount.maximum == 1.0);
    CHECK(amount.step == 0.01);
}

TEST_CASE("adaptive_histogram_equalisation matches the reference implementation bit for bit",
          "[adaptive_histogram_equalisation]") {
    for (const reference::Case& test : reference::cases) {
        CAPTURE(std::string(test.name));
        const Image input = reference_image(test.input);
        ParameterSet set = equalisation().default_parameters();
        set.set("region_size", test.region_size);
        set.set("contrast_limit", test.contrast_limit);
        set.set("amount", test.amount);
        set.set("colour", std::string(test.colour));
        const Image result = applied(input, set);
        REQUIRE(result.samples().size() == test.expected.size());
        std::size_t different = 0;
        std::size_t first = 0;
        for (std::size_t i = 0; i < test.expected.size(); ++i) {
            const float got = result.samples()[i];
            const float want = test.expected[i];
            const bool same = std::isnan(want) ? std::isnan(got) : bits(got) == bits(want);
            if (!same && different++ == 0) {
                first = i;
            }
        }
        CAPTURE(first, result.samples()[first], test.expected[first]);
        CHECK(different == 0);
    }
}

TEST_CASE("adaptive_histogram_equalisation returns the image bit for bit with neutral settings",
          "[adaptive_histogram_equalisation]") {
    for (const std::size_t channels : {1U, 3U}) {
        Image image = starbench::test::varied_image(57, 41, channels, 3);
        starbench::test::add_special_values(image, 4);
        for (const char* colour : {"brightness", "each_channel"}) {
            for (const auto& neutral : std::vector<std::pair<std::string, std::string>>{
                     {"contrast_limit", "1"}, {"amount", "0"}}) {
                CAPTURE(channels, colour, neutral.first);
                const Image result = applied(image, parameters_with({{"colour", colour},
                                                                     {"region_size", "64"},
                                                                     {"contrast_limit", "3"},
                                                                     {"amount", "1"},
                                                                     neutral}));
                CHECK(identical(result, image));
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation keeps linearity and flux calibration only when neutral",
          "[adaptive_histogram_equalisation]") {
    Image image = starbench::test::varied_image(57, 41, 3, 5);
    starbench::FluxScale scale;
    scale.channels.resize(3, {21.5, 0.01, 550.0, "test"});
    scale.pixel_scale = 2.0;
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);
    REQUIRE(starbench::holds_flux_scale(image.metadata()));
    const std::vector<std::pair<std::vector<std::pair<std::string, std::string>>, bool>> cases{
        {{{"contrast_limit", "1"}}, true},
        {{{"amount", "0"}}, true},
        {{{"contrast_limit", "1"}, {"amount", "0"}}, true},
        {{{"contrast_limit", "1"}, {"amount", "1"}}, true},
        {{}, false},
        {{{"contrast_limit", "1.1"}, {"amount", "0.01"}}, false},
        {{{"region", "automatic"}, {"colour", "each_channel"}}, false},
    };
    for (const auto& [values, neutral] : cases) {
        const ParameterSet set = parameters_with(values);
        CAPTURE(set.real("contrast_limit"), set.real("amount"));
        CHECK(starbench::keeps_linearity_with(set) == neutral);
        const Image result = applied(image, set);
        CHECK(starbench::holds_flux_scale(result.metadata()) == neutral);
        CHECK(identical(result, image) == neutral);
        // Nothing else of the header changes.
        starbench::ImageMetadata left = result.metadata();
        starbench::ImageMetadata without = image.metadata();
        starbench::remove_flux_scale(left);
        starbench::remove_flux_scale(without);
        CHECK(left == without);
    }
}

TEST_CASE("adaptive_histogram_equalisation keeps a constant image constant at the level of the "
          "rule",
          "[adaptive_histogram_equalisation]") {
    // Every region holds one occupied bin, whatever its count N, so every node has the curve
    // v + (S - 1) / (n - 1) (f - v) at v. The tables are rounded to float (at most 2^-25 each),
    // and so is the result.
    for (const float v : {0.3F, 0.7128F, 0.05F}) {
        for (const auto& [region, bins] :
             std::vector<std::pair<std::string, std::size_t>>{{"64", 256}, {"256", 4096}}) {
            for (const double amount : {1.0, 0.5}) {
                for (const double limit : {2.0, 10.0}) {
                    CAPTURE(v, region, amount, limit);
                    Image image(70, 50, 1);
                    std::fill(image.samples().begin(), image.samples().end(), v);
                    const Image result = applied(
                        image, parameters_with({{"region_size", region},
                                                {"contrast_limit", std::to_string(limit)},
                                                {"amount", std::to_string(amount)}}));
                    const double expected = constant_level(v, bins, limit, amount);
                    const auto [low, high] = range_of(result.plane(0));
                    CHECK(std::abs(static_cast<double>(low) - expected) <= 2e-7);
                    CHECK(std::abs(static_cast<double>(high) - expected) <= 2e-7);
                    CHECK(static_cast<double>(high) - static_cast<double>(low) <= 2e-7);
                }
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation changes little with a contrast limit just above 1",
          "[adaptive_histogram_equalisation]") {
    // Each node's curve m rises from m(0) = 0 to m(1) = 1 with a slope of at most S, so
    // m(v) <= S v and m(v) >= 1 - S (1 - v): |m(v) - v| <= (S - 1) max(v, 1 - v). The positive
    // weights sum to 1, which carries the bound over to M, and J - v = a (M - v). Rounding the
    // tables and the result to float adds at most about 1e-7.
    const Image image = random_image(97, 83, 1, 5, 0.001F, 0.999F);
    for (const double limit : {1.01, 1.1}) {
        for (const double amount : {1.0, 0.4}) {
            CAPTURE(limit, amount);
            const Image result =
                applied(image, parameters_with({{"region_size", "64"},
                                                {"contrast_limit", std::to_string(limit)},
                                                {"amount", std::to_string(amount)}}));
            double excess = -1.0;
            for (std::size_t i = 0; i < image.samples().size(); ++i) {
                const double v = image.samples()[i];
                const double change = std::abs(static_cast<double>(result.samples()[i]) - v);
                const double bound = amount * (limit - 1.0) * std::max(v, 1.0 - v) + 1e-7;
                excess = std::max(excess, change - bound);
            }
            CHECK(excess <= 0.0);
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation raises a sample with its value within its bin at a "
          "limited slope",
          "[adaptive_histogram_equalisation]") {
    // Within one bin the histograms, and so the tables, stay as they are, and the result is
    // v + a (M - v) with M linear in the fraction f: it keeps the order of the values, with a
    // slope of at most 1 + a (S - 1) up to the rounding of the tables (2^-24 for the difference
    // of two neighbouring entries) and of the two results (2^-25 each). Across a bin boundary the
    // sample's own count moves to the next bin, which may lower its curve by about 1 / N; the rule
    // promises nothing there.
    Image image = random_image(90, 70, 1, 6, 0.2F, 0.8F);
    constexpr std::size_t probe = 30 * 90 + 40;
    constexpr std::size_t bins = 256; // region size 64
    for (const double limit : {3.0, 10.0}) {
        for (const double amount : {1.0, 0.6}) {
            for (const std::size_t bin : {std::size_t{60}, std::size_t{128}, std::size_t{200}}) {
                CAPTURE(limit, amount, bin);
                const ParameterSet set =
                    parameters_with({{"region_size", "64"},
                                     {"contrast_limit", std::to_string(limit)},
                                     {"amount", std::to_string(amount)}});
                const auto start = static_cast<double>(bin);
                const auto count = static_cast<double>(bins);
                std::vector<float> values;
                for (std::size_t k = 0; k < 32; ++k) {
                    values.push_back(
                        static_cast<float>((start + static_cast<double>(k) / 32.0) / count));
                }
                values.push_back(std::nextafter(static_cast<float>((start + 1.0) / count), 0.0F));
                std::vector<float> results;
                for (const float value : values) {
                    image.plane(0)[probe] = value;
                    results.push_back(applied(image, set).plane(0)[probe]);
                }
                // Also on every piece of the bin: the slope of M within a bin is the weighted
                // mean of n (m[b + 1] - m[b]), at most S plus n 2^-24 from the rounding of the
                // two entries, and the two results add 2^-25 each.
                const double slope = 1.0 + amount * (limit - 1.0);
                const double table_rounding = amount * count * std::ldexp(1.0, -24);
                double piece_excess = -1.0;
                for (std::size_t k = 1; k < results.size(); ++k) {
                    CHECK(results[k] >= results[k - 1]);
                    const double piece_rise = static_cast<double>(results[k]) -
                                              static_cast<double>(results[k - 1]);
                    const double piece_run =
                        static_cast<double>(values[k]) - static_cast<double>(values[k - 1]);
                    piece_excess = std::max(piece_excess,
                                            piece_rise - ((slope + table_rounding) * piece_run +
                                                          std::ldexp(1.0, -24)));
                }
                CHECK(piece_excess <= 0.0);
                const double rise =
                    static_cast<double>(results.back()) - static_cast<double>(results.front());
                const double run =
                    static_cast<double>(values.back()) - static_cast<double>(values.front());
                CHECK(rise <= (1.0 + amount * (limit - 1.0)) * run + std::ldexp(1.0, -24) +
                                  std::ldexp(1.0, -24));
                CHECK(rise > 0.0);
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation draws no edges along the lines of the nodes",
          "[adaptive_histogram_equalisation]") {
    // A smooth image with areas of different structure, so that the curves of neighbouring nodes
    // differ. Where they were joined with a kink, as bilinear blending between tiles does, the
    // second difference of the result would jump at the lines of the nodes, by about twice the
    // difference of neighbouring curves over D, and stand out from the mean of its neighbours
    // two columns away. The B-spline weights have continuous second derivatives, so this
    // deviation (a fourth difference) and the second difference itself are on average as large
    // in the two columns beside each line as in the columns between, which see the structure of
    // the image, unrelated to the grid, alike; a factor of 1.3 leaves room for that sampling.
    // Measured: 1.12 and 0.93 for the deviation along x and y, 1.05 and 0.99 for the second
    // difference; the same grid with linear weights between two nodes gave 3.0 for the
    // deviation.
    constexpr std::size_t width = 512;
    constexpr std::size_t height = 384;
    constexpr std::size_t step = 16; // region size 64
    const Image image = smooth_scene(width, height);
    const Image result = applied(
        image,
        parameters_with({{"region_size", "64"}, {"contrast_limit", "4"}, {"amount", "1"}}));
    double change = 0.0;
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        change += std::abs(static_cast<double>(result.samples()[i]) - image.samples()[i]);
    }
    CHECK(change / static_cast<double>(image.samples().size()) > 0.01);
    const auto plane = result.plane(0);
    // The second difference along x at column x of row y, or along y at row x of column y.
    const auto second = [&](std::size_t x, std::size_t y, bool along_x) {
        const auto at = [&](std::size_t along) {
            return static_cast<double>(along_x ? plane[y * width + along]
                                               : plane[along * width + y]);
        };
        return at(x - 1) - 2.0 * at(x) + at(x + 1);
    };
    for (const bool along_x : {true, false}) {
        CAPTURE(along_x);
        const std::size_t length = along_x ? width : height;
        const std::size_t across = along_x ? height : width;
        // Sums and counts beside the lines (index 0) and between them (index 1).
        std::array<double, 2> deviation{};
        std::array<double, 2> curvature{};
        std::array<double, 2> count{};
        for (std::size_t x = 3; x + 3 < length; ++x) {
            const std::size_t phase = x % step;
            const bool beside = phase == 0 || phase == step - 1;
            if (!beside && (phase < 2 || phase > step - 3)) {
                continue;
            }
            const std::size_t k = beside ? 0 : 1;
            for (std::size_t y = 0; y < across; ++y) {
                const double d2 = second(x, y, along_x);
                deviation[k] += std::abs(
                    d2 - 0.5 * (second(x - 2, y, along_x) + second(x + 2, y, along_x)));
                curvature[k] += std::abs(d2);
                count[k] += 1.0;
            }
        }
        const double deviation_ratio = (deviation[0] / count[0]) / (deviation[1] / count[1]);
        const double curvature_ratio = (curvature[0] / count[0]) / (curvature[1] / count[1]);
        CAPTURE(deviation_ratio, curvature_ratio);
        CHECK(deviation_ratio <= 1.3);
        CHECK(curvature_ratio <= 1.3);
    }
}

TEST_CASE("adaptive_histogram_equalisation moves with the image by a node spacing",
          "[adaptive_histogram_equalisation]") {
    // With region size 64 the nodes lie 16 pixels apart, a power of two, so the places between
    // them are exact. An image without its first 16 columns and rows has the same regions,
    // moved by one node, wherever no region of the four by four nodes of a pixel reaches the
    // cut edges: from 3 D = 48 on.
    constexpr std::size_t width = 200;
    constexpr std::size_t height = 150;
    constexpr std::size_t step = 16;
    Image image = smooth_scene(width, height);
    TestRandom random(8);
    for (float& sample : image.samples()) {
        sample += uniform(random, -0.01F, 0.01F);
    }
    Image moved(width - step, height - step, 1);
    for (std::size_t y = 0; y < moved.height(); ++y) {
        for (std::size_t x = 0; x < moved.width(); ++x) {
            moved.plane(0)[y * moved.width() + x] = image.plane(0)[(y + step) * width + x + step];
        }
    }
    const ParameterSet set = parameters_with({{"region_size", "64"}, {"amount", "1"}});
    const Image result = applied(image, set);
    const Image moved_result = applied(moved, set);
    std::size_t different = 0;
    std::size_t compared = 0;
    for (std::size_t y = 3 * step; y < moved.height(); ++y) {
        for (std::size_t x = 3 * step; x < moved.width(); ++x) {
            ++compared;
            different += bits(moved_result.plane(0)[y * moved.width() + x]) !=
                                 bits(result.plane(0)[(y + step) * width + x + step])
                             ? 1U
                             : 0U;
        }
    }
    CHECK(compared > 10000);
    CHECK(different == 0);
}

TEST_CASE("adaptive_histogram_equalisation keeps special values and values outside 0..1",
          "[adaptive_histogram_equalisation]") {
    for (const std::size_t channels : {1U, 3U}) {
        Image image = starbench::test::varied_image(83, 61, channels, 9);
        starbench::test::add_special_values(image, 10);
        for (const char* colour : {"brightness", "each_channel"}) {
            for (const char* region : {"64", "256"}) {
                CAPTURE(channels, colour, region);
                const Image result =
                    applied(image, parameters_with({{"colour", colour},
                                                    {"region_size", region},
                                                    {"contrast_limit", "4"},
                                                    {"amount", "1"}}));
                const bool joint = channels == 3 && std::string_view(colour) == "brightness";
                std::size_t changed = 0;
                for (std::size_t i = 0; i < image.width() * image.height(); ++i) {
                    bool kept = true;
                    if (joint) {
                        const float r = image.plane(0)[i];
                        const float g = image.plane(1)[i];
                        const float b = image.plane(2)[i];
                        const bool finite =
                            std::isfinite(r) && std::isfinite(g) && std::isfinite(b);
                        const double brightness = (static_cast<double>(r) + g + b) / 3.0;
                        kept = !finite || !(brightness > 0.0 && brightness < 1.0);
                    }
                    for (std::size_t c = 0; c < channels; ++c) {
                        const float in = image.plane(c)[i];
                        const float out = result.plane(c)[i];
                        if (joint ? kept : !(in > 0.0F && in < 1.0F)) {
                            CHECK(bits(out) == bits(in));
                        } else {
                            CHECK(std::isfinite(out));
                            changed += bits(out) != bits(in) ? 1U : 0U;
                            if (!joint) {
                                CHECK(out >= 0.0F);
                                CHECK(out <= 1.0F);
                            }
                        }
                    }
                }
                CHECK(changed > image.width() * image.height() / 2);
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation treats an image smaller than the region as a whole",
          "[adaptive_histogram_equalisation]") {
    // With D at least the image's width and height every region holds the whole image, so all
    // nodes have one curve and the weights, which sum to 1, do not matter: 2048 and 4096 both
    // have 4096 bins and give the same result up to the rounding of the weights.
    const Image image = random_image(23, 17, 1, 11);
    const Image wide = applied(image, parameters_with({{"region_size", "2048"}, {"amount", "1"}}));
    const Image widest =
        applied(image, parameters_with({{"region_size", "4096"}, {"amount", "1"}}));
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        const float a = wide.samples()[i];
        const float b = widest.samples()[i];
        CHECK(std::abs(a - b) <= std::nextafter(std::max(a, b), 2.0F) - std::max(a, b));
    }
    // The darkest sample goes towards black and the brightest towards white.
    const auto [low, high] = range_of(image.plane(0));
    const auto [result_low, result_high] = range_of(widest.plane(0));
    CHECK(result_low < low);
    CHECK(result_high > high);

    // A single pixel and a single valid sample: one occupied bin, as for a constant image.
    for (const float v : {0.3F, 0.9F}) {
        Image single(1, 1, 1);
        single.samples()[0] = v;
        const Image result = applied(single, parameters_with({{"contrast_limit", "3"}}));
        CHECK(std::abs(static_cast<double>(result.samples()[0]) -
                       constant_level(v, 4096, 3.0, 0.5)) <= 2e-7);
    }
    Image nan_pixel(1, 1, 3);
    std::fill(nan_pixel.samples().begin(), nan_pixel.samples().end(),
              std::numeric_limits<float>::quiet_NaN());
    CHECK(identical(applied(nan_pixel, parameters_with({})), nan_pixel));
    // Strips of one row and one column.
    for (const auto& [w, h] :
         std::vector<std::pair<std::size_t, std::size_t>>{{300, 1}, {1, 300}}) {
        const Image strip = random_image(w, h, 3, 12);
        const Image result = applied(strip, parameters_with({{"region_size", "64"}}));
        for (const float sample : result.samples()) {
            CHECK(std::isfinite(sample));
        }
        CHECK_FALSE(identical(result, strip));
    }
}

TEST_CASE("adaptive_histogram_equalisation treats a grey colour image as a mono image and each "
          "channel as one",
          "[adaptive_histogram_equalisation]") {
    Image mono = starbench::test::varied_image(71, 53, 1, 13);
    starbench::test::add_special_values(mono, 14);
    Image grey(mono.width(), mono.height(), 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(mono.plane(0).begin(), mono.plane(0).end(), grey.plane(c).begin());
    }
    const ParameterSet set = parameters_with({{"region_size", "64"}, {"amount", "0.8"}});
    const Image mono_result = applied(mono, set);
    const Image grey_result = applied(grey, set);
    // I = (v + v + v) / 3 is v exactly. The channels of a changed I take J through
    // with_brightness, v (J / v) or v + (J - v) and the like, which can differ from J by a few
    // units in the last place of a double and so, rarely, round to the neighbouring float. On
    // this image all of them are equal.
    std::size_t equal = 0;
    std::size_t compared = 0;
    for (std::size_t i = 0; i < mono.samples().size(); ++i) {
        const float want = mono_result.samples()[i];
        for (std::size_t c = 0; c < 3; ++c) {
            const float got = grey_result.plane(c)[i];
            if (!std::isfinite(want)) {
                CHECK((std::isnan(want) ? std::isnan(got) : bits(got) == bits(want)));
                continue;
            }
            const float spacing = std::nextafter(std::abs(want), 2.0F * std::abs(want) + 1.0F) -
                                  std::abs(want);
            CHECK(std::abs(got - want) <= spacing);
            equal += bits(got) == bits(want) ? 1U : 0U;
            ++compared;
        }
    }
    CHECK(equal >= compared * 99 / 100);

    Image colour = starbench::test::varied_image(71, 53, 3, 15);
    starbench::test::add_special_values(colour, 16);
    const ParameterSet each = parameters_with({{"region_size", "68"}, {"colour", "each_channel"}});
    const Image result = applied(colour, each);
    for (std::size_t c = 0; c < 3; ++c) {
        Image plane(colour.width(), colour.height(), 1);
        std::copy(colour.plane(c).begin(), colour.plane(c).end(), plane.plane(0).begin());
        const Image alone = applied(plane, each);
        for (std::size_t i = 0; i < plane.samples().size(); ++i) {
            CHECK(bits(result.plane(c)[i]) == bits(alone.samples()[i]));
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation equalises two and four channels each on its own",
          "[adaptive_histogram_equalisation]") {
    // Brightness is for three channels only; with any other number both settings of Colour take
    // every channel as a mono image of its own.
    for (const std::size_t channels : {2U, 4U}) {
        Image image = starbench::test::varied_image(71, 53, channels, 24);
        starbench::test::add_special_values(image, 25);
        for (const char* colour : {"brightness", "each_channel"}) {
            const ParameterSet set = parameters_with({{"region_size", "64"}, {"colour", colour}});
            const Image result = applied(image, set);
            REQUIRE(result.channels() == channels);
            for (std::size_t c = 0; c < channels; ++c) {
                CAPTURE(channels, colour, c);
                Image plane(image.width(), image.height(), 1);
                std::copy(image.plane(c).begin(), image.plane(c).end(), plane.plane(0).begin());
                const Image alone = applied(plane, set);
                CHECK_FALSE(identical(alone, plane));
                std::size_t different = 0;
                for (std::size_t i = 0; i < alone.samples().size(); ++i) {
                    different += bits(result.plane(c)[i]) != bits(alone.samples()[i]) ? 1U : 0U;
                }
                CHECK(different == 0);
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation raises no channel above 1 with Brightness",
          "[adaptive_histogram_equalisation]") {
    // Bright colours, some channels near or above 1, on a varied background: brightening them
    // by the ratio would take a channel above 1, which the common factor prevents.
    Image image = random_image(90, 80, 3, 17, 0.1F, 0.6F);
    TestRandom random(18);
    for (std::size_t i = 0; i < image.width() * image.height(); i += 3) {
        // The value is drawn before the channel, as in the image the limit was measured on.
        const float value = uniform(random, 0.9F, 1.08F);
        image.plane(random.index(3))[i] = value;
    }
    const Image result = applied(
        image, parameters_with({{"region_size", "64"}, {"contrast_limit", "4"}, {"amount", "1"}}));
    std::size_t limited = 0;
    for (std::size_t i = 0; i < image.width() * image.height(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            const float in = image.plane(c)[i];
            const float out = result.plane(c)[i];
            CHECK(out <= std::max(1.0F, in));
            limited += in < 0.999F && out >= 1.0F - 1e-6F ? 1U : 0U;
        }
    }
    CHECK(limited > 10);
}

TEST_CASE("adaptive_histogram_equalisation applies the colour rule to I, not to the channels",
          "[adaptive_histogram_equalisation]") {
    // A grey sky with a little noise, so that the limits of with_brightness are small and the
    // probes below take the ratio. With S = 10 a probe darker than its surroundings is
    // darkened, one brighter than them brightened.
    constexpr std::size_t width = 200;
    constexpr std::size_t height = 60;
    Image image(width, height, 3);
    TestRandom random(19);
    for (float& sample : image.samples()) {
        sample = 0.8F + uniform(random, -0.002F, 0.002F);
    }
    const auto put = [&](std::size_t x, std::array<float, 3> rgb) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.plane(c)[30 * width + x] = rgb[c];
        }
        return 30 * width + x;
    };
    const std::size_t above_one_darkened = put(30, {1.2F, 0.3F, 0.3F});
    const std::size_t negative = put(80, {-0.1F, 0.5F, 0.5F});
    const std::size_t near_white = put(130, {0.9995F, 0.94F, 0.94F});
    const std::size_t above_one_brightened = put(170, {1.05F, 0.9F, 0.9F});
    const double sigma = starbench::detail::brightness_noise(image, {});
    const Image result = applied(
        image, parameters_with({{"region_size", "64"}, {"contrast_limit", "10"}, {"amount", "1"}}));
    const auto in = [&](std::size_t i, std::size_t c) {
        return static_cast<double>(image.plane(c)[i]);
    };
    const auto out = [&](std::size_t i, std::size_t c) {
        return static_cast<double>(result.plane(c)[i]);
    };
    for (const std::size_t i : {above_one_darkened, negative, near_white, above_one_brightened}) {
        CHECK((in(i, 0) + in(i, 1) + in(i, 2)) / 3.0 > 6.0 * sigma);
    }
    // Above six widths of the noise each channel becomes c (J / I) in double, which the colour
    // rule leaves alone where no channel rises past 1, and is rounded to float, by at most
    // 2^-24 of itself: the ratio of two channels keeps that of the input within 2 2^-24 of
    // itself, and 3 2^-24 leaves room for the operations in double.
    const auto ratio_kept = [&](std::size_t i) {
        const double before = in(i, 0) / in(i, 1);
        return std::abs(out(i, 0) / out(i, 1) - before) <= 3.0 * std::ldexp(1.0, -24) *
                                                              std::abs(before);
    };
    // I = 0.6 is darkened; the channel above 1 falls with the others, by the same ratio.
    CHECK(out(above_one_darkened, 0) < in(above_one_darkened, 0));
    CHECK(out(above_one_darkened, 1) < in(above_one_darkened, 1));
    CHECK(ratio_kept(above_one_darkened));
    // I = 0.3 with a channel below 0 is computed: darkened by the ratio, the negative channel
    // comes closer to 0.
    CHECK(out(negative, 0) > in(negative, 0));
    CHECK(out(negative, 1) < in(negative, 1));
    CHECK(ratio_kept(negative));
    // Brightened by the ratio, red would pass 1: all three changes are scaled by one factor, so
    // red stops at 1 and green and blue rise by the same share of their proposed change, which
    // is in proportion to the channel: the changes keep the ratio of green to red. Red at 1
    // and green, both rounded to float, are off by at most 2^-25 each, so the ratio of the
    // changes is off by at most 2^-25 / change of each, relative to it.
    CHECK(out(near_white, 0) <= 1.0);
    CHECK(out(near_white, 0) >= 1.0 - std::ldexp(1.0, -24));
    CHECK(out(near_white, 1) > in(near_white, 1));
    const double red_change = out(near_white, 0) - in(near_white, 0);
    const double green_change = out(near_white, 1) - in(near_white, 1);
    const double proportion = in(near_white, 1) / in(near_white, 0);
    const double rounding = std::ldexp(1.0, -25) * (1.0 / red_change + 1.0 / green_change);
    CAPTURE(red_change, green_change, rounding);
    CHECK(std::abs(green_change / red_change - proportion) <= 1.01 * rounding * proportion);
    // A channel at 1 or above leaves no room to rise: the factor is 0 and the pixel stays.
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(bits(result.plane(c)[above_one_brightened]) ==
              bits(image.plane(c)[above_one_brightened]));
    }
}

TEST_CASE("adaptive_histogram_equalisation follows with_brightness near black",
          "[adaptive_histogram_equalisation]") {
    // A dark, noisy colour image whose brightness I rises from black to about ten times the
    // noise of I: below two widths of the noise the change is added to each channel (their
    // differences stay), above six widths the channels are scaled, and a smooth step blends the
    // two between. No channel comes near 1, so the colour rule changes nothing here.
    //
    // The brightness J after the change is taken from the process run on the mono image of I
    // rounded to float, not from the colour result: the histograms are the same where every I
    // keeps its bin when rounded (checked). Within a bin J rises with a slope of at most
    // 1 + a (S - 1) = 3, plus n 2^-24 from the rounding of the tables, so the rounding of I
    // moves J by at most that slope times |I - float(I)|, and the mono result is rounded to
    // float once more, by at most 2^-24 |J|. The rule of the guard, written out in
    // multiscale_reference.cpp, then gives every pixel from its channels before, I and that J.
    // An error of J reaches channel c with the factor of its branch: 1 where the change is
    // added, c / I where the channels are scaled, (1 - q) + q c / I in the blend; the channel
    // is rounded to float, by at most 2^-24 of itself. Each channel is held to that bound of
    // its own. The same with twice the measured noise misses by far more.
    constexpr std::size_t width = 160;
    constexpr std::size_t height = 120;
    Image image(width, height, 3);
    TestRandom random(20);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const float level = 0.0005F + 0.03F * static_cast<float>(x) / static_cast<float>(width);
            const std::array<float, 3> colour{level + 0.004F, level, level - 0.004F};
            for (std::size_t c = 0; c < 3; ++c) {
                image.plane(c)[y * width + x] =
                    colour[c] + static_cast<float>(0.003 * random.normal());
            }
        }
    }
    const double sigma = starbench::detail::brightness_noise(image, {});
    REQUIRE(sigma > 0.0);
    const ParameterSet set =
        parameters_with({{"region_size", "64"}, {"contrast_limit", "3"}, {"amount", "1"}});
    const Image result = applied(image, set);
    constexpr std::size_t pixels = width * height;
    std::vector<double> brightness(pixels);
    Image mono(width, height, 1);
    std::size_t moved = 0;
    for (std::size_t i = 0; i < pixels; ++i) {
        brightness[i] = (static_cast<double>(image.plane(0)[i]) + image.plane(1)[i] +
                         image.plane(2)[i]) /
                        3.0;
        mono.plane(0)[i] = static_cast<float>(brightness[i]);
        const auto bin_of = [](double v) {
            return std::min(255.0, std::floor(std::clamp(v, 0.0, 1.0) * 256.0));
        };
        moved += bin_of(brightness[i]) != bin_of(mono.plane(0)[i]) ? 1U : 0U;
    }
    REQUIRE(moved == 0);
    const Image equalised = applied(mono, set);

    double largest = 0.0;
    double largest_share = 0.0;
    double other = 0.0;
    std::size_t changed = 0;
    std::array<std::size_t, 3> branches{};
    std::size_t between = 0;
    for (std::size_t i = 0; i < pixels; ++i) {
        const std::array<double, 3> before{image.plane(0)[i], image.plane(1)[i],
                                           image.plane(2)[i]};
        const std::array<double, 3> after{result.plane(0)[i], result.plane(1)[i],
                                          result.plane(2)[i]};
        const double i1 = brightness[i];
        if (!(i1 > 0.0 && i1 < 1.0)) {
            // The whole pixel stays.
            CHECK(after == before);
            continue;
        }
        const double j = equalised.plane(0)[i];
        REQUIRE(std::isfinite(j));
        if (std::abs(j - i1) > 1e-4) {
            ++changed;
        }
        const std::array<double, 3> expected =
            starbench::test::reference_guarded_brightness(before, i1, j, sigma);
        const std::array<double, 3> doubled =
            starbench::test::reference_guarded_brightness(before, i1, j, 2.0 * sigma);
        const auto branch = starbench::test::reference_guard_branch(i1, j, sigma);
        const double t = (i1 - 2.0 * sigma) / (4.0 * sigma);
        const double q = (t * t) * (3.0 - 2.0 * t);
        const double j_error = (3.0 + 256.0 * std::ldexp(1.0, -24)) *
                                   std::abs(i1 - static_cast<double>(mono.plane(0)[i])) +
                               std::ldexp(1.0, -24) * std::abs(j);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(i, c, after[c], expected[c]);
            REQUIRE(std::isfinite(after[c]));
            double factor = 1.0;
            if (branch == starbench::test::GuardBranch::ratio) {
                factor = std::abs(before[c] / i1);
            } else if (branch == starbench::test::GuardBranch::blend) {
                factor = std::abs((1.0 - q) + q * before[c] / i1);
            }
            const double bound = factor * j_error + std::ldexp(1.0, -24) * std::abs(after[c]);
            const double deviation = std::abs(after[c] - expected[c]);
            CHECK(deviation <= 1.001 * bound + 1e-15);
            largest = std::max(largest, deviation);
            largest_share = std::max(largest_share, deviation / bound);
            other = std::max(other, std::abs(after[c] - doubled[c]));
        }
        if (std::abs(j - i1) <= 1e-6) {
            continue;
        }
        ++branches.at(static_cast<std::size_t>(branch));
        // The difference of red and green after the change: that of the addition, r - g, that of
        // the ratio, (r - g) J / I, or between the two in the blend, so that the change is
        // continuous across both limits.
        const double difference = after[0] - after[1];
        const double added = before[0] - before[1];
        const double scaled = (before[0] - before[1]) * (j / i1);
        const double slack = 1e-6;
        if (branch == starbench::test::GuardBranch::addition) {
            CHECK(std::abs(difference - added) <= slack);
        } else if (branch == starbench::test::GuardBranch::ratio) {
            CHECK(std::abs(difference - scaled) <= slack);
        } else {
            CHECK(difference >= std::min(added, scaled) - slack);
            CHECK(difference <= std::max(added, scaled) + slack);
            ++between;
        }
    }
    CAPTURE(sigma, largest, largest_share, other, changed, branches[0], branches[1],
            branches[2]);
    CHECK(changed > pixels / 2);
    CHECK(other > 100.0 * largest);
    CHECK(branches[0] > 100);
    CHECK(branches[1] > 100);
    CHECK(branches[2] > 100);
    CHECK(between == branches[1]);
}

TEST_CASE("adaptive_histogram_equalisation groups equal counts like the sorted prefix",
          "[adaptive_histogram_equalisation]") {
    // At W = 64 all sixteen nodes see the entire image. Use only left bin edges so the
    // result at full strength rounds back to the table entry itself. The two tallest bins
    // contain 16 samples each, then 16 bins have 3, 40 have 2 and 96 have 1. After removing
    // the tallest 18, the level is exactly 2 at S = (80 + 2 * 238) / 256.
    constexpr std::size_t n = 256;
    std::array<int, n> counts{};
    Image input(16, 16, 1);
    std::size_t pixel = 0;
    for (std::size_t i = 0; i < 154; ++i) {
        const std::size_t bin = (i * 73 + 19) % n;
        counts[bin] = i < 2 ? 16 : i < 18 ? 3 : i < 58 ? 2 : 1;
        for (int j = 0; j < counts[bin]; ++j) {
            input.samples()[pixel++] = static_cast<float>(bin) / 256.0F;
        }
    }
    REQUIRE(pixel == input.sample_count());
    auto sorted = counts;
    std::sort(sorted.rbegin(), sorted.rend());
    constexpr double tie = 556.0 / 256.0;
    for (double limit : {std::nextafter(1.0, 2.0), 1.25, std::nextafter(tie, 1.0), tie,
                         std::nextafter(tie, 3.0), 3.0, 10.0}) {
        CAPTURE(limit);
        int prefix = 0;
        double level = limit;
        for (std::size_t k = 0; sorted[k] > level; ++k) {
            prefix += sorted[k];
            level = (limit * 256.0 - prefix) / static_cast<double>(n - k - 1);
        }
        std::array<float, n> table{};
        double sum = 0.0;
        for (std::size_t k = 0; k < n; ++k) {
            table[k] = static_cast<float>(sum / 256.0);
            sum += std::min<double>(counts[k], level) + (limit - level);
        }
        ParameterSet set = parameters_with({{"region_size", "64"}, {"amount", "1"}});
        set.set("contrast_limit", limit);
        const Image output = applied(input, set);
        for (std::size_t i = 0; i < pixel; ++i) {
            const auto bin = static_cast<std::size_t>(input.samples()[i] * 256.0F);
            CAPTURE(bin);
            CHECK(bits(output.samples()[i]) == bits(table[bin]));
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation limits a histogram with every bin occupied",
          "[adaptive_histogram_equalisation]") {
    // W = 96: n = 512 bins (the greatest power of two up to 96^2 / 16 = 576), D = 24. An image
    // of 24 x 24 pixels lies in the region of every one of the 16 nodes around each pixel, so
    // all of them have the histogram of the whole image: every bin once, 64 of them twice (576
    // samples). With S = 1.5 the limit C = S N / n = 1.6875 is below 2, so the limiting is
    // active with no bin empty. The level P is found here as in the source, by bisection of
    // P + sum max(h - P, 0) / n = C, not by the closed form of the process; the tables, the
    // interpolation within the bin and the mix follow the rule. The tables are rounded to float
    // (2^-25 each), the weights of the nodes sum to 1 up to a few 2^-53, and the result is
    // rounded once more: within 2^-23 of the value here.
    constexpr std::size_t side = 24;
    constexpr std::size_t n = 512;
    constexpr double bins = 512.0;
    Image image(side, side, 1);
    std::vector<double> counts(n, 0.0);
    for (std::size_t i = 0; i < side * side; ++i) {
        const std::size_t bin = i < n ? (i * 167) % n : (i - n) * 8 + 3;
        // The middle of the bin, or a quarter into it for the second sample of a bin.
        const double within = i < n ? 0.5 : 0.25;
        image.plane(0)[i] = static_cast<float>((static_cast<double>(bin) + within) / bins);
        counts[bin] += 1.0;
    }
    REQUIRE(std::count(counts.begin(), counts.end(), 0.0) == 0);
    const double total = static_cast<double>(side * side);
    const double limit = 1.5;
    const double cap = limit * total / bins;
    REQUIRE(*std::max_element(counts.begin(), counts.end()) > cap);
    const auto excess_level = [&](double level) {
        double excess = 0.0;
        for (const double h : counts) {
            excess += std::max(h - level, 0.0);
        }
        return level + excess / bins - cap;
    };
    double low = 0.0;
    double high = cap;
    for (int step = 0; step < 200; ++step) {
        const double middle = 0.5 * (low + high);
        (excess_level(middle) < 0.0 ? low : high) = middle;
    }
    const double level = 0.5 * (low + high);
    std::vector<double> table(n + 1, 0.0);
    for (std::size_t k = 0; k < n; ++k) {
        table[k + 1] = table[k] + std::min(counts[k], level) + (cap - level);
    }
    REQUIRE(std::abs(table[n] - total) <= 1e-9);
    for (const double amount : {1.0, 0.7}) {
        CAPTURE(amount);
        const Image result =
            applied(image, parameters_with({{"region_size", "96"},
                                            {"contrast_limit", "1.5"},
                                            {"amount", std::to_string(amount)}}));
        double largest = 0.0;
        for (std::size_t i = 0; i < side * side; ++i) {
            const double v = image.plane(0)[i];
            const double scaled = v * bins;
            const auto bin = static_cast<std::size_t>(scaled);
            const double f = scaled - static_cast<double>(bin);
            const double mapped =
                (table[bin] + f * (table[bin + 1] - table[bin])) / total;
            const double expected = v + amount * (mapped - v);
            const auto got = static_cast<double>(result.plane(0)[i]);
            // A NaN would slip past the largest difference.
            CAPTURE(i);
            REQUIRE(std::isfinite(got));
            largest = std::max(largest, std::abs(got - expected));
        }
        CAPTURE(level, largest);
        CHECK(largest <= std::ldexp(1.0, -23));
    }
}

TEST_CASE("adaptive_histogram_equalisation counts more samples in a bin than 16 bits hold",
          "[adaptive_histogram_equalisation]") {
    // W = 2048: n = 4096 bins, D = 512. The image is one block of 512 x 512 pixels, which lies in
    // the region of every node, so all of them have its histogram: 8 samples in every bin but
    // one, and the other N - 8 (n - 1) = 229384 in that one. Only its count is above the limit
    // C = S N / n = 128, so P = (S N - 229384) / (n - 1), about 72.02, by the rule. P depends on
    // the whole count: 229384 modulo 2^16 is 32776, still above C, but would give P of about
    // 120.03, and the curve would rise by 8 + C - P, about 16, per bin instead of about 64. The
    // rounding is bounded by 2^-23 as in the test above.
    constexpr std::size_t side = 512;
    constexpr std::size_t n = 4096;
    constexpr std::size_t few = 8;
    constexpr std::size_t peak = 1000;
    constexpr std::size_t samples = side * side;
    constexpr std::size_t many = samples - few * (n - 1);
    static_assert(many == 229384);
    const double limit = 2.0;
    const double cap = limit * static_cast<double>(samples) / static_cast<double>(n);
    const double level = (limit * static_cast<double>(samples) - static_cast<double>(many)) /
                         static_cast<double>(n - 1);
    REQUIRE(level > static_cast<double>(few));
    REQUIRE(level < cap);
    Image image(side, side, 1);
    for (std::size_t i = 0; i < samples; ++i) {
        std::size_t bin = peak;
        if (i < few * (n - 1)) {
            bin = i % (n - 1);
            bin += bin >= peak ? 1U : 0U;
        }
        image.samples()[i] =
            static_cast<float>((static_cast<double>(bin) + 0.5) / static_cast<double>(n));
    }
    const Image result = applied(image, parameters_with({{"region_size", "2048"},
                                                         {"contrast_limit", "2"},
                                                         {"amount", "1"}}));
    double largest = 0.0;
    for (std::size_t i = 0; i < samples; ++i) {
        const double scaled = static_cast<double>(image.samples()[i]) * static_cast<double>(n);
        const auto bin = static_cast<std::size_t>(scaled);
        // Every bin before this one, and half of it, at its limited height, raised by C - P.
        double sum = scaled * (static_cast<double>(few) + cap - level);
        if (bin == peak) {
            sum += 0.5 * (level - static_cast<double>(few));
        } else if (bin > peak) {
            sum += level - static_cast<double>(few);
        }
        const auto got = static_cast<double>(result.samples()[i]);
        CAPTURE(i);
        REQUIRE(std::isfinite(got));
        largest = std::max(largest, std::abs(got - sum / static_cast<double>(samples)));
    }
    CAPTURE(level, largest);
    CHECK(largest <= std::ldexp(1.0, -23));
}

TEST_CASE("adaptive_histogram_equalisation limits the channels together near black",
          "[adaptive_histogram_equalisation]") {
    // A dark noisy sky, and two pixels whose brightness I is low although one channel is near
    // or above 1 (the others negative). Their twins in a second image are grey with the same I
    // to the last bit, so that the histograms, the brightness J after the change and the noise
    // are the same, and the twin shows the change the guard proposes. Below two widths of the
    // noise that change, J - I, is added to each channel; red has 2^-12 of room below 1, less
    // than the change, so all three channels rise by that room alone, red ending at 1. Between
    // two and six widths a channel above 1 that would rise leaves no room: the factor is 0 and
    // the pixel keeps its values.
    constexpr std::size_t width = 128;
    constexpr std::size_t height = 96;
    Image image(width, height, 3);
    TestRandom random(23);
    for (float& sample : image.samples()) {
        sample = 0.0005F + static_cast<float>(0.003 * random.normal());
    }
    Image twin = image;
    // I = 2^-9 from (1 - 2^-12, -4071 / 8192, -4071 / 8192), I = 2^-7 from (1 + 2^-10,
    // -1001 / 2048, -1001 / 2048): every sum is exact.
    const std::size_t additive = 40 * width + 50;
    const std::size_t blended = 60 * width + 90;
    const std::array<float, 3> near_one{1.0F - 0x1p-12F, -4071.0F / 8192.0F, -4071.0F / 8192.0F};
    const std::array<float, 3> above_one{1.0F + 0x1p-10F, -1001.0F / 2048.0F,
                                         -1001.0F / 2048.0F};
    for (std::size_t c = 0; c < 3; ++c) {
        image.plane(c)[additive] = near_one[c];
        image.plane(c)[blended] = above_one[c];
        twin.plane(c)[additive] = 0x1p-9F;
        twin.plane(c)[blended] = 0x1p-7F;
    }
    const auto brightness = [](const Image& from, std::size_t i) {
        return (static_cast<double>(from.plane(0)[i]) + from.plane(1)[i] + from.plane(2)[i]) /
               3.0;
    };
    REQUIRE(brightness(image, additive) == 0x1p-9);
    REQUIRE(brightness(image, blended) == 0x1p-7);
    REQUIRE(brightness(twin, additive) == 0x1p-9);
    REQUIRE(brightness(twin, blended) == 0x1p-7);
    const double sigma = starbench::detail::brightness_noise(image, {});
    CAPTURE(sigma);
    REQUIRE(sigma == starbench::detail::brightness_noise(twin, {}));
    REQUIRE(0x1p-9 < 2.0 * sigma);
    REQUIRE(0x1p-7 > 2.0 * sigma);
    REQUIRE(0x1p-7 < 6.0 * sigma);
    const ParameterSet set =
        parameters_with({{"region_size", "64"}, {"contrast_limit", "3"}, {"amount", "1"}});
    const Image result = applied(image, set);
    const Image grey = applied(twin, set);

    // Added: the twin rises by J - I in each channel, more than the room of red.
    const double proposed = static_cast<double>(grey.plane(0)[additive]) - 0x1p-9;
    CAPTURE(proposed);
    REQUIRE(proposed > 0x1p-12);
    const double room = 0x1p-12;
    CHECK(result.plane(0)[additive] == 1.0F);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        const double rise = static_cast<double>(result.plane(c)[additive]) - near_one[c];
        // Each channel is rounded to float once: 2^-25 near 1, 2^-26 near -0.5.
        CHECK(std::abs(rise - room) <= std::ldexp(1.0, -25));
    }
    // Blended: the twin rises, so the channel above 1 would too; the pixel stays as it is.
    CHECK(static_cast<double>(grey.plane(0)[blended]) > 0x1p-7);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(bits(result.plane(c)[blended]) == bits(image.plane(c)[blended]));
    }
}

TEST_CASE("adaptive_histogram_equalisation with Region Automatic is Region Fixed with its size",
          "[adaptive_histogram_equalisation]") {
    // One eighth of the shorter side, rounded to the nearest multiple of 4 and kept within 64 to
    // 4096: 600 / 8 = 75 gives 76, 650 / 8 = 81.25 gives 80, 200 / 8 = 25 gives 64, and 528 / 8
    // = 66, halfway between 64 and 68, gives 68.
    for (const auto& [width, height, size] :
         std::vector<std::tuple<std::size_t, std::size_t, std::string>>{
             {640, 600, "76"}, {650, 700, "80"}, {300, 200, "64"}, {700, 528, "68"}}) {
        CAPTURE(width, height, size);
        const Image image = random_image(width, height, 1, 21);
        const Image automatic = applied(image, parameters_with({{"region", "automatic"}}));
        const Image fixed = applied(image, parameters_with({{"region_size", size}}));
        CHECK(identical(automatic, fixed));
        // The neighbouring sizes give other results.
        const Image other = applied(
            image, parameters_with({{"region_size", std::to_string(std::stoi(size) + 4)}}));
        CHECK_FALSE(identical(automatic, other));
    }
    // The upper limit needs a shorter side of 32 752 pixels, an image of over a billion
    // pixels: the rule the process takes it from, on its own. 32 752 / 8 = 4094, halfway, gives
    // 4096; one pixel less gives 4092; anything longer stays at 4096.
    using starbench::detail::automatic_equalisation_region;
    CHECK(automatic_equalisation_region(32751) == 4092);
    CHECK(automatic_equalisation_region(32752) == 4096);
    CHECK(automatic_equalisation_region(32784) == 4096);
    CHECK(automatic_equalisation_region(1000000) == 4096);
    CHECK(automatic_equalisation_region(527) == 64);
    CHECK(automatic_equalisation_region(528) == 68);
    CHECK(automatic_equalisation_region(1) == 64);
    CHECK(automatic_equalisation_region(0) == 64);
}

TEST_CASE("adaptive_histogram_equalisation checks its parameters",
          "[adaptive_histogram_equalisation]") {
    const Process& process = equalisation();
    // A size that is not a multiple of 4, with the two nearest that are.
    const std::optional<std::string> problem =
        process.check(parameters_with({{"region_size", "130"}}));
    REQUIRE(problem.has_value());
    CHECK(*problem == "Region Size (130 px) must be a multiple of 4, such as 128 or 132 px.");
    Image image = random_image(40, 30, 1, 22);
    const Image original = image;
    CHECK_THROWS_AS(process.apply(image, parameters_with({{"region_size", "130"}})),
                    starbench::ParameterError);
    CHECK(identical(image, original));
    // Region Automatic does not use the size.
    CHECK_FALSE(
        process.check(parameters_with({{"region", "automatic"}, {"region_size", "130"}})));
    // The ranges.
    ParameterSet set = process.default_parameters();
    CHECK_THROWS_AS(set.set_from_text("region_size", "60"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("region_size", "4100"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("contrast_limit", "0.9"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("contrast_limit", "10.5"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("amount", "-0.1"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("amount", "1.1"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("colour", "lightness"), starbench::ParameterError);
    CHECK_FALSE(process.check(parameters_with({{"region_size", "4096"}})));
    CHECK_FALSE(process.check(parameters_with({{"region_size", "64"}})));
}

TEST_CASE("adaptive_histogram_equalisation gives the same result with any number of threads",
          "[adaptive_histogram_equalisation]") {
    for (const std::size_t channels : {1U, 3U}) {
        Image image = starbench::test::varied_image(301, 211, channels, 23);
        starbench::test::add_special_values(image, 24);
        for (const char* region : {"64", "100"}) {
            CAPTURE(channels, region);
            const ParameterSet set = parameters_with({{"region_size", region}});
            ExecutionContext one;
            one.thread_limit = 1;
            const Image single = applied(image, set, one);
            for (const unsigned threads : {3U, 0U}) {
                ExecutionContext context;
                context.thread_limit = threads;
                CHECK(identical(applied(image, set, context), single));
            }
        }
    }
}

TEST_CASE("adaptive_histogram_equalisation reports progress and stops when cancelled",
          "[adaptive_histogram_equalisation]") {
    const Image image = starbench::test::varied_image(257, 199, 3, 25);
    for (const char* colour : {"brightness", "each_channel"}) {
        CAPTURE(colour);
        const ParameterSet set = parameters_with({{"region_size", "64"}, {"colour", colour}});
        std::vector<double> fractions;
        const auto caller = std::this_thread::get_id();
        bool other_thread = false;
        ExecutionContext context;
        context.progress = [&](double fraction) {
            fractions.push_back(fraction);
            other_thread = other_thread || std::this_thread::get_id() != caller;
        };
        const Image complete = applied(image, set, context);
        CHECK_FALSE(other_thread);
        REQUIRE(fractions.size() >= 3);
        CHECK(fractions.back() == 1.0);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));

        std::atomic<bool> cancel{false};
        ExecutionContext cancelling;
        cancelling.cancel = &cancel;
        cancelling.progress = [&](double fraction) {
            if (fraction > 0.3 && fraction < 1.0) {
                cancel = true;
            }
        };
        Image cancelled = image;
        CHECK_THROWS_AS(equalisation().apply(cancelled, set, cancelling),
                        starbench::ProcessCancelled);
        CHECK(identical(cancelled, image));
    }
}
