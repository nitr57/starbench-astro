// SPDX-License-Identifier: GPL-3.0-or-later

// masked_stretch. The expected results come from the method as the top of masked_stretch.cpp
// describes it, written out here once more in plain double precision (reference_stretch), with
// the black point and the background found by sorting and the midtone by a bisection of its own.
// The properties the process is for are measured on synthetic star fields: the background reaches
// the target, the order of the values is kept, bright stars stay below white and narrower than
// after one midtone stretch to the same background, and more steps converge to a limit.

#include "processes/masked_steps_table.h"
#include "processes/masked_stretch.h"
#include "processes/midtone_transfer.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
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

const Process& masked_stretch() {
    const Process* process = starbench::find_process("masked_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet parameters(double target = 0.125, std::int64_t steps = 100,
                        const char* protect_by = "mean") {
    ParameterSet set = masked_stretch().default_parameters();
    set.set("background_target", target);
    set.set("steps", steps);
    set.set_from_text("protect_by", protect_by);
    return set;
}

Image stretched(const Image& input, const ParameterSet& set, const ExecutionContext& context = {}) {
    Image image = input;
    masked_stretch().apply(image, set, context);
    return image;
}

/// A sky of the given level with Gaussian noise and round stars of the given peaks above it, in a
/// row along the middle, with a Gaussian profile of standard deviation sigma; every channel c is
/// the mono field times factors[c].
struct StarField {
    Image image;
    std::vector<std::size_t> star_x;
    std::size_t star_y = 0;
};

StarField star_field(const std::vector<double>& peaks, std::vector<double> factors = {1.0},
                     double sky = 0.002, double noise = 0.0004, unsigned seed = 5) {
    constexpr std::size_t spacing = 48;
    constexpr double sigma = 1.5;
    const std::size_t width = spacing * peaks.size();
    const std::size_t height = 48;
    StarField field;
    field.image = Image(width, height, factors.size());
    field.star_y = height / 2;
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        field.star_x.push_back(spacing / 2 + spacing * i);
    }
    std::mt19937 generator(seed);
    std::normal_distribution<double> scatter(0.0, noise);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            double value = sky + scatter(generator);
            for (std::size_t i = 0; i < peaks.size(); ++i) {
                const double dx = static_cast<double>(x) - static_cast<double>(field.star_x[i]);
                const double dy = static_cast<double>(y) - static_cast<double>(field.star_y);
                value += peaks[i] * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
            }
            for (std::size_t c = 0; c < factors.size(); ++c) {
                field.image.at(x, y, c) =
                    static_cast<float>(std::clamp(value * factors[c], 0.0, 1.0));
            }
        }
    }
    return field;
}

// --- The method written out once more --------------------------------------------------------

/// The finite samples, sorted.
std::vector<double> sorted_finite(std::span<const float> samples) {
    std::vector<double> values;
    for (const float sample : samples) {
        if (std::isfinite(sample)) {
            values.push_back(sample);
        }
    }
    std::sort(values.begin(), values.end());
    return values;
}

double median_of(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

double spread(double value, double black) {
    if (std::isnan(value)) {
        return value;
    }
    return std::clamp((value - black) / (1.0 - black), 0.0, 1.0);
}

/// One pixel through the steps: k from the values that are numbers, then the mixed transfer.
void reference_steps(std::vector<double>& pixel, double midtone, std::size_t steps,
                     bool brightest) {
    for (std::size_t i = 0; i < steps; ++i) {
        double sum = 0.0;
        double largest = 0.0;
        std::size_t count = 0;
        for (const double x : pixel) {
            if (!std::isnan(x)) {
                sum += x;
                largest = std::max(largest, x);
                ++count;
            }
        }
        const double k = brightest ? largest : sum / static_cast<double>(count);
        for (double& x : pixel) {
            if (!std::isnan(x)) {
                const double t = ((midtone - 1.0) * x) / ((2.0 * midtone - 1.0) * x - midtone);
                x = (1.0 - k) * t + k * x;
            }
        }
    }
}

/// The result of the method for an image: black point at the share given, background between
/// 0 (exclusive) and the ceiling over the whole image, the midtone by bisection.
Image reference_stretch(const Image& input, double target, std::size_t steps, bool brightest,
                        double share = 0.0005, double ceiling = 0.05) {
    const std::vector<double> all = sorted_finite(input.samples());
    const auto rank =
        std::min(static_cast<std::size_t>(std::floor(share * static_cast<double>(all.size()))),
                 all.size() - 1);
    const double black = std::max(0.0, all[rank]);
    std::vector<double> background;
    for (std::size_t c = 0; c < input.channels(); ++c) {
        std::vector<double> samples;
        for (const float sample : input.plane(c)) {
            if (sample > 0.0F && static_cast<double>(sample) <= ceiling) {
                samples.push_back(sample);
            }
        }
        if (!samples.empty()) {
            background.push_back(spread(median_of(samples), black));
        }
    }
    const auto mean_after = [&](double midtone) {
        std::vector<double> pixel = background;
        reference_steps(pixel, midtone, steps, brightest);
        return std::accumulate(pixel.begin(), pixel.end(), 0.0) / static_cast<double>(pixel.size());
    };
    double low = 0.0;
    double high = 0.5;
    for (int i = 0; i < 200; ++i) {
        const double middle = (low + high) / 2.0;
        (mean_after(middle) > target ? low : high) = middle;
    }
    const double midtone = (low + high) / 2.0;

    Image output = input;
    const std::size_t plane = input.plane_size();
    for (std::size_t i = 0; i < plane; ++i) {
        std::vector<double> pixel;
        bool any = false;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            const float sample = input.samples()[c * plane + i];
            pixel.push_back(std::isnan(sample) ? std::nan("") : spread(sample, black));
            any = any || !std::isnan(sample);
        }
        if (any) {
            reference_steps(pixel, midtone, steps, brightest);
        }
        for (std::size_t c = 0; c < input.channels(); ++c) {
            if (!std::isnan(pixel[c])) {
                output.samples()[c * plane + i] = static_cast<float>(pixel[c]);
            }
        }
    }
    return output;
}

/// The largest difference of two images of the same size, NaN required in the same places.
double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const float x = a.samples()[i];
        const float y = b.samples()[i];
        REQUIRE(std::isnan(x) == std::isnan(y));
        if (!std::isnan(x)) {
            largest = std::max(largest, std::abs(static_cast<double>(x) - y));
        }
    }
    return largest;
}

/// The median of the result at the places where the input is background (above 0 and at or
/// below the ceiling), per channel.
std::vector<double> background_medians(const Image& input, const Image& result,
                                       double ceiling = 0.05) {
    std::vector<double> medians;
    for (std::size_t c = 0; c < input.channels(); ++c) {
        std::vector<double> values;
        for (std::size_t i = 0; i < input.plane_size(); ++i) {
            const float sample = input.plane(c)[i];
            if (sample > 0.0F && static_cast<double>(sample) <= ceiling) {
                values.push_back(result.plane(c)[i]);
            }
        }
        medians.push_back(median_of(values));
    }
    return medians;
}

double mean_of(const std::vector<double>& values) {
    return std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
}

/// The full width at half maximum of a star along its row, above the sky level of the result
/// (the median of the image's first rows), with linear interpolation at the half level.
double row_fwhm(const Image& image, std::size_t channel, std::size_t centre_x, std::size_t y) {
    std::vector<double> sky;
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            sky.push_back(image.at(x, row, channel));
        }
    }
    const double base = median_of(sky);
    const double peak = image.at(centre_x, y, channel) - base;
    const double half = peak / 2.0;
    double width = 0.0;
    for (const bool right : {false, true}) {
        // The last place at or above the half level and the value there, walking outwards.
        std::size_t x = centre_x;
        double previous = peak;
        for (;;) {
            const std::size_t next = right ? x + 1 : x - 1;
            const double value = image.at(next, y, channel) - base;
            if (value < half) {
                const double reach =
                    right ? static_cast<double>(x - centre_x) : static_cast<double>(centre_x - x);
                width += reach + (previous - half) / (previous - value);
                break;
            }
            previous = value;
            x = next;
        }
    }
    return width;
}

/// A midtone stretch to the same black point and background level as masked_stretch takes with
/// the defaults: one curve for the whole image.
Image single_stretch(const Image& input, double target) {
    const std::vector<double> all = sorted_finite(input.samples());
    const double black = std::max(
        0.0, all[static_cast<std::size_t>(std::floor(0.0005 * static_cast<double>(all.size())))]);
    std::vector<double> samples;
    for (const float sample : input.plane(0)) {
        if (sample > 0.0F && sample <= 0.05F) {
            samples.push_back(sample);
        }
    }
    const double x = spread(median_of(samples), black);
    const double midtone = starbench::detail::midtone_for(x, target);
    Image output = input;
    for (float& sample : output.samples()) {
        const double v = spread(sample, black);
        sample = static_cast<float>(((midtone - 1.0) * v) / ((2.0 * midtone - 1.0) * v - midtone));
    }
    return output;
}

} // namespace

TEST_CASE("masked_stretch declares its parameters", "[masked_stretch]") {
    const auto& declaration = masked_stretch().declaration();
    CHECK(declaration.label == "Masked Stretch");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.keeps_linearity);
    // The black point and the background are measured on the whole image.
    CHECK_FALSE(declaration.pointwise);
    CHECK(declaration.repeatable);
    CHECK_FALSE(declaration.makes_selection);
    CHECK_FALSE(declaration.uses_catalogue);
    CHECK(declaration.external_tool.empty());
    REQUIRE(declaration.gpu.has_value());
    CHECK(declaration.gpu->tolerance == 0.0);

    const ParameterSet defaults = masked_stretch().default_parameters();
    CHECK(defaults.real("background_target") == 0.125);
    CHECK(defaults.integer("steps") == 100);
    CHECK(defaults.real("clipped_to_black") == 0.05);
    CHECK(defaults.choice("protect_by") == "mean");
    CHECK(defaults.choice("background_area") == "whole");
    CHECK(defaults.real("background_floor") == 0.0);
    CHECK(defaults.real("background_ceiling") == 0.05);

    ParameterSet set = defaults;
    CHECK_THROWS_AS(set.set("steps", std::int64_t{0}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("steps", std::int64_t{1001}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("background_target", 1.0), starbench::ParameterError);
    set.set("background_floor", 0.05);
    REQUIRE(masked_stretch().check(set));
    CHECK_THAT(*masked_stretch().check(set), ContainsSubstring("must be below Ceiling"));
}

TEST_CASE("masked_stretch gives the result of the method written out once more",
          "[masked_stretch]") {
    const StarField mono = star_field({0.05, 0.4, 0.9});
    const StarField colour = star_field({0.05, 0.4, 0.9}, {1.0, 0.7, 0.4});
    for (const Image* image : {&mono.image, &colour.image}) {
        for (const bool brightest : {false, true}) {
            for (const std::size_t steps : {1U, 3U, 100U}) {
                for (const double target : {0.08, 0.3}) {
                    CAPTURE(image->channels(), brightest, steps, target);
                    const Image result =
                        stretched(*image, parameters(target, static_cast<std::int64_t>(steps),
                                                     brightest ? "brightest" : "mean"));
                    const Image expected = reference_stretch(*image, target, steps, brightest);
                    CHECK(largest_difference(result, expected) < 1e-6);
                }
            }
        }
    }
}

TEST_CASE("masked_stretch brings the background median to the target", "[masked_stretch]") {
    const StarField field = star_field({0.01, 0.1, 0.5, 0.95});
    for (const double target : {0.05, 0.125, 0.25, 0.5}) {
        for (const std::int64_t steps : {2, 10, 100, 1000}) {
            CAPTURE(target, steps);
            const Image result = stretched(field.image, parameters(target, steps));
            // The chain is monotonic, so the median goes where the median of the input goes;
            // what is left is the rounding to float and the mean of the two middle samples.
            CHECK_THAT(background_medians(field.image, result)[0], WithinAbs(target, 1e-4));
        }
    }
    // A colour image: the mean of the channel medians reaches the target. The channels are not
    // stretched each by its own curve, so their medians follow the pixel at the background
    // level only nearly; measured within 1e-5.
    const StarField colour = star_field({0.01, 0.1, 0.5, 0.95}, {1.0, 0.7, 0.4});
    for (const char* protect_by : {"mean", "brightest"}) {
        CAPTURE(protect_by);
        const Image result = stretched(colour.image, parameters(0.125, 100, protect_by));
        CHECK_THAT(mean_of(background_medians(colour.image, result)), WithinAbs(0.125, 1e-3));
    }
}

TEST_CASE("masked_stretch keeps the order of the values of a mono image", "[masked_stretch]") {
    // The values from 0 to 1 in steps of 1 / 4096, and a row of dark noisy sky.
    Image ramp(4097, 2, 1);
    std::mt19937 generator(7);
    std::normal_distribution<float> sky(0.002F, 0.0004F);
    for (std::size_t x = 0; x < ramp.width(); ++x) {
        ramp.at(x, 0) = static_cast<float>(static_cast<double>(x) / 4096.0);
        ramp.at(x, 1) = std::max(0.0F, sky(generator));
    }
    const auto increasing = [&](const Image& result) {
        std::vector<std::pair<float, float>> pairs;
        for (std::size_t i = 0; i < ramp.sample_count(); ++i) {
            pairs.emplace_back(ramp.samples()[i], result.samples()[i]);
        }
        std::sort(pairs.begin(), pairs.end());
        for (std::size_t i = 1; i < pairs.size(); ++i) {
            if (pairs[i].second < pairs[i - 1].second) {
                return false;
            }
        }
        return true;
    };
    for (const double target : {0.05, 0.125, 0.5}) {
        for (const std::int64_t steps : {3, 10, 100, 1000}) {
            CAPTURE(target, steps);
            CHECK(increasing(stretched(ramp, parameters(target, steps))));
        }
    }
    // A single strong step makes the curve fall over part of the range (from about 0.07 to 0.5
    // with a midtone of 0.005), so that brighter parts of a star end darker than fainter ones:
    // the rings that too few steps leave.
    CHECK_FALSE(increasing(stretched(ramp, parameters(0.25, 1))));
    // What decides is the midtone, not the number of steps: below about 0.047 the curve falls
    // somewhere. A high target takes it there with three steps and more. The midtones, found by a
    // bisection outside the program for a sky of 0.002: 0.033 and 0.081 for 3 and 4 steps to 0.75,
    // 0.0007 and 0.089 for 6 and 10 steps to 0.9.
    struct HighTarget {
        double target;
        std::int64_t steps;
        bool rises;
    };
    for (const HighTarget& high : {HighTarget{0.75, 3, false}, HighTarget{0.75, 4, true},
                                   HighTarget{0.9, 6, false}, HighTarget{0.9, 10, true}}) {
        CAPTURE(high.target, high.steps);
        const Image result = stretched(ramp, parameters(high.target, high.steps));
        CHECK(increasing(result) == high.rises);
        CHECK(largest_difference(result, reference_stretch(ramp, high.target,
                                                           static_cast<std::size_t>(high.steps),
                                                           false)) < 1e-6);
    }
}

TEST_CASE("masked_stretch keeps bright stars below white and narrower than one stretch",
          "[masked_stretch]") {
    const std::vector<double> peaks{0.3, 0.6, 0.9};
    const StarField field = star_field(peaks);
    const Image masked = stretched(field.image, parameters());
    const Image single = single_stretch(field.image, 0.125);
    CHECK_THAT(background_medians(field.image, single)[0], WithinAbs(0.125, 1e-4));
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        CAPTURE(peaks[i]);
        const std::size_t x = field.star_x[i];
        const std::size_t y = field.star_y;
        const double masked_fwhm = row_fwhm(masked, 0, x, y);
        const double single_fwhm = row_fwhm(single, 0, x, y);
        CAPTURE(masked.at(x, y), single.at(x, y), masked_fwhm, single_fwhm);
        // Measured: peaks 0.765, 0.836, 0.931 against 0.979, 0.994, 0.999; widths 7.5, 8.1,
        // 8.0 pixels against 7.8, 8.6, 8.9 (3.5 in the linear image).
        CHECK(masked.at(x, y) < 0.95F);
        CHECK(masked.at(x, y) < single.at(x, y));
        CHECK(masked_fwhm < single_fwhm - 0.2);
    }
}

TEST_CASE("masked_stretch converges as the steps grow", "[masked_stretch]") {
    const StarField field = star_field({0.01, 0.03, 0.1, 0.3, 0.6, 0.9, 0.98});
    std::vector<Image> results;
    const std::vector<std::int64_t> counts{10, 20, 50, 100, 200, 500, 1000};
    for (const std::int64_t steps : counts) {
        results.push_back(stretched(field.image, parameters(0.125, steps)));
    }
    // Measured largest differences between successive counts: 0.0105, 0.0067, 0.0023, 0.0012,
    // 0.0007, 0.00024; between 100 and 1000 steps 0.0021.
    for (std::size_t i = 1; i + 1 < results.size(); ++i) {
        CAPTURE(counts[i]);
        CHECK(largest_difference(results[i], results[i + 1]) <
              largest_difference(results[i - 1], results[i]));
    }
    CHECK(largest_difference(results[3], results[6]) < 0.005);
    CHECK(largest_difference(results[5], results[6]) < 0.0005);
}

TEST_CASE("masked_stretch protects by the mean of the channels or the brightest one",
          "[masked_stretch]") {
    const StarField field = star_field({0.2, 0.9}, {1.0, 0.7, 0.4});
    const Image mean = stretched(field.image, parameters(0.125, 100, "mean"));
    const Image brightest = stretched(field.image, parameters(0.125, 100, "brightest"));
    for (std::size_t i = 0; i < field.star_x.size(); ++i) {
        const std::size_t x = field.star_x[i];
        const std::size_t y = field.star_y;
        CAPTURE(i);
        for (const Image* result : {&mean, &brightest}) {
            // Every channel goes through the same steps: the order of the channels stays.
            CHECK(result->at(x, y, 0) > result->at(x, y, 1));
            CHECK(result->at(x, y, 1) > result->at(x, y, 2));
        }
        // The brightest channel protects a coloured star more than the mean does, and keeps its
        // colour more saturated.
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(brightest.at(x, y, c) < mean.at(x, y, c));
        }
        CHECK(brightest.at(x, y, 2) / brightest.at(x, y, 0) < mean.at(x, y, 2) / mean.at(x, y, 0));
    }
    // A mono image has one channel: both give the same.
    const StarField mono = star_field({0.2, 0.9});
    CHECK(identical(stretched(mono.image, parameters(0.125, 100, "mean")),
                    stretched(mono.image, parameters(0.125, 100, "brightest"))));
}

TEST_CASE("masked_stretch measures the background in a rectangle", "[masked_stretch]") {
    // Dark sky in the left third, faint nebulosity that still counts as background in the rest.
    StarField field = star_field({0.0, 0.0, 0.0, 0.0});
    Image& image = field.image;
    const std::size_t third = image.width() / 3;
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = third; x < image.width(); ++x) {
            image.at(x, y) += 0.02F;
        }
    }
    const auto left_median = [&](const Image& result) {
        std::vector<double> values;
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < third; ++x) {
                values.push_back(result.at(x, y));
            }
        }
        return median_of(values);
    };
    ParameterSet set = parameters(0.1);
    const Image whole = stretched(image, set);
    set.set_from_text("background_area", "rectangle");
    set.set("area_left", std::int64_t{4});
    set.set("area_top", std::int64_t{2});
    set.set("area_width", static_cast<std::int64_t>(third - 8));
    set.set("area_height", std::int64_t{0}); // to the bottom edge
    const Image dark = stretched(image, set);
    // The whole image's median lies in the nebulosity; the rectangle of dark sky reaches the
    // target itself.
    CHECK(left_median(whole) < 0.05);
    CHECK_THAT(left_median(dark), WithinAbs(0.1, 2e-3));

    // A rectangle beyond the image is refused before anything is computed.
    set.set("area_width", static_cast<std::int64_t>(image.width()));
    const auto problem = masked_stretch().check_for(
        set, {.width = image.width(), .height = image.height(), .channels = 1});
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("beyond its right edge"));
    Image untouched = image;
    CHECK_THROWS_WITH(masked_stretch().apply(untouched, set), *problem);
    CHECK(identical(untouched, image));
    set.set("area_width", std::int64_t{0});
    set.set("area_left", static_cast<std::int64_t>(image.width()));
    CHECK_THAT(*masked_stretch().check_for(
                   set, {.width = image.width(), .height = image.height(), .channels = 1}),
               ContainsSubstring("must be below its width"));
}

TEST_CASE("masked_stretch handles special values", "[masked_stretch]") {
    const StarField field = star_field({0.5}, {1.0, 0.8, 0.6});
    Image image = field.image;
    const float nan = std::bit_cast<float>(0xFFC00001U);
    image.at(1, 1, 0) = nan; // one channel without a value
    image.at(2, 1, 0) = nan;
    image.at(2, 1, 1) = nan;
    image.at(2, 1, 2) = nan; // a pixel without any value
    image.at(3, 1, 0) = std::numeric_limits<float>::infinity();
    image.at(4, 1, 1) = -std::numeric_limits<float>::infinity();
    image.at(5, 1, 2) = 7.0F;
    image.at(6, 1, 0) = -3.0F;
    const Image result = stretched(image, parameters());
    // NaN keeps its bits.
    CHECK(std::bit_cast<std::uint32_t>(result.at(1, 1, 0)) == 0xFFC00001U);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(std::bit_cast<std::uint32_t>(result.at(2, 1, c)) == 0xFFC00001U);
    }
    // Infinities and values beyond 0..1 are clipped as by the other stretches: white stays
    // white and black stays black through every step.
    CHECK(result.at(3, 1, 0) == 1.0F);
    CHECK(result.at(4, 1, 1) == 0.0F);
    CHECK(result.at(5, 1, 2) == 1.0F);
    CHECK(result.at(6, 1, 0) == 0.0F);
    // The pixel with one channel without a value is protected by the other two, as the method
    // written out once more says.
    const Image expected = reference_stretch(image, 0.125, 100, false);
    CHECK(largest_difference(result, expected) < 1e-6);
    CHECK(result.at(1, 1, 1) > 0.0F);
}

TEST_CASE("masked_stretch refuses images it cannot stretch and leaves bright ones",
          "[masked_stretch]") {
    const auto refusal = [](const Image& input, const ParameterSet& set) {
        Image image = input;
        std::string message;
        try {
            masked_stretch().apply(image, set);
        } catch (const ProcessError& error) {
            message = error.what();
            CHECK(identical(image, input));
        }
        return message;
    };
    Image nan_image(8, 8, 1);
    std::fill(nan_image.samples().begin(), nan_image.samples().end(), std::nanf(""));
    CHECK_THAT(refusal(nan_image, parameters()), ContainsSubstring("no pixel value"));

    // Nothing above the floor.
    Image black(8, 8, 1);
    CHECK_THAT(refusal(black, parameters()), ContainsSubstring("no background to measure"));

    // Nothing between the limits, but brighter samples: the sky is brighter than 0.05, as after
    // a stretch, and the image is left as it is, as when applying the process a second time.
    const StarField bright = star_field({0.5}, {1.0}, 0.2, 0.01);
    CHECK(refusal(bright.image, parameters()).empty());
    {
        std::vector<std::string> messages;
        ExecutionContext context;
        context.messages = [&](std::string_view message) { messages.emplace_back(message); };
        CHECK(identical(stretched(bright.image, parameters(), context), bright.image));
        REQUIRE(messages.size() == 1);
        CHECK_THAT(messages[0], ContainsSubstring("looks stretched already"));
    }

    // A sky of 0.075 above Ceiling 0.05: the limits would catch only the faint end of its noise,
    // and the background would end far above the target. It is refused, naming both.
    {
        const StarField above = star_field({0.5, 0.3}, {1.0}, 0.075, 0.01);
        const std::string message = refusal(above.image, parameters());
        CHECK_THAT(message, ContainsSubstring("the sky lies above Ceiling (0.05)") &&
                                ContainsSubstring("have a median of 0.07") &&
                                ContainsSubstring("Raise Ceiling above the sky (0.16 would do)"));
        // In a colour image the message names the channel.
        const StarField colour = star_field({0.5}, {0.5, 1.0, 0.5}, 0.075, 0.01);
        CHECK_THAT(refusal(colour.image, parameters()), ContainsSubstring("in the green channel"));
        // Raised above the sky, Ceiling measures it.
        ParameterSet raised = parameters();
        raised.set("background_ceiling", 0.15);
        CHECK(refusal(above.image, raised).empty());
        // With so little noise that no sample lies at or below Ceiling, the sky below the target
        // is refused all the same, not taken for an image stretched before.
        const StarField pedestal = star_field({0.5, 0.3}, {1.0}, 0.075, 0.002);
        CHECK_THAT(refusal(pedestal.image, parameters()),
                   ContainsSubstring("the sky lies above Ceiling (0.05)") &&
                       ContainsSubstring("have a median of 0.07") &&
                       ContainsSubstring("none of them lies at or below Ceiling") &&
                       ContainsSubstring("Raise Ceiling above the sky (0.16 would do)"));
        CHECK(refusal(pedestal.image, raised).empty());
        // A channel whose sky lies wholly above Ceiling beside channels with a background
        // between the limits is refused too, rather than stretched without a background.
        const StarField one_high = star_field({0.5}, {0.4, 0.4, 1.0}, 0.075, 0.002);
        CHECK_THAT(refusal(one_high.image, parameters()),
                   ContainsSubstring("the sky lies above Ceiling (0.05) in the blue channel") &&
                       ContainsSubstring("none of them lies at or below Ceiling"));
        // A sky just below Ceiling, half its noise above it, and a sky of its own below Ceiling
        // beside a brighter nebula that fills most of the frame still stretch.
        const StarField near = star_field({0.5}, {1.0}, 0.045, 0.01);
        CHECK(refusal(near.image, parameters()).empty());
        StarField nebula = star_field({0.5}, {1.0}, 0.01, 0.002);
        for (std::size_t y = 0; y < nebula.image.height(); ++y) {
            for (std::size_t x = nebula.image.width() / 4; x < nebula.image.width(); ++x) {
                nebula.image.at(x, y) += 0.1F;
            }
        }
        CHECK(refusal(nebula.image, parameters()).empty());
    }

    // A constant sky is its own black point.
    Image flat(16, 16, 1);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.01F);
    CHECK_THAT(refusal(flat, parameters()), ContainsSubstring("at or below the black point"));

    // A background of 0.3 above black borders cannot reach 0.9 in one step, which spares it by
    // 0.3: one step reaches at most 1 - x + x^2 = 0.79 from x = 0.3.
    Image high(32, 32, 1);
    std::mt19937 generator(3);
    std::uniform_real_distribution<float> sky(0.29F, 0.31F);
    for (std::size_t y = 0; y < 32; ++y) {
        for (std::size_t x = 0; x < 32; ++x) {
            high.at(x, y) = x < 4 ? 0.0F : sky(generator);
        }
    }
    ParameterSet set = parameters(0.9, 1);
    set.set("background_ceiling", 1.0);
    CHECK_THAT(refusal(high, set), ContainsSubstring("Raise Steps"));
    set.set("steps", std::int64_t{100});
    CHECK(refusal(high, set).empty());

    // A background above the target leaves the image as it is, and says so.
    set.set("background_target", 0.2);
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    CHECK(identical(stretched(high, set, context), high));
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], ContainsSubstring("left as it is"));

    // That is something a user should not miss: with a receiver for such sentences it goes
    // there, and what a stretch measured goes to the messages.
    messages.clear();
    std::vector<std::string> cautions;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    CHECK(identical(stretched(high, set, context), high));
    CHECK(messages.empty());
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("left as it is"));
    cautions.clear();
    (void)stretched(star_field({0.5}).image, parameters(), context);
    CHECK(cautions.empty());
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], ContainsSubstring("midtone"));
}

TEST_CASE("masked_stretch reports the black point, the background and the midtone",
          "[masked_stretch]") {
    const StarField field = star_field({0.5});
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    (void)stretched(field.image, parameters(), context);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], ContainsSubstring("black point 0.00"));
    CHECK_THAT(messages[0], ContainsSubstring("background 0.002"));
    CHECK_THAT(messages[0], ContainsSubstring("midtone 0.4"));
    CHECK_THAT(messages[0], ContainsSubstring("100 steps"));
}

TEST_CASE("masked_stretch does not depend on the number of threads", "[masked_stretch]") {
    const StarField field = star_field({0.1, 0.9, 0.4}, {1.0, 0.8, 0.5});
    ParameterSet set = parameters(0.2, 300, "brightest");
    set.set_from_text("background_area", "rectangle");
    set.set("area_width", std::int64_t{40});
    ExecutionContext one;
    one.thread_limit = 1;
    const Image reference = stretched(field.image, set, one);
    for (const unsigned threads : {2U, 5U, std::max(2U, std::thread::hardware_concurrency())}) {
        ExecutionContext context;
        context.thread_limit = threads;
        CHECK(identical(stretched(field.image, set, context), reference));
    }
}

TEST_CASE("masked_stretch: the midtone of the steps and the rank of the black point",
          "[masked_stretch]") {
    using starbench::detail::StretchProtection;
    // One step on a mono pixel: x' = t (1 - x) + x^2 with t the transfer of x, so the transfer
    // must take x to (target - x^2) / (1 - x), whose midtone has the closed form of midtone_for.
    for (const double x : {0.001, 0.02, 0.2}) {
        for (const double target : {0.25, 0.5}) {
            CAPTURE(x, target);
            const std::vector<double> background{x};
            const std::optional<double> midtone =
                starbench::detail::step_midtone_for(background, target, 1, StretchProtection::mean);
            REQUIRE(midtone);
            const double transferred = (target - x * x) / (1.0 - x);
            CHECK_THAT(*midtone, WithinAbs(starbench::detail::midtone_for(x, transferred), 1e-12));
        }
    }
    // One step cannot take 0.3 to 0.9 (at most 0.79).
    CHECK_FALSE(starbench::detail::step_midtone_for(std::vector<double>{0.3}, 0.9, 1,
                                                    StretchProtection::mean));
    CHECK(starbench::detail::black_point_rank(0.0, 10) == 0);
    CHECK(starbench::detail::black_point_rank(0.0005, 10000) == 5);
    CHECK(starbench::detail::black_point_rank(1.0, 10) == 9);
}

TEST_CASE("masked_stretch stops when cancelled", "[masked_stretch]") {
    const StarField field = star_field({0.5, 0.2, 0.1, 0.05, 0.3, 0.6, 0.9, 0.02});
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.thread_limit = 1;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.5) {
            cancel = true;
        }
    };
    Image image = field.image;
    CHECK_THROWS_AS(masked_stretch().apply(image, parameters(0.125, 1000), context),
                    starbench::ProcessCancelled);
    CHECK(identical(image, field.image));
}

namespace {

/// An image whose samples are difficult for the steps: NaN with payloads and both signs, both
/// infinities, both zeros, subnormal floats, the largest float, values at and next to 0, 1 and the
/// black point, values far outside 0 to 1, random bits and random values in 0..1, with pixels whose
/// channels are all NaN and pixels without NaN.
Image difficult_image(std::size_t width, std::size_t height, std::size_t channels, float black,
                      unsigned seed) {
    constexpr float infinity = std::numeric_limits<float>::infinity();
    const std::vector<float> special{std::bit_cast<float>(0x7FC00001U),
                                     std::bit_cast<float>(0xFFC12345U),
                                     std::bit_cast<float>(0x7F800001U),
                                     infinity,
                                     -infinity,
                                     0.0F,
                                     -0.0F,
                                     std::numeric_limits<float>::denorm_min(),
                                     -std::numeric_limits<float>::denorm_min(),
                                     std::numeric_limits<float>::max(),
                                     1.0F,
                                     std::nextafter(1.0F, 0.0F),
                                     std::nextafter(1.0F, 2.0F),
                                     black,
                                     std::nextafter(black, 0.0F),
                                     std::nextafter(black, 1.0F),
                                     -3.0F,
                                     7.0F,
                                     1e-30F};
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image image(width, height, channels);
    for (float& sample : image.samples()) {
        const std::uint32_t kind = generator() % 4;
        sample = kind == 0   ? special[generator() % special.size()]
                 : kind == 1 ? std::bit_cast<float>(static_cast<std::uint32_t>(generator()))
                             : unit(generator) * unit(generator);
    }
    for (std::size_t x = 0; x < width; x += 3) {
        for (std::size_t c = 0; c < channels; ++c) {
            image.at(x, 0, c) = std::bit_cast<float>(0x7FC00000U | static_cast<std::uint32_t>(c));
            image.at(x, height - 1, c) = unit(generator);
        }
    }
    return image;
}

/// The pixels begin to end of input through the steps along a path, the others as they are, and
/// the doubles of those pixels after the last step (0 for the others).
struct Steps {
    Image image;
    std::vector<double> values;
};

Steps steps_along(const Image& input, const starbench::detail::MaskedChain& chain,
                  starbench::detail::MaskedStepsPath path, std::size_t begin, std::size_t end) {
    Steps steps{.image = input, .values = std::vector<double>(input.sample_count(), 0.0)};
    starbench::detail::masked_steps_pixels(chain, input, steps.image, begin, end, path,
                                           steps.values);
    return steps;
}

/// Whether the doubles have the same bits, any NaN for NaN.
bool same_values(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](double x, double y) {
               return std::isnan(x)
                          ? std::isnan(y)
                          : std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
           });
}

/// Sets the path of the process's steps for as long as it lives.
class StepsPath {
  public:
    explicit StepsPath(starbench::detail::MaskedStepsPath path) {
        starbench::detail::use_masked_steps_path(path);
    }
    StepsPath(const StepsPath&) = delete;
    StepsPath& operator=(const StepsPath&) = delete;
    ~StepsPath() { starbench::detail::use_masked_steps_path(std::nullopt); }
};

} // namespace

TEST_CASE("masked_stretch gives the same bits along every path of the processor",
          "[masked_stretch]") {
    using starbench::detail::MaskedChain;
    using starbench::detail::MaskedStepsPath;
    using starbench::detail::StretchProtection;
    const std::vector<MaskedStepsPath> paths = starbench::detail::masked_steps_paths();
    REQUIRE(paths.front() == MaskedStepsPath::scalar);
    CHECK(starbench::detail::masked_steps_path() == paths.back());
    // Every path against the scalar one on difficult samples, with widths that leave every
    // remainder of a group of pixels, over the whole image and over a part that starts and ends
    // inside it; more than four channels take the scalar path on every path.
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}, std::size_t{5}}) {
        for (const std::size_t width : {std::size_t{1}, std::size_t{7}, std::size_t{37}}) {
            const float black = 0.004F;
            const Image image = difficult_image(width, 13, channels, black,
                                                70 + static_cast<unsigned>(channels + width));
            const std::size_t pixels = image.plane_size();
            for (const auto protection : {StretchProtection::mean, StretchProtection::brightest}) {
                for (const double midtone : {0.3, 0.4999, 1e-6}) {
                    for (const std::size_t steps :
                         {std::size_t{1}, std::size_t{3}, std::size_t{40}}) {
                        const MaskedChain chain = MaskedChain::make(static_cast<double>(black),
                                                                    midtone, steps, protection);
                        const Steps whole =
                            steps_along(image, chain, MaskedStepsPath::scalar, 0, pixels);
                        const Steps part =
                            steps_along(image, chain, MaskedStepsPath::scalar, 3, pixels - 2);
                        for (const MaskedStepsPath path : paths) {
                            CAPTURE(channels, width, protection == StretchProtection::mean, midtone,
                                    steps, starbench::detail::masked_steps_path_name(path));
                            // The doubles before the rounding as well: a difference in their
                            // last bit seldom shows in a float.
                            const Steps got_whole = steps_along(image, chain, path, 0, pixels);
                            CHECK(identical(got_whole.image, whole.image));
                            CHECK(same_values(got_whole.values, whole.values));
                            const Steps got_part = steps_along(image, chain, path, 3, pixels - 2);
                            CHECK(identical(got_part.image, part.image));
                            CHECK(same_values(got_part.values, part.values));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("masked_stretch gives the scalar steps' bits along every path at any number of threads",
          "[masked_stretch]") {
    using starbench::detail::MaskedStepsPath;
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        std::vector<double> factors{1.0, 0.8, 0.5, 0.9};
        factors.resize(channels);
        StarField field = star_field({0.1, 0.9, 0.4, 1.0, 0.02, 0.6, 0.3}, factors);
        starbench::test::add_special_values(field.image, 21);
        for (const char* protect_by : {"mean", "brightest"}) {
            const ParameterSet set = parameters(0.2, 30, protect_by);
            ExecutionContext one;
            one.thread_limit = 1;
            Image expected;
            {
                const StepsPath scalar(MaskedStepsPath::scalar);
                expected = stretched(field.image, set, one);
            }
            for (const MaskedStepsPath path : starbench::detail::masked_steps_paths()) {
                const StepsPath chosen(path);
                for (const unsigned threads : {1U, 3U, 0U}) {
                    CAPTURE(channels, protect_by, threads,
                            starbench::detail::masked_steps_path_name(path));
                    ExecutionContext context;
                    context.thread_limit = threads;
                    CHECK(identical(stretched(field.image, set, context), expected));
                }
            }
        }
    }
}

// --- One channel: each distinct value once -----------------------------------------------------

namespace {

/// A one-channel image of a sky with stars whose samples are k / levels (levels 255 or 65535, the
/// samples of 8- or 16-bit data), or, with levels 0, floats with nearly every pixel distinct;
/// with difficult, every 31st sample one of difficult_image.
Image quantised_sky(std::size_t width, std::size_t height, double levels, bool difficult,
                    unsigned seed) {
    Image image(width, height, 1);
    std::mt19937 generator(seed);
    std::normal_distribution<double> noise(0.02, 0.003);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (float& sample : image.samples()) {
        double value = noise(generator);
        if (unit(generator) < 0.02) {
            value += std::pow(unit(generator), 3.0);
        }
        value = std::clamp(value, 0.0, 1.0);
        sample = static_cast<float>(levels > 0.0 ? std::round(value * levels) / levels : value);
    }
    if (difficult) {
        const Image special = difficult_image(width, height, 1, 0.004F, seed + 1);
        for (std::size_t i = 0; i < image.sample_count(); i += 31) {
            image.samples()[i] = special.samples()[i];
        }
    }
    return image;
}

} // namespace

TEST_CASE("masked_stretch computes each distinct value of a one-channel image once, bit for bit",
          "[masked_stretch]") {
    using starbench::detail::MaskedChain;
    using starbench::detail::MaskedStepsPath;
    using starbench::detail::MaskedTableChoice;
    using starbench::detail::StretchProtection;
    for (const double levels : {255.0, 65535.0}) {
        for (const bool difficult : {false, true}) {
            const Image image = quantised_sky(400, 150, levels, difficult, 3);
            for (const double midtone : {0.3, 0.4999, 1e-6}) {
                for (const std::size_t steps : {std::size_t{100}, std::size_t{250}}) {
                    const MaskedChain chain =
                        MaskedChain::make(0.004, midtone, steps, StretchProtection::mean);
                    const Steps expected =
                        steps_along(image, chain, MaskedStepsPath::scalar, 0, image.plane_size());
                    for (const MaskedStepsPath path : starbench::detail::masked_steps_paths()) {
                        for (const unsigned threads : {1U, 3U, 0U}) {
                            CAPTURE(levels, difficult, midtone, steps, threads,
                                    starbench::detail::masked_steps_path_name(path));
                            ExecutionContext context;
                            context.thread_limit = threads;
                            Image got = Image::uninitialized(image.width(), image.height(), 1);
                            REQUIRE(starbench::detail::masked_steps_by_value(chain, image, got,
                                                                             path, context));
                            CHECK(starbench::detail::last_masked_table_choice() ==
                                  MaskedTableChoice::taken);
                            CHECK(identical(got, expected.image));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("masked_stretch computes the pixels one by one where a table does not pay",
          "[masked_stretch]") {
    using starbench::detail::MaskedChain;
    using starbench::detail::MaskedTableChoice;
    using starbench::detail::StretchProtection;
    const MaskedChain chain = MaskedChain::make(0.004, 0.45, 100, StretchProtection::mean);
    const auto path = starbench::detail::masked_steps_path();
    // Distinct samples: even on the scalar path, no repeated values can pay for a table.
    Image floats(400, 200, 1);
    for (std::size_t i = 0; i < floats.plane_size(); ++i) {
        floats.samples()[i] = static_cast<float>(i) / static_cast<float>(floats.plane_size());
    }
    Image result(400, 200, 1);
    const Image before = result;
    for (const auto steps_path : starbench::detail::masked_steps_paths()) {
        CAPTURE(starbench::detail::masked_steps_path_name(steps_path));
        CHECK_FALSE(
            starbench::detail::masked_steps_by_value(chain, floats, result, steps_path, {}));
        CHECK(starbench::detail::last_masked_table_choice() == MaskedTableChoice::sample_refused);
        CHECK(identical(result, before));
    }
    // Few distinct values in the sample, more than the table holds in the image: the pixels of
    // the patterns that did not fit are computed one by one, with the same bits.
    Image mixed = quantised_sky(400, 200, 255.0, true, 9);
    const std::size_t pixels = mixed.plane_size();
    std::vector<bool> sampled(pixels, false);
    for (std::size_t i = 0; i < starbench::detail::masked_table_sample; ++i) {
        sampled[i * pixels / starbench::detail::masked_table_sample] = true;
    }
    for (std::size_t i = 0; i < pixels; ++i) {
        if (!sampled[i] && i % 5 != 0) {
            mixed.samples()[i] = 0.1F + static_cast<float>(i) * 1e-6F;
        }
    }
    for (const auto steps_path : starbench::detail::masked_steps_paths()) {
        for (const unsigned threads : {1U, 3U, 0U}) {
            CAPTURE(threads, starbench::detail::masked_steps_path_name(steps_path));
            ExecutionContext context;
            context.thread_limit = threads;
            Image got = Image::uninitialized(400, 200, 1);
            REQUIRE(
                starbench::detail::masked_steps_by_value(chain, mixed, got, steps_path, context));
            CHECK(starbench::detail::last_masked_table_choice() ==
                  MaskedTableChoice::taken_with_rest);
            CHECK(identical(got, steps_along(mixed, chain,
                                             starbench::detail::MaskedStepsPath::scalar, 0, pixels)
                                     .image));
        }
    }
    // More than one channel, and images too small to matter, are not tried.
    const Image colour(64, 64, 3);
    Image colour_result(64, 64, 3);
    CHECK_FALSE(starbench::detail::masked_steps_by_value(chain, colour, colour_result, path, {}));
    CHECK(starbench::detail::last_masked_table_choice() == MaskedTableChoice::not_tried);
    const Image small = quantised_sky(31, 17, 255.0, false, 2);
    Image small_result(31, 17, 1);
    CHECK_FALSE(starbench::detail::masked_steps_by_value(chain, small, small_result, path, {}));
    CHECK(starbench::detail::last_masked_table_choice() == MaskedTableChoice::not_tried);
}

TEST_CASE("masked_stretch gives a one-channel image of few values the scalar steps' bits",
          "[masked_stretch]") {
    using starbench::detail::MaskedStepsPath;
    using starbench::detail::MaskedTableChoice;
    for (const double levels : {255.0, 65535.0, 0.0}) {
        Image image = quantised_sky(257, 129, levels, false, 12);
        starbench::test::add_special_values(image, 4);
        const ParameterSet set = parameters(0.2, 60);
        ExecutionContext one;
        one.thread_limit = 1;
        Image expected;
        {
            const StepsPath scalar(MaskedStepsPath::scalar);
            expected = stretched(image, set, one);
        }
        for (const unsigned threads : {1U, 3U, 0U}) {
            CAPTURE(levels, threads);
            ExecutionContext context;
            context.thread_limit = threads;
            std::vector<double> fractions;
            context.progress = [&fractions](double fraction) { fractions.push_back(fraction); };
            CHECK(identical(stretched(image, set, context), expected));
            // The process took the table exactly for the quantised samples, and its progress
            // never went back.
            CHECK((starbench::detail::last_masked_table_choice() == MaskedTableChoice::taken) ==
                  (levels > 0.0));
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            REQUIRE_FALSE(fractions.empty());
            CHECK(fractions.back() == 1.0);
        }
    }
}
