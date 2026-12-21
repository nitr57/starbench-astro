// SPDX-License-Identifier: GPL-3.0-or-later

// star_stretch. Expected values come from g(x) = k x / ((k - 1) x + 1), k = 3^amount, computed
// here in long double on x clipped to 0..1, independently of the midtone transfer function that
// the process uses; with a profile hardness h from (1 + ((1 - x) / (k x))^h)^-1, and with the
// colour kept from the formulas at the top of star_stretch.cpp, written out for three channels.

#include "test_support.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::identical;

namespace {

const Process& process(const std::string& identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

const Process& stretch() { return process("star_stretch"); }

ParameterSet with_amount(double amount) {
    ParameterSet set = stretch().default_parameters();
    set.set("amount", amount);
    return set;
}

ParameterSet with(std::initializer_list<std::pair<const char*, double>> values) {
    ParameterSet set = stretch().default_parameters();
    for (const auto& [identifier, value] : values) {
        set.set(identifier, value);
    }
    return set;
}

/// The curve with a hardness at x of 0..1.
long double hard_curve(long double x, double amount, double hardness) {
    if (x <= 0.0L || x >= 1.0L) {
        return x <= 0.0L ? 0.0L : 1.0L;
    }
    const long double k = std::pow(3.0L, static_cast<long double>(amount));
    return 1.0L / (1.0L + std::pow((1.0L - x) / (k * x), static_cast<long double>(hardness)));
}

/// An image of one pixel.
Image pixel(std::initializer_list<float> samples) {
    Image image(1, 1, samples.size());
    std::copy(samples.begin(), samples.end(), image.samples().begin());
    return image;
}

/// Colourful samples over several orders of magnitude, some below 0 and above 1, with the
/// special values of add_special_values.
Image probe_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image = starbench::test::varied_image(width, height, channels, seed);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (float& sample : image.samples()) {
        const double draw = uniform(generator);
        if (draw < 0.5) {
            sample = static_cast<float>(std::pow(10.0, -8.0 * uniform(generator)));
        } else if (draw < 0.55) {
            sample = static_cast<float>(1.0 - std::pow(10.0, -7.0 * uniform(generator)));
        } else if (draw < 0.6) {
            sample = static_cast<float>(1.0 + 50.0 * uniform(generator));
        } else if (draw < 0.65) {
            sample = 0.0F;
        }
    }
    starbench::test::add_special_values(image, seed + 1);
    return image;
}

/// g of the sample, clipped to 0..1 first, rounded to float once.
float expected(float sample, double amount) {
    if (std::isnan(sample)) {
        return sample;
    }
    const long double k = std::pow(3.0L, static_cast<long double>(amount));
    const long double x = std::fmin(1.0L, std::fmax(0.0L, static_cast<long double>(sample)));
    return static_cast<float>(k * x / ((k - 1.0L) * x + 1.0L));
}

/// Whether two floats are equal or neighbours (NaN with NaN).
bool within_one_unit(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    return a == b || std::nextafter(a, b) == b;
}

/// A ramp from below 0 to above 1 with the special values, in one row.
Image ramp() {
    std::vector<float> samples;
    for (int i = -200; i <= 1200; ++i) {
        samples.push_back(static_cast<float>(i) / 1000.0F);
    }
    // Dense near black, where the curve is steepest.
    for (int i = 1; i <= 400; ++i) {
        samples.push_back(static_cast<float>(std::pow(10.0, -8.0 + 8.0 * i / 400.0)));
    }
    for (const float special :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
          -std::numeric_limits<float>::infinity(), -0.0F, 1e-30F}) {
        samples.push_back(special);
    }
    Image image(samples.size(), 1, 1);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        image.at(i, 0) = samples[i];
    }
    return image;
}

} // namespace

TEST_CASE("star_stretch declares its amount, hardness and colour settings", "[star_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(declaration.label == "Star Stretch");
    CHECK(declaration.keeps_size);
    CHECK(declaration.pointwise);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK(declaration.assumes_unit_range);
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == process("midtone_stretch").declaration().gpu->tolerance);
    REQUIRE(declaration.parameters.size() == 4);
    CHECK(declaration.parameters[0].identifier == "amount");
    CHECK(declaration.parameters[1].identifier == "profile_hardness");
    CHECK(declaration.parameters[2].identifier == "colour_keeping");
    CHECK(declaration.parameters[3].identifier == "shadow_falloff");
    CHECK(stretch().default_parameters().real("amount") == 5.0);
    // The defaults of the others leave the curve on each channel alone.
    CHECK(stretch().default_parameters().real("profile_hardness") == 1.0);
    CHECK(stretch().default_parameters().real("colour_keeping") == 0.0);
    CHECK(stretch().default_parameters().real("shadow_falloff") == 0.0);
    ParameterSet set = stretch().default_parameters();
    CHECK_NOTHROW(set.set("amount", 0.0));
    CHECK_NOTHROW(set.set("amount", 8.0));
    CHECK_THROWS_AS(set.set("amount", -0.01), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("amount", 8.01), starbench::ParameterError);
}

TEST_CASE("star_stretch gives k x / ((k - 1) x + 1) with k = 3^amount", "[star_stretch]") {
    for (const double amount : {0.0, 0.25, 1.0, 2.5, 5.0, 6.37, 8.0}) {
        CAPTURE(amount);
        const Image input = ramp();
        Image image = input;
        stretch().apply(image, with_amount(amount));
        std::size_t off = 0;
        for (std::size_t i = 0; i < input.width(); ++i) {
            const float before = input.at(i, 0);
            const float after = image.at(i, 0);
            if (!within_one_unit(after, expected(before, amount))) {
                ++off;
                UNSCOPED_INFO("sample " << before << " gave " << after << ", expected "
                                        << expected(before, amount));
            }
        }
        CHECK(off == 0);
    }
}

TEST_CASE("star_stretch keeps black and white and brings 1 / (k + 1) to one half",
          "[star_stretch]") {
    for (const double amount : {0.5, 3.0, 5.0, 8.0}) {
        CAPTURE(amount);
        const double k = std::pow(3.0, amount);
        Image image(3, 1, 1);
        image.at(0, 0) = 0.0F;
        image.at(1, 0) = 1.0F;
        image.at(2, 0) = static_cast<float>(1.0 / (k + 1.0));
        stretch().apply(image, with_amount(amount));
        CHECK(image.at(0, 0) == 0.0F);
        CHECK(image.at(1, 0) == 1.0F);
        // The sample is 1 / (k + 1) rounded to float; the slope of g there is (k + 1)^2 / (4 k).
        const double rounding =
            std::abs(static_cast<double>(static_cast<float>(1.0 / (k + 1.0))) - 1.0 / (k + 1.0)) *
            (k + 1.0) * (k + 1.0) / (4.0 * k);
        CHECK(std::abs(static_cast<double>(image.at(2, 0)) - 0.5) <= 1e-7 + rounding);
    }
}

TEST_CASE("star_stretch with amount 0 leaves 0..1 as it is and clips the rest", "[star_stretch]") {
    const Image input = ramp();
    Image image = input;
    stretch().apply(image, with_amount(0.0));
    for (std::size_t i = 0; i < input.width(); ++i) {
        const float before = input.at(i, 0);
        const float after = image.at(i, 0);
        CAPTURE(before, after);
        if (std::isnan(before)) {
            CHECK(std::isnan(after));
        } else if (before <= 0.0F) {
            CHECK(after == 0.0F);
        } else if (before >= 1.0F) {
            CHECK(after == 1.0F);
        } else {
            CHECK(after == before);
        }
    }
}

TEST_CASE("star_stretch makes every value below 0 black, also far below", "[star_stretch]") {
    // k x / ((k - 1) x + 1) has its pole at x = -1 / (k - 1); beyond it the formula gives values
    // above 1. The process clips the sample first, so every negative sample is black.
    const double k = std::pow(3.0, 5.0);
    Image image(4, 1, 1);
    image.at(0, 0) = static_cast<float>(-2.0 / (k - 1.0));
    image.at(1, 0) = -0.5F;
    image.at(2, 0) = -1e30F;
    image.at(3, 0) = 0.5F;
    stretch().apply(image, stretch().default_parameters());
    CHECK(image.at(0, 0) == 0.0F);
    CHECK(image.at(1, 0) == 0.0F);
    CHECK(image.at(2, 0) == 0.0F);
}

TEST_CASE("star_stretch is the histogram stretch with the midtone 1 / (3^amount + 1)",
          "[star_stretch]") {
    for (const double amount : {0.0, 1.5, 5.0, 8.0}) {
        CAPTURE(amount);
        const Image input = starbench::test::varied_image(61, 37, 3, 4);
        Image star = input;
        stretch().apply(star, with_amount(amount));
        ParameterSet histogram = process("midtone_stretch").default_parameters();
        histogram.set("midtone", 1.0 / (std::pow(3.0, amount) + 1.0));
        Image midtone = input;
        process("midtone_stretch").apply(midtone, histogram);
        CHECK(identical(star, midtone));
    }
}

TEST_CASE("star_stretch treats mono, colour and four channels alike", "[star_stretch]") {
    const ParameterSet set = with_amount(4.2);
    for (const std::size_t channels : {std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image colour = starbench::test::varied_image(29, 17, channels, 9);
        starbench::test::add_special_values(colour, 3);
        const Image input = colour;
        stretch().apply(colour, set);
        for (std::size_t c = 0; c < channels; ++c) {
            CAPTURE(c);
            Image mono(input.width(), input.height(), 1);
            const auto plane = input.plane(c);
            std::copy(plane.begin(), plane.end(), mono.samples().begin());
            stretch().apply(mono, set);
            const auto result = colour.plane(c);
            bool same = true;
            for (std::size_t i = 0; i < result.size(); ++i) {
                const float a = result[i];
                const float b = mono.samples()[i];
                same = same && (a == b || (std::isnan(a) && std::isnan(b)));
            }
            CHECK(same);
        }
    }
}

TEST_CASE("star_stretch is monotonic and stays within 0..1", "[star_stretch]") {
    for (const double amount : {0.1, 5.0, 8.0}) {
        CAPTURE(amount);
        Image image(2001, 1, 1);
        for (std::size_t i = 0; i < image.width(); ++i) {
            image.at(i, 0) = static_cast<float>(i) / 1600.0F - 0.1F;
        }
        stretch().apply(image, with_amount(amount));
        bool rising = true;
        bool inside = true;
        for (std::size_t i = 0; i < image.width(); ++i) {
            inside = inside && image.at(i, 0) >= 0.0F && image.at(i, 0) <= 1.0F;
            rising = rising && (i == 0 || image.at(i, 0) >= image.at(i - 1, 0));
        }
        CHECK(rising);
        CHECK(inside);
    }
}

TEST_CASE("star_stretch does not depend on the number of threads", "[star_stretch]") {
    const Image input = starbench::test::varied_image(613, 409, 3, 2);
    for (const ParameterSet& set :
         {stretch().default_parameters(), with({{"profile_hardness", 1.4}}),
          with({{"colour_keeping", 0.5}, {"shadow_falloff", 0.7}})}) {
        Image one = input;
        ExecutionContext single;
        single.thread_limit = 1;
        stretch().apply(one, set, single);
        Image all = input;
        stretch().apply(all, set);
        CHECK(identical(one, all));
    }
}

TEST_CASE("star_stretch with a profile hardness gives the power of the curve's ratio",
          "[star_stretch]") {
    for (const double amount : {0.0, 2.5, 5.0, 8.0}) {
        for (const double hardness : {0.5, 0.8, 1.3, 2.0}) {
            CAPTURE(amount, hardness);
            const Image input = ramp();
            Image image = input;
            stretch().apply(image, with({{"amount", amount}, {"profile_hardness", hardness}}));
            std::size_t off = 0;
            for (std::size_t i = 0; i < input.width(); ++i) {
                const float before = input.at(i, 0);
                const float wanted = std::isnan(before)
                                         ? before
                                         : static_cast<float>(hard_curve(before, amount, hardness));
                if (!within_one_unit(image.at(i, 0), wanted)) {
                    ++off;
                    UNSCOPED_INFO("sample " << before << " gave " << image.at(i, 0) << ", expected "
                                            << wanted);
                }
            }
            CHECK(off == 0);
        }
    }
}

TEST_CASE("star_stretch keeps the outline at half brightness with every hardness",
          "[star_stretch]") {
    // With the amount 2, k = 9: the sample 0.1 becomes 1/2; 0.01 gives the ratio
    // 9 * 0.01 / 0.99 = 1/11, so 1/12 at the hardness 1 and 1/122 at 2; 0.5 gives the ratio 9, so
    // 9/10 and 81/82.
    const auto results = [](double hardness) {
        Image image(3, 1, 1);
        image.at(0, 0) = 0.01F;
        image.at(1, 0) = 0.1F;
        image.at(2, 0) = 0.5F;
        stretch().apply(image, with({{"amount", 2.0}, {"profile_hardness", hardness}}));
        return std::array{image.at(0, 0), image.at(1, 0), image.at(2, 0)};
    };
    const auto plain = results(1.0);
    CHECK(std::abs(plain[0] - 1.0F / 12.0F) < 1e-6F);
    CHECK(std::abs(plain[1] - 0.5F) < 1e-6F);
    CHECK(std::abs(plain[2] - 0.9F) < 1e-6F);
    const auto hard = results(2.0);
    CHECK(std::abs(hard[0] - 1.0F / 122.0F) < 1e-6F);
    CHECK(std::abs(hard[1] - 0.5F) < 1e-6F);
    CHECK(std::abs(hard[2] - 81.0F / 82.0F) < 1e-6F);
    const auto soft = results(0.5);
    CHECK(soft[0] > plain[0]);
    CHECK(std::abs(soft[1] - 0.5F) < 1e-6F);
    CHECK(soft[2] < plain[2]);
}

TEST_CASE("star_stretch keeps channel ratios up to white and hue beyond it", "[star_stretch]") {
    // Amount 2, k = 9. The mean of 0.03, 0.06 and 0.09 is 0.06, which the curve brings to
    // 0.54 / 1.48; the channels become 1/2, 1 and 3/2 of that.
    Image faint = pixel({0.03F, 0.06F, 0.09F});
    stretch().apply(faint, with({{"amount", 2.0}, {"colour_keeping", 1.0}}));
    const float level = 0.54F / 1.48F;
    CHECK(std::abs(faint.samples()[0] - 0.5F * level) < 1e-6F);
    CHECK(std::abs(faint.samples()[1] - level) < 1e-6F);
    CHECK(std::abs(faint.samples()[2] - 1.5F * level) < 1e-6F);
    // At mean 1/4 the same curve gives 3/4. The red channel would reach 1.5, so only
    // a third of each channel's distance from the mean fits. The hue and mean survive.
    Image bright = pixel({0.5F, 0.1875F, 0.0625F});
    stretch().apply(bright, with({{"amount", 2.0}, {"colour_keeping", 1.0}}));
    CHECK(bright.samples()[0] == 1.0F);
    CHECK(bright.samples()[1] == 0.6875F);
    CHECK(bright.samples()[2] == 0.5625F);
}

TEST_CASE("star_stretch brightens a coloured star all the way into its clipped core",
          "[star_stretch]") {
    // From wing to centre, the channels saturate one after another.
    for (const double keeping : {0.5, 1.0}) {
        const auto settings = with({{"amount", 5.0}, {"colour_keeping", keeping}});
        double previous = 0.0;
        for (const float peak : {0.001F, 0.01F, 0.1F, 0.5F, 1.0F, 1.5F, 2.0F, 3.0F, 4.0F}) {
            CAPTURE(keeping, peak);
            Image star = pixel({std::min(peak, 1.0F), std::min(peak / 2, 1.0F), peak / 4});
            stretch().apply(star, settings);
            const auto rgb = star.samples();
            const double mean = (static_cast<double>(rgb[0]) + rgb[1] + rgb[2]) / 3.0;
            CHECK(mean > previous);
            CHECK(rgb[0] <= 1.0F);
            CHECK(rgb[0] >= rgb[1]);
            CHECK(rgb[1] >= rgb[2]);
            if (peak >= 1.0F) {
                CHECK(rgb[2] > 0.98F);
            }
            previous = mean;
        }
    }
}

TEST_CASE("star_stretch mixes by Colour keeping and weakens it in the dark by Shadow falloff",
          "[star_stretch]") {
    for (const double keeping : {0.3, 0.5, 1.0}) {
        for (const double falloff : {0.0, 0.5, 2.0}) {
            for (const double hardness : {1.0, 1.5}) {
                CAPTURE(keeping, falloff, hardness);
                const std::array<double, 3> x{0.002, 0.008, 0.005};
                const double amount = 4.0;
                Image image = pixel({0.002F, 0.008F, 0.005F});
                stretch().apply(image, with({{"amount", amount},
                                             {"profile_hardness", hardness},
                                             {"colour_keeping", keeping},
                                             {"shadow_falloff", falloff}}));
                const double level = static_cast<double>(hard_curve(0.005L, amount, hardness));
                const double share = keeping * std::pow(level, falloff);
                for (std::size_t c = 0; c < 3; ++c) {
                    CAPTURE(c);
                    const double alone = static_cast<double>(hard_curve(x[c], amount, hardness));
                    const double wanted = share * x[c] * level / 0.005 + (1.0 - share) * alone;
                    CHECK(std::abs(static_cast<double>(image.samples()[c]) - wanted) < 1e-6);
                }
            }
        }
    }
}

TEST_CASE("star_stretch with the colour kept handles grey, black and missing samples",
          "[star_stretch]") {
    const ParameterSet kept = with({{"colour_keeping", 0.6}, {"shadow_falloff", 0.5}});
    // Grey pixels have no colour to keep: they become what the curve gives.
    Image grey = pixel({0.01F, 0.01F, 0.01F});
    Image plain = grey;
    stretch().apply(grey, kept);
    stretch().apply(plain, stretch().default_parameters());
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(within_one_unit(grey.samples()[c], plain.samples()[c]));
    }
    // Black and negative samples are black, samples above 1 and infinity count as 1.
    Image black = pixel({0.0F, -0.5F, -std::numeric_limits<float>::infinity()});
    stretch().apply(black, kept);
    for (const float sample : black.samples()) {
        CHECK(sample == 0.0F);
    }
    // (among dark pixels, so that the image counts as scaled to 0..1).
    Image white(5, 1, 3);
    white.at(0, 0, 0) = 1.0F;
    white.at(0, 0, 1) = 7.0F;
    white.at(0, 0, 2) = std::numeric_limits<float>::infinity();
    stretch().apply(white, kept);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(white.at(0, 0, c) == 1.0F);
    }
    // A sample without a value stays so and is left out of the brightness.
    Image gap = pixel({0.01F, std::numeric_limits<float>::quiet_NaN(), 0.03F});
    Image two = pixel({0.01F, 0.03F});
    stretch().apply(gap, kept);
    stretch().apply(two, kept);
    CHECK(gap.samples()[0] == two.samples()[0]);
    CHECK(std::isnan(gap.samples()[1]));
    CHECK(gap.samples()[2] == two.samples()[1]);
    // One channel has no colour: the colour settings have no effect.
    Image mono = ramp();
    Image other = mono;
    stretch().apply(mono, kept);
    stretch().apply(other, stretch().default_parameters());
    CHECK(identical(mono, other));
}

TEST_CASE("star_stretch on a GPU device stays within its tolerance", "[star_stretch][gpu]") {
    const double limit = stretch().declaration().gpu->tolerance;
    starbench::test::on_each_device([&](GpuDevice& device) {
        for (const double amount : {0.0, 2.0, 5.0, 8.0}) {
            CAPTURE(amount);
            Image input = starbench::test::varied_image(301, 203, 3, 6);
            starbench::test::add_special_values(input, 2);
            Image cpu = input;
            stretch().apply(cpu, with_amount(amount));
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            stretch().apply(gpu, with_amount(amount), context);
            double largest = 0.0;
            bool same_kind = true;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const float a = cpu.samples()[i];
                const float b = gpu.samples()[i];
                if (std::isnan(a) || std::isnan(b)) {
                    same_kind = same_kind && std::isnan(a) && std::isnan(b);
                    continue;
                }
                largest = std::max(largest, std::abs(static_cast<double>(a) - b));
            }
            CHECK(same_kind);
            CHECK(largest <= limit);
        }
    });
}

TEST_CASE("star_stretch with hardness and colour on a GPU device stays within its tolerance",
          "[star_stretch][gpu]") {
    const double limit = stretch().declaration().gpu->tolerance;
    starbench::test::on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            WARN(device.info().name << " has no 64-bit floating point: these settings run on the "
                                       "processor there");
            return;
        }
        double largest = 0.0;
        std::size_t disagreeing = 0;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            const Image input =
                probe_image(67, 41, channels, 50U + static_cast<unsigned>(channels));
            for (const double amount : {0.0, 5.0, 8.0}) {
                for (const double hardness : {0.5, 1.0, 1.37, 2.0}) {
                    for (const auto& [keeping, falloff] :
                         {std::pair{0.0, 0.0}, std::pair{0.5, 0.0}, std::pair{0.8, 0.45},
                          std::pair{1.0, 0.0}, std::pair{1.0, 3.0}}) {
                        const ParameterSet set = with({{"amount", amount},
                                                       {"profile_hardness", hardness},
                                                       {"colour_keeping", keeping},
                                                       {"shadow_falloff", falloff}});
                        // Without hardness and colour midtone_transfer.comp computes the image,
                        // which the tolerance alone bounds.
                        const bool own_kernel = hardness != 1.0 || (keeping > 0.0 && channels > 1);
                        Image cpu = input;
                        stretch().apply(cpu, set);
                        Image gpu = input;
                        ExecutionContext context;
                        context.gpu.device = &device;
                        // Small tiles for one of the settings.
                        context.gpu.max_tile_pixels = amount == 5.0 ? 500 : 0;
                        bool on_processor = false;
                        context.messages = [&](std::string_view message) {
                            on_processor =
                                on_processor || message.find("processor") != std::string_view::npos;
                        };
                        stretch().apply(gpu, set, context);
                        CHECK_FALSE(on_processor);
                        for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                            const float a = cpu.samples()[i];
                            const float b = gpu.samples()[i];
                            if (std::isnan(a) || std::isnan(b)) {
                                disagreeing += std::isnan(a) && std::isnan(b) ? 0U : 1U;
                                continue;
                            }
                            const double difference = std::abs(static_cast<double>(a) - b);
                            largest = own_kernel ? std::max(largest, difference) : largest;
                            disagreeing += difference <= limit ? 0U : 1U;
                        }
                    }
                }
            }
        }
        CHECK(disagreeing == 0);
        // The absolute error bound derived in star_stretch.comp.
        CHECK(largest <= std::ldexp(1.0, -24));
    });
}

TEST_CASE("star_stretch keeps the colour of more than four channels on the processor",
          "[star_stretch][gpu]") {
    starbench::test::on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const Image input = probe_image(31, 17, 5, 60);
        const ParameterSet set = with({{"colour_keeping", 0.5}});
        Image cpu = input;
        stretch().apply(cpu, set);
        Image gpu = input;
        ExecutionContext context;
        context.gpu.device = &device;
        bool on_processor = false;
        context.messages = [&](std::string_view message) {
            on_processor =
                on_processor || message.find("at most 4 channels") != std::string_view::npos;
        };
        stretch().apply(gpu, set, context);
        CHECK(on_processor);
        CHECK(identical(cpu, gpu));
    });
}
