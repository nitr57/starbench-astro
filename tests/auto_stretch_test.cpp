// SPDX-License-Identifier: GPL-3.0-or-later

// auto_stretch. Expected black points and midtones are worked out here from the definitions:
// black = max(0, median - shadow_clipping * 1.4826 * MAD), x = (median - black) / (1 - black),
// and the midtone m with f(x) = target for f(x) = ((m - 1) x) / ((2m - 1) x - m).

#include "processes/midtone_transfer.h"
#include "test_support.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::test::identical;

namespace {

const Process& auto_stretch() {
    const Process* process = starbench::find_process("auto_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters(double target = 0.25, double clipping = 2.8, bool linked = true) {
    ParameterSet set = auto_stretch().default_parameters();
    set.set("background_target", target);
    set.set("shadow_clipping", clipping);
    set.set("link_channels", linked);
    return set;
}

/// The transfer function, written out independently of the engine.
double transfer(double value, double black, double midtone) {
    const double x = std::clamp((value - black) / (1.0 - black), 0.0, 1.0);
    return ((midtone - 1.0) * x) / ((2.0 * midtone - 1.0) * x - midtone);
}

/// The midtone that maps x to target, solved here by bisection rather than with the closed form
/// of the engine: f rises with x and falls with m.
double midtone_by_bisection(double x, double target) {
    double low = 0.0;
    double high = 1.0;
    for (int i = 0; i < 200; ++i) {
        const double middle = (low + high) / 2.0;
        const double y = ((middle - 1.0) * x) / ((2.0 * middle - 1.0) * x - middle);
        (y > target ? low : high) = middle;
    }
    return (low + high) / 2.0;
}

/// Black point and midtone as the description defines them, from a median and a MAD.
struct Expected {
    double black;
    double midtone;
};

Expected expected_settings(double median, double mad, double target, double clipping) {
    const double black = std::max(0.0, median - clipping * 1.4826 * mad);
    const double x = (median - black) / (1.0 - black);
    return {black, midtone_by_bisection(x, target)};
}

/// A one-row mono image with the given samples.
Image row(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    std::copy(samples.begin(), samples.end(), image.samples().begin());
    return image;
}

/// A linear sky: per channel a background with Gaussian noise, and about 2 % stars. Odd width
/// and height, so every channel has an odd number of samples and its median is one of them.
Image sky(std::size_t channels, const std::vector<float>& backgrounds, float noise,
          unsigned seed = 1, std::size_t width = 701, std::size_t height = 451) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> star(0.05F, 1.0F);
    std::uniform_int_distribution<int> percent(0, 99);
    for (std::size_t c = 0; c < channels; ++c) {
        std::normal_distribution<float> background(backgrounds[c], noise);
        for (float& sample : image.plane(c)) {
            sample = percent(generator) < 2 ? star(generator) : background(generator);
        }
    }
    return image;
}

double median_of(const Image& image, std::size_t channel) {
    return starbench::image_statistics(image)[channel].median;
}

/// The error message of applying the process, or an empty string if it succeeded. The image
/// must be unchanged after an error.
std::string error_of(const Image& original, const ParameterSet& set) {
    Image image = original;
    try {
        auto_stretch().apply(image, set);
    } catch (const ProcessError& error) {
        CHECK(identical(image, original));
        return error.what();
    }
    return {};
}

/// Whether the samples in 0..1 are unchanged and the others clipped to 0 or 1 (NaN kept).
bool unchanged_except_clipping(std::span<const float> before, std::span<const float> after) {
    bool same = before.size() == after.size();
    for (std::size_t i = 0; same && i < before.size(); ++i) {
        const float value = before[i];
        if (std::isnan(value)) {
            same = std::isnan(after[i]);
        } else {
            same = after[i] == std::clamp(value, 0.0F, 1.0F);
        }
    }
    return same;
}

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();

/// Output median within this of the target: the output is rounded to float once (about 3e-8 at
/// 0.25), and the black point and midtone are derived in double precision.
constexpr double median_tolerance = 1e-6;

} // namespace

TEST_CASE("auto_stretch declares its parameters", "[auto_stretch]") {
    const auto& declaration = auto_stretch().declaration();
    CHECK(declaration.label == "Auto Stretch");
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.parameters.size() == 3);
    CHECK(declaration.parameters[0].identifier == "background_target");
    CHECK_FALSE(declaration.parameters[0].advanced);
    CHECK(declaration.parameters[1].identifier == "link_channels");
    CHECK_FALSE(declaration.parameters[1].advanced);
    CHECK(declaration.parameters[2].identifier == "shadow_clipping");
    CHECK(declaration.parameters[2].advanced);

    const ParameterSet defaults = auto_stretch().default_parameters();
    CHECK(defaults.real("background_target") == 0.25);
    CHECK(defaults.real("shadow_clipping") == 2.8);
    CHECK(defaults.boolean("link_channels"));
}

TEST_CASE("midtone_for gives the midtone that maps x to the target", "[auto_stretch]") {
    for (const double x : {1e-7, 0.0001, 0.002, 0.05, 0.25, 0.4, 0.9, 0.999}) {
        for (const double target : {0.01, 0.1, 0.25, 0.5, 0.75}) {
            CAPTURE(x, target);
            const double m = starbench::detail::midtone_for(x, target);
            CHECK(m > 0.0);
            CHECK(m < 1.0);
            // Near x = 1 the evaluation of f itself loses digits to cancellation.
            CHECK_THAT(((m - 1.0) * x) / ((2.0 * m - 1.0) * x - m), WithinAbs(target, 1e-12));
            CHECK_THAT(m, WithinAbs(midtone_by_bisection(x, target), 1e-12));
        }
        CHECK_THAT(starbench::detail::midtone_for(x, x), WithinAbs(0.5, 1e-15));
    }
}

TEST_CASE("auto_stretch derives black point and midtone from median and MAD", "[auto_stretch]") {
    // Values that are exact in float. Median m = 2^-6; four values each at m - d and m + d with
    // d = 2^-9; three low and three high outliers. Sorted, the eighth of 15 values is m. The
    // deviations are 0, eight times d and six larger ones, so the MAD is d.
    const float m = 0.015625F;
    const float d = 0.001953125F;
    const std::vector<float> samples{0.0F,  0.00732421875F, 0.0078125F, m - d, m - d,
                                     m - d, m - d,          m,          m + d, m + d,
                                     m + d, m + d,          0.25F,      0.5F,  1.0F};
    const Image original = row(samples);
    const auto statistics = starbench::image_statistics(original);
    REQUIRE(statistics[0].median == static_cast<double>(m));
    REQUIRE(statistics[0].mad == static_cast<double>(d));

    for (const double target : {0.25, 0.1, 0.4}) {
        for (const double clipping : {2.8, 1.0, 6.0}) {
            CAPTURE(target, clipping);
            const Expected expected =
                expected_settings(static_cast<double>(m), static_cast<double>(d), target, clipping);
            Image image = original;
            auto_stretch().apply(image, parameters(target, clipping));
            for (std::size_t i = 0; i < samples.size(); ++i) {
                CAPTURE(i, samples[i]);
                CHECK_THAT(image.at(i, 0),
                           WithinAbs(transfer(samples[i], expected.black, expected.midtone), 1e-6));
            }
            // The median reaches the target; 0 and 1 stay in place.
            CHECK_THAT(image.at(7, 0), WithinAbs(target, median_tolerance));
            CHECK(image.at(0, 0) == 0.0F);
            CHECK(image.at(14, 0) == 1.0F);
        }
    }

    // With the default clipping the black point is m - 4.15128 d = 0.007517...: the sample
    // just below it becomes black, the one just above it does not.
    Image image = original;
    auto_stretch().apply(image, parameters());
    CHECK(image.at(1, 0) == 0.0F);
    CHECK(image.at(2, 0) > 0.0F);
}

TEST_CASE("auto_stretch brings the background of a linear sky to the target", "[auto_stretch]") {
    const Image original = sky(1, {0.0021F}, 0.0003F);
    for (const double target : {0.25, 0.15}) {
        CAPTURE(target);
        Image image = original;
        auto_stretch().apply(image, parameters(target));
        CHECK_THAT(median_of(image, 0), WithinAbs(target, median_tolerance));
    }
}

TEST_CASE("auto_stretch links or separates the colour channels", "[auto_stretch]") {
    // An orange cast: red background above green above blue.
    const std::vector<float> backgrounds{0.006F, 0.004F, 0.002F};
    const Image original = sky(3, backgrounds, 0.0002F, 4);
    const auto statistics = starbench::image_statistics(original);

    SECTION("linked: one black point and midtone, the colour cast is kept") {
        // Black point: the lowest of the channels' own; the mean of the medians goes to the
        // target.
        double black = 1.0;
        double median_sum = 0.0;
        for (const auto& channel : statistics) {
            black =
                std::min(black, expected_settings(channel.median, channel.mad, 0.25, 2.8).black);
            median_sum += channel.median;
        }
        const double mean_median = median_sum / 3.0;
        const double midtone = midtone_by_bisection((mean_median - black) / (1.0 - black), 0.25);

        Image image = original;
        auto_stretch().apply(image, parameters(0.25, 2.8, true));
        bool as_expected = true;
        for (std::size_t c = 0; c < 3; ++c) {
            const auto before = original.plane(c);
            const auto after = image.plane(c);
            for (std::size_t i = 0; i < before.size(); ++i) {
                as_expected =
                    as_expected && std::abs(after[i] - transfer(before[i], black, midtone)) < 1e-6;
            }
        }
        CHECK(as_expected);
        const double red = median_of(image, 0);
        const double green = median_of(image, 1);
        const double blue = median_of(image, 2);
        CHECK(red > green);
        CHECK(green > blue);
        CHECK(blue > 0.0); // the blue background is not clipped to black
        CHECK(red > 0.25);
        CHECK(blue < 0.25);
    }

    SECTION("not linked: every channel's background reaches the target") {
        Image image = original;
        auto_stretch().apply(image, parameters(0.25, 2.8, false));
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            CHECK_THAT(median_of(image, c), WithinAbs(0.25, median_tolerance));
            const Expected expected =
                expected_settings(statistics[c].median, statistics[c].mad, 0.25, 2.8);
            const auto before = original.plane(c);
            const auto after = image.plane(c);
            bool as_expected = true;
            for (std::size_t i = 0; i < before.size(); ++i) {
                as_expected = as_expected && std::abs(after[i] - transfer(before[i], expected.black,
                                                                          expected.midtone)) < 1e-6;
            }
            CHECK(as_expected);
        }
    }

    SECTION("mono: linked and not linked give the same result") {
        const Image mono = sky(1, {0.003F}, 0.0002F, 8);
        Image linked = mono;
        Image separate = mono;
        auto_stretch().apply(linked, parameters(0.25, 2.8, true));
        auto_stretch().apply(separate, parameters(0.25, 2.8, false));
        CHECK(identical(linked, separate));
    }
}

TEST_CASE("auto_stretch with a MAD of 0 uses black point 0", "[auto_stretch]") {
    SECTION("constant image: every pixel becomes the target") {
        Image image(9, 7, 1);
        std::fill(image.samples().begin(), image.samples().end(), 0.01F);
        auto_stretch().apply(image, parameters());
        for (const float sample : image.samples()) {
            CHECK_THAT(sample, WithinAbs(0.25, median_tolerance));
        }
    }
    SECTION("more than half of the samples equal, others above and below") {
        // Median 0.01, MAD 0; black point 0, so 0.005 is not clipped.
        Image image = row({0.005F, 0.01F, 0.01F, 0.01F, 0.02F});
        auto_stretch().apply(image, parameters());
        const double midtone = midtone_by_bisection(static_cast<double>(0.01F), 0.25);
        CHECK_THAT(image.at(1, 0), WithinAbs(0.25, median_tolerance));
        CHECK_THAT(image.at(0, 0), WithinAbs(transfer(0.005F, 0.0, midtone), 1e-6));
        CHECK(image.at(0, 0) > 0.0F);
    }
    SECTION("a constant channel next to normal ones, not linked") {
        Image image = sky(3, {0.003F, 0.003F, 0.003F}, 0.0002F, 2, 101, 51);
        std::fill(image.plane(1).begin(), image.plane(1).end(), 0.02F);
        auto_stretch().apply(image, parameters(0.25, 2.8, false));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK_THAT(median_of(image, c), WithinAbs(0.25, median_tolerance));
        }
    }
}

TEST_CASE("auto_stretch stops when the background is at or below 0", "[auto_stretch]") {
    // More than half of the image black, as with wide empty borders.
    std::vector<float> samples(101, 0.0F);
    for (std::size_t i = 0; i < 40; ++i) {
        samples[i] = 0.002F + static_cast<float>(i) * 0.0001F;
    }
    const Image borders = row(samples);
    const std::string message = error_of(borders, parameters());
    CHECK_THAT(message, ContainsSubstring("the background (median 0) is at or below 0"));
    CHECK_THAT(message, ContainsSubstring("Crop such borders"));

    // A negative background, as after a background extraction without offset.
    std::vector<float> negative;
    for (int i = 0; i < 51; ++i) {
        negative.push_back(-0.001F + static_cast<float>(i) * 0.00001F);
    }
    CHECK_THAT(error_of(row(negative), parameters()), ContainsSubstring("at or below 0"));

    // RGB with a black blue channel: not linked, the blue channel is named; linked, the average
    // background is above 0 and the image is stretched.
    Image rgb = sky(3, {0.004F, 0.003F, 0.003F}, 0.0002F, 3, 101, 51);
    std::fill(rgb.plane(2).begin(), rgb.plane(2).end(), 0.0F);
    CHECK_THAT(error_of(rgb, parameters(0.25, 2.8, false)),
               ContainsSubstring("the background of the blue channel (median 0) is at or below 0"));
    CHECK(error_of(rgb, parameters(0.25, 2.8, true)).empty());
}

TEST_CASE("auto_stretch leaves a composite whose background is at white as it is",
          "[auto_stretch][composite]") {
    // The sky of the green channel at 1.25, as a layer below that adds light can bring it there.
    Image bright = sky(3, {0.004F, 1.25F, 0.003F}, 0.0002F, 9, 101, 51);
    bright.at(5, 5, 0) = -0.25F;
    bright.at(6, 5, 0) = std::numeric_limits<float>::quiet_NaN();
    for (const bool linked : {true, false}) {
        CAPTURE(linked);
        const ParameterSet set = parameters(0.25, 2.8, linked);
        CHECK_THAT(error_of(bright, set), ContainsSubstring("is at or above 1"));

        std::vector<std::string> cautions;
        std::any measured;
        ExecutionContext context;
        context.composite = true;
        context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
        context.measurements = [&](const std::any& found) { measured = found; };
        Image layer = bright;
        auto_stretch().apply(layer, set, context);
        CHECK(identical(layer, bright));
        CHECK(cautions == std::vector<std::string>{"Auto Stretch: the sky is at or above white, "
                                                   "so the image is left as it is."});

        // A preview of a part, with what was measured on the whole.
        REQUIRE(auto_stretch().runs_measured(set, measured));
        ExecutionContext preview;
        preview.composite = true;
        preview.measured = measured;
        Image pixel(1, 1, 3);
        pixel.at(0, 0, 0) = 0.004F;
        pixel.at(0, 0, 1) = 1.5F;
        pixel.at(0, 0, 2) = 0.003F;
        const Image before = pixel;
        auto_stretch().apply(pixel, set, preview);
        CHECK(identical(pixel, before));
    }
    starbench::test::on_each_device([&](starbench::GpuDevice& device) {
        ExecutionContext context;
        context.composite = true;
        context.gpu.device = &device;
        Image layer = bright;
        auto_stretch().apply(layer, parameters(), context);
        CHECK(identical(layer, bright));
    });
}

TEST_CASE("auto_stretch does not darken a background above the target", "[auto_stretch]") {
    // An image that was stretched before: background around 0.4, some values outside 0..1.
    Image stretched = sky(1, {0.4F}, 0.05F, 6, 101, 51);
    stretched.at(0, 0) = -0.2F;
    stretched.at(1, 0) = 1.3F;
    stretched.at(2, 0) = not_a_number;
    for (const bool linked : {true, false}) {
        Image image = stretched;
        auto_stretch().apply(image, parameters(0.25, 2.8, linked));
        CHECK(unchanged_except_clipping(stretched.samples(), image.samples()));
    }

    // Not linked: only the channel above the target is left as it is.
    Image rgb = sky(3, {0.003F, 0.4F, 0.003F}, 0.0002F, 7, 101, 51);
    Image image = rgb;
    auto_stretch().apply(image, parameters(0.25, 2.8, false));
    CHECK(unchanged_except_clipping(rgb.plane(1), image.plane(1)));
    CHECK_THAT(median_of(image, 0), WithinAbs(0.25, median_tolerance));
    CHECK_THAT(median_of(image, 2), WithinAbs(0.25, median_tolerance));
}

TEST_CASE("auto_stretch handles channels and images without finite values", "[auto_stretch]") {
    Image rgb = sky(3, {0.003F, 0.002F, 0.0025F}, 0.0002F, 9, 101, 51);
    std::fill(rgb.plane(2).begin(), rgb.plane(2).end(), not_a_number);

    SECTION("not linked: the empty channel stays, the others reach the target") {
        Image image = rgb;
        auto_stretch().apply(image, parameters(0.25, 2.8, false));
        CHECK(std::all_of(image.plane(2).begin(), image.plane(2).end(),
                          [](float sample) { return std::isnan(sample); }));
        CHECK_THAT(median_of(image, 0), WithinAbs(0.25, median_tolerance));
        CHECK_THAT(median_of(image, 1), WithinAbs(0.25, median_tolerance));
    }
    SECTION("linked: the settings come from the channels with values") {
        Image image = rgb;
        auto_stretch().apply(image, parameters(0.25, 2.8, true));
        CHECK(std::all_of(image.plane(2).begin(), image.plane(2).end(),
                          [](float sample) { return std::isnan(sample); }));
        // The mean of the medians of red and green reaches the target.
        const auto statistics = starbench::image_statistics(rgb);
        double black = 1.0;
        for (std::size_t c = 0; c < 2; ++c) {
            black = std::min(
                black, expected_settings(statistics[c].median, statistics[c].mad, 0.25, 2.8).black);
        }
        const double mean_median = (statistics[0].median + statistics[1].median) / 2.0;
        const double midtone = midtone_by_bisection((mean_median - black) / (1.0 - black), 0.25);
        for (std::size_t c = 0; c < 2; ++c) {
            bool as_expected = true;
            for (std::size_t i = 0; i < rgb.plane_size(); ++i) {
                as_expected =
                    as_expected &&
                    std::abs(image.plane(c)[i] - transfer(rgb.plane(c)[i], black, midtone)) < 1e-6;
            }
            CHECK(as_expected);
        }
    }
    SECTION("no finite value at all: an error") {
        Image empty(5, 4, 3);
        std::fill(empty.samples().begin(), empty.samples().end(), not_a_number);
        empty.at(0, 0, 1) = std::numeric_limits<float>::infinity();
        for (const bool linked : {true, false}) {
            CHECK_THAT(error_of(empty, parameters(0.25, 2.8, linked)),
                       ContainsSubstring("no pixel value that is a finite number"));
        }
    }
}

TEST_CASE("auto_stretch measures only the channels a display shows", "[auto_stretch]") {
    // A colour or grey sky, with an alpha channel of one value or without a value.
    for (const std::size_t shown : {std::size_t{3}, std::size_t{1}}) {
        const Image alone = sky(shown, {0.003F, 0.002F, 0.0025F}, 0.0002F, 9, 101, 51);
        for (const float alpha : {1.0F, 0.5F, 0.0F, not_a_number}) {
            Image with_alpha(alone.width(), alone.height(), shown + 1);
            std::copy(alone.samples().begin(), alone.samples().end(), with_alpha.samples().begin());
            std::fill(with_alpha.plane(shown).begin(), with_alpha.plane(shown).end(), alpha);
            for (const bool linked : {true, false}) {
                CAPTURE(shown, alpha, linked);
                Image expected = alone;
                auto_stretch().apply(expected, parameters(0.25, 2.8, linked));
                Image image = with_alpha;
                REQUIRE_NOTHROW(auto_stretch().apply(image, parameters(0.25, 2.8, linked)));
                for (std::size_t c = 0; c < shown; ++c) {
                    CHECK(std::equal(image.plane(c).begin(), image.plane(c).end(),
                                     expected.plane(c).begin()));
                }
                // Linked, the further channel goes through the common curve; else it stays.
                const float after = image.plane(shown)[0];
                if (std::isnan(alpha)) {
                    CHECK(std::isnan(after));
                } else if (linked && alpha == 0.5F) {
                    CHECK(after > 0.9F);
                } else {
                    CHECK(after == alpha);
                }
            }
        }
    }
    // The shown channels without any value: nothing to measure, whatever the alpha channel holds.
    Image empty(5, 4, 4);
    std::fill(empty.samples().begin(), empty.samples().end(), not_a_number);
    std::fill(empty.plane(3).begin(), empty.plane(3).end(), 0.1F);
    CHECK_THAT(error_of(empty, parameters()),
               ContainsSubstring("no pixel value that is a finite number"));
}

TEST_CASE("auto_stretch and values outside 0..1", "[auto_stretch]") {
    SECTION("a background at or above 1 is an error") {
        // Raw counts stored as floating-point numbers.
        Image counts = sky(1, {1200.0F}, 30.0F, 10, 31, 21);
        const std::string message = error_of(counts, parameters());
        CHECK_THAT(message, ContainsSubstring("the background (median 1"));
        CHECK_THAT(message, ContainsSubstring("is at or above 1"));
        CHECK_THAT(message, ContainsSubstring("scale the image to 0 to 1"));

        // A green background of 2.5, so that its median starts with 2 whatever the noise is.
        Image rgb = sky(3, {0.003F, 2.5F, 0.003F}, 0.0002F, 11, 31, 21);
        for (const bool linked : {true, false}) {
            CHECK_THAT(error_of(rgb, parameters(0.25, 2.8, linked)),
                       ContainsSubstring("the background of the green channel (median 2"));
        }
    }
    SECTION("single values outside 0..1 are measured and clipped") {
        Image image = sky(1, {0.003F}, 0.0002F, 12, 101, 51);
        image.at(0, 0) = -0.5F;
        image.at(1, 0) = 3.0F;
        image.at(2, 0) = -std::numeric_limits<float>::infinity();
        image.at(3, 0) = std::numeric_limits<float>::infinity();
        auto_stretch().apply(image, parameters());
        CHECK(image.at(0, 0) == 0.0F);
        CHECK(image.at(1, 0) == 1.0F);
        CHECK(image.at(2, 0) == 0.0F);
        CHECK(image.at(3, 0) == 1.0F);
        CHECK_THAT(median_of(image, 0), WithinAbs(0.25, median_tolerance));
    }
}

TEST_CASE("auto_stretch keeps NaN and ignores it when measuring", "[auto_stretch]") {
    Image with_nan = sky(1, {0.003F}, 0.0002F, 13, 101, 51);
    std::vector<float> finite;
    for (std::size_t i = 0; i < with_nan.sample_count(); ++i) {
        if (i % 7 == 3) {
            with_nan.samples()[i] = not_a_number;
        } else {
            finite.push_back(with_nan.samples()[i]);
        }
    }
    Image without_nan = row(finite);
    auto_stretch().apply(with_nan, parameters());
    auto_stretch().apply(without_nan, parameters());
    std::size_t next = 0;
    bool as_expected = true;
    for (std::size_t i = 0; i < with_nan.sample_count(); ++i) {
        const float sample = with_nan.samples()[i];
        if (i % 7 == 3) {
            as_expected = as_expected && std::isnan(sample);
        } else {
            as_expected = as_expected && sample == without_nan.samples()[next++];
        }
    }
    CHECK(as_expected);
}

TEST_CASE("auto_stretch does not depend on the number of threads", "[auto_stretch]") {
    // Large enough for the histogram passes of the median and MAD selection.
    const Image original = sky(3, {0.005F, 0.004F, 0.003F}, 0.0003F, 14, 1001, 801);
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const bool linked : {true, false}) {
        CAPTURE(linked);
        Image single = original;
        ExecutionContext one;
        one.thread_limit = 1;
        auto_stretch().apply(single, parameters(0.25, 2.8, linked), one);
        CHECK_FALSE(identical(single, original));
        for (const unsigned threads : {3U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            auto_stretch().apply(multi, parameters(0.25, 2.8, linked), context);
            CHECK(identical(single, multi));
        }
    }
}

TEST_CASE("auto_stretch reports progress once from 0 to 1", "[auto_stretch]") {
    std::vector<double> fractions;
    ExecutionContext context;
    // One thread, so that the calling thread does every block and reports after each.
    context.thread_limit = 1;
    context.progress = [&](double fraction) { fractions.push_back(fraction); };
    Image image = sky(3, {0.005F, 0.004F, 0.003F}, 0.0003F, 15, 1001, 801);
    auto_stretch().apply(image, parameters(), context);
    REQUIRE(fractions.size() > 10);
    CHECK(fractions.back() == 1.0);
    bool rising = true;
    for (std::size_t i = 1; i < fractions.size(); ++i) {
        rising = rising && fractions[i] >= fractions[i - 1];
    }
    CHECK(rising);
    // Both parts report: some fractions in the statistics part, some in the stretch.
    CHECK(std::any_of(fractions.begin(), fractions.end(),
                      [](double fraction) { return fraction > 0.0 && fraction < 0.5; }));
    CHECK(std::any_of(fractions.begin(), fractions.end(),
                      [](double fraction) { return fraction > 0.7 && fraction < 1.0; }));
}

TEST_CASE("auto_stretch reuses the full channel statistics across settings", "[auto_stretch]") {
    Image input(19, 13, 3);
    for (std::size_t i = 0; i < input.sample_count(); ++i) {
        input.samples()[i] = 0.02F + 0.001F * static_cast<float>(i % 23);
    }
    input.samples()[7] = std::numeric_limits<float>::quiet_NaN();
    std::any saved;
    ExecutionContext context;
    context.measurements = [&](const std::any& result) { saved = result; };
    Image first = input;
    auto_stretch().apply(first, parameters(), context);
    const auto changed = parameters(0.35, 1.8, false);
    REQUIRE(auto_stretch().runs_measured(changed, saved));
    CHECK_FALSE(auto_stretch().runs_measured(changed, std::any(123)));
    context.measured = saved;
    saved.reset();
    Image expected = input;
    auto_stretch().apply(expected, changed);
    Image actual = input;
    auto_stretch().apply(actual, changed, context);
    CHECK_FALSE(saved.has_value());
    CHECK(identical(actual, expected));
    Image pixel(1, 1, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        pixel.plane(c)[0] = input.plane(c)[9];
    }
    auto_stretch().apply(pixel, changed, context);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(pixel.plane(c)[0] == expected.plane(c)[9]);
    }
    Image mono(1, 1, 1);
    mono.samples()[0] = 0.03F;
    auto_stretch().apply(mono, changed, context);
    CHECK(saved.has_value());
}
