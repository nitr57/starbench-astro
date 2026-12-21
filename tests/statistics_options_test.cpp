// SPDX-License-Identifier: GPL-3.0-or-later

// Image statistics with options: the statistics chosen, a region, a mask, a range of values, the
// positions of the extremes and how many samples equal them, the average deviation, the biweight
// midvariance, the noise and the luminance. Reference values come from a straightforward
// implementation: the samples that count collected in row-major order, sorted copies for the order
// statistics, sums in long double.

#include "test_support.h"

#include <starbench/channels.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ChannelStatistics;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::image_statistics;
using starbench::PixelIndex;
using starbench::PixelRectangle;
using starbench::StatisticsOptions;
using starbench::StatisticsRange;
using starbench::StatisticsSet;

namespace {

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

/// Every statistic but the noise.
StatisticsSet all_but_noise() {
    StatisticsSet set;
    set.average_deviation = true;
    set.biweight_midvariance = true;
    set.extreme_positions = true;
    return set;
}

/// A mono image of the given size with the samples in row-major order.
Image plane_image(std::size_t width, std::size_t height, const std::vector<float>& samples) {
    Image image(width, height, 1);
    REQUIRE(samples.size() == width * height);
    std::copy(samples.begin(), samples.end(), image.samples().begin());
    return image;
}

double reference_median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) * 0.5;
}

/// The statistics of a channel computed the plain way, all of them but the noise.
ChannelStatistics reference(const Image& image, std::size_t channel,
                            const StatisticsOptions& options) {
    const PixelRectangle area =
        options.region.value_or(PixelRectangle{0, 0, image.width(), image.height()});
    ChannelStatistics expected;
    std::vector<double> values;
    for (std::size_t y = area.y; y < area.y + area.height; ++y) {
        for (std::size_t x = area.x; x < area.x + area.width; ++x) {
            const std::size_t index = y * image.width() + x;
            if (!options.mask.empty()) {
                const float weight = options.mask[index];
                if (!(options.mask_inverted ? weight < 1.0F : weight > 0.0F)) {
                    continue;
                }
            }
            const float sample = image.at(x, y, channel);
            if (!std::isfinite(sample)) {
                ++expected.non_finite_count;
                continue;
            }
            ++expected.finite_count;
            const double value = sample;
            if (options.range && !(value > options.range->low && value < options.range->high)) {
                ++expected.out_of_range_count;
                continue;
            }
            values.push_back(value);
            if (!expected.minimum_position || value < expected.minimum) {
                expected.minimum = value;
                expected.minimum_position = PixelIndex{x, y};
            }
            if (!expected.maximum_position || value > expected.maximum) {
                expected.maximum = value;
                expected.maximum_position = PixelIndex{x, y};
            }
        }
    }
    expected.count = values.size();
    if (values.empty()) {
        return expected;
    }
    for (const double value : values) {
        expected.minimum_count += value == expected.minimum ? 1U : 0U;
        expected.maximum_count += value == expected.maximum ? 1U : 0U;
    }
    const auto n = static_cast<long double>(values.size());
    long double sum = 0.0L;
    for (const double value : values) {
        sum += value;
    }
    const long double mean = sum / n;
    long double squares = 0.0L;
    for (const double value : values) {
        squares += (value - mean) * (value - mean);
    }
    expected.mean = static_cast<double>(mean);
    expected.variance = static_cast<double>(squares / n);
    expected.standard_deviation = std::sqrt(expected.variance);
    expected.median = reference_median(values);
    std::vector<double> deviations;
    long double absolute = 0.0L;
    for (const double value : values) {
        deviations.push_back(std::abs(value - expected.median));
        absolute += std::abs(value - expected.median);
    }
    expected.mad = reference_median(deviations);
    expected.average_deviation = static_cast<double>(absolute / n);
    if (expected.mad > 0.0) {
        long double numerator = 0.0L;
        long double denominator = 0.0L;
        for (const double value : values) {
            const long double u = (value - expected.median) / (9.0L * expected.mad);
            if (std::abs(u) < 1.0L) {
                const long double v = 1.0L - u * u;
                numerator += (value - expected.median) * (value - expected.median) * v * v * v * v;
                denominator += v * (1.0L - 5.0L * u * u);
            }
        }
        expected.biweight_midvariance =
            static_cast<double>(n * numerator / (denominator * denominator));
    } else {
        expected.biweight_midvariance = 0.0;
    }
    return expected;
}

void check(const ChannelStatistics& actual, const ChannelStatistics& expected) {
    CHECK(actual.finite_count == expected.finite_count);
    CHECK(actual.non_finite_count == expected.non_finite_count);
    CHECK(actual.out_of_range_count == expected.out_of_range_count);
    CHECK(actual.count == expected.count);
    CHECK(actual.minimum_count == expected.minimum_count);
    CHECK(actual.maximum_count == expected.maximum_count);
    CHECK(actual.minimum_position == expected.minimum_position);
    CHECK(actual.maximum_position == expected.maximum_position);
    if (expected.count == 0) {
        CHECK(std::isnan(actual.minimum));
        CHECK(std::isnan(actual.mean));
        CHECK(std::isnan(actual.median));
        CHECK(std::isnan(actual.biweight_midvariance));
        return;
    }
    // Order statistics are exact.
    CHECK(actual.minimum == expected.minimum);
    CHECK(actual.maximum == expected.maximum);
    CHECK(actual.median == expected.median);
    CHECK(actual.mad == expected.mad);
    // Sums in double precision.
    CHECK_THAT(actual.mean, WithinRel(expected.mean, 1e-12) || WithinAbs(expected.mean, 1e-15));
    CHECK_THAT(actual.variance, WithinRel(expected.variance, 1e-9) || WithinAbs(0.0, 1e-30));
    CHECK_THAT(actual.standard_deviation,
               WithinRel(expected.standard_deviation, 1e-9) || WithinAbs(0.0, 1e-15));
    CHECK_THAT(actual.average_deviation, WithinRel(expected.average_deviation, 1e-12) ||
                                             WithinAbs(expected.average_deviation, 1e-15));
    CHECK_THAT(actual.biweight_midvariance, WithinRel(expected.biweight_midvariance, 1e-9) ||
                                                WithinAbs(expected.biweight_midvariance, 1e-30));
}

/// Bitwise equality of two doubles, so that NaN equals NaN.
bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool identical(const ChannelStatistics& a, const ChannelStatistics& b) {
    return a.finite_count == b.finite_count && a.non_finite_count == b.non_finite_count &&
           a.out_of_range_count == b.out_of_range_count && a.count == b.count &&
           a.minimum_count == b.minimum_count && a.maximum_count == b.maximum_count &&
           same_bits(a.minimum, b.minimum) && same_bits(a.maximum, b.maximum) &&
           same_bits(a.mean, b.mean) && same_bits(a.standard_deviation, b.standard_deviation) &&
           same_bits(a.variance, b.variance) && same_bits(a.median, b.median) &&
           same_bits(a.mad, b.mad) && same_bits(a.average_deviation, b.average_deviation) &&
           same_bits(a.biweight_midvariance, b.biweight_midvariance) &&
           same_bits(a.noise, b.noise) && a.minimum_position == b.minimum_position &&
           a.maximum_position == b.maximum_position;
}

/// A plane with noise around a level, some stars, ties and the special values.
Image test_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.0F, 0.01F);
    std::uniform_int_distribution<int> kind(0, 99);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const int k = kind(random);
                float sample = 0.1F + 0.02F * static_cast<float>(c) + noise(random);
                if (k < 3) {
                    sample = not_a_number;
                } else if (k < 4) {
                    sample = k % 2 == 0 ? infinite : -infinite;
                } else if (k < 8) {
                    sample = 0.0F; // ties at the low end of the range
                } else if (k < 10) {
                    sample = 1.0F; // ties at the high end
                } else if (k < 12) {
                    sample = 0.5F + static_cast<float>(k);
                }
                image.at(x, y, c) = sample;
            }
        }
    }
    return image;
}

/// A mask of selection weights: 0 at the left, 1 at the right, soft between.
std::vector<float> test_mask(std::size_t width, std::size_t height) {
    std::vector<float> weights(width * height);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double t = (static_cast<double>(x) + 0.5 * static_cast<double>(y % 3)) /
                             static_cast<double>(width);
            weights[y * width + x] = static_cast<float>(std::clamp(2.0 * t - 0.5, 0.0, 1.0));
        }
    }
    return weights;
}

/// The rectangle of an image as an image of its own.
Image cropped(const Image& image, const PixelRectangle& area) {
    Image part(area.width, area.height, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < area.height; ++y) {
            for (std::size_t x = 0; x < area.width; ++x) {
                part.at(x, y, c) = image.at(area.x + x, area.y + y, c);
            }
        }
    }
    return part;
}

} // namespace

TEST_CASE("statistics with options match the plain reference", "[statistics][statistics_options]") {
    const auto [width, height] = GENERATE(
        std::pair<std::size_t, std::size_t>{1, 1}, std::pair<std::size_t, std::size_t>{2, 1},
        std::pair<std::size_t, std::size_t>{1, 3}, std::pair<std::size_t, std::size_t>{17, 13},
        std::pair<std::size_t, std::size_t>{301, 257});
    const Image image = test_image(width, height, 2, static_cast<unsigned>(width * height));
    const std::vector<float> mask = test_mask(width, height);
    const int variant = GENERATE(0, 1, 2, 3, 4, 5, 6, 7);
    StatisticsOptions options;
    options.compute = all_but_noise();
    if ((variant & 1) != 0) {
        options.range = StatisticsRange{0.0, 1.0};
    }
    if ((variant & 2) != 0) {
        options.region = PixelRectangle{width / 3, height / 4, width - width / 3 - width / 5,
                                        height - height / 4};
    }
    if ((variant & 4) != 0) {
        options.mask = mask;
        options.mask_inverted = variant == 4;
    }
    CAPTURE(width, height, variant);
    const auto statistics = image_statistics(image, options);
    REQUIRE(statistics.size() == 2);
    for (std::size_t c = 0; c < 2; ++c) {
        CAPTURE(c);
        check(statistics[c], reference(image, c, options));
    }
}

TEST_CASE("statistics with default options are those without options, bit for bit",
          "[statistics][statistics_options]") {
    Image image = starbench::test::varied_image(613, 211, 3, 4);
    starbench::test::add_special_values(image, 4);
    const auto plain = image_statistics(image);
    const auto with_options = image_statistics(image, StatisticsOptions{});
    REQUIRE(plain.size() == with_options.size());
    for (std::size_t c = 0; c < plain.size(); ++c) {
        CHECK(identical(plain[c], with_options[c]));
        CHECK(plain[c].count == plain[c].finite_count);
        CHECK(plain[c].out_of_range_count == 0);
        CHECK_THAT(plain[c].variance,
                   WithinRel(plain[c].standard_deviation * plain[c].standard_deviation, 1e-14));
        // What was not asked for is not computed.
        CHECK(std::isnan(plain[c].average_deviation));
        CHECK(std::isnan(plain[c].biweight_midvariance));
        CHECK(std::isnan(plain[c].noise));
        CHECK_FALSE(plain[c].minimum_position);
    }
    // Asking for more changes none of the values asked for before.
    StatisticsOptions more;
    more.compute = all_but_noise();
    const auto all = image_statistics(image, more);
    for (std::size_t c = 0; c < plain.size(); ++c) {
        CHECK(same_bits(all[c].median, plain[c].median));
        CHECK(same_bits(all[c].mad, plain[c].mad));
        CHECK(same_bits(all[c].mean, plain[c].mean));
        CHECK(same_bits(all[c].standard_deviation, plain[c].standard_deviation));
    }
}

TEST_CASE("statistics compute only what is asked for and needed",
          "[statistics][statistics_options]") {
    const Image image = test_image(40, 30, 1, 9);
    StatisticsOptions options;
    options.compute = StatisticsSet{false, false, false, false, false, false};
    const ChannelStatistics bare = image_statistics(image, options).front();
    CHECK(bare.count > 0);
    CHECK(std::isfinite(bare.mean));
    CHECK(std::isfinite(bare.variance));
    CHECK(std::isnan(bare.median));
    CHECK(std::isnan(bare.mad));
    // The biweight midvariance needs the median and the MAD, which are given too.
    options.compute.biweight_midvariance = true;
    const ChannelStatistics biweight = image_statistics(image, options).front();
    CHECK(std::isfinite(biweight.median));
    CHECK(std::isfinite(biweight.mad));
    CHECK(std::isnan(biweight.average_deviation));
    CHECK(biweight.biweight_midvariance > 0.0);
}

TEST_CASE("the positions of the extremes are the first in row-major order",
          "[statistics][statistics_options]") {
    // 5 x 4 with the minimum -1 three times and the maximum 7 twice.
    const std::vector<float> samples{
        0,  1,  2, 3, 7,  //
        0,  -1, 2, 3, 4,  //
        -1, 1,  7, 3, -1, //
        0,  1,  2, 3, 4,
    };
    const Image image = plane_image(5, 4, samples);
    StatisticsOptions options;
    options.compute.extreme_positions = true;
    ChannelStatistics statistics = image_statistics(image, options).front();
    CHECK(statistics.minimum == -1.0);
    CHECK(statistics.minimum_position == PixelIndex{1, 1});
    CHECK(statistics.maximum == 7.0);
    CHECK(statistics.maximum_position == PixelIndex{4, 0});
    // In a region the positions stay those of the image.
    options.region = PixelRectangle{0, 2, 5, 2};
    statistics = image_statistics(image, options).front();
    CHECK(statistics.minimum_position == PixelIndex{0, 2});
    CHECK(statistics.maximum_position == PixelIndex{2, 2});
    // A range that leaves out -1 and 7.
    options.region.reset();
    options.range = StatisticsRange{-1.0, 7.0};
    statistics = image_statistics(image, options).front();
    CHECK(statistics.out_of_range_count == 5);
    CHECK(statistics.minimum == 0.0);
    CHECK(statistics.minimum_position == PixelIndex{0, 0});
    CHECK(statistics.maximum == 4.0);
    CHECK(statistics.maximum_position == PixelIndex{4, 1});
    // Over many blocks of rows on many threads: a tie in a late block does not win.
    Image large(700, 400, 1);
    std::fill(large.samples().begin(), large.samples().end(), 0.5F);
    large.at(3, 350, 0) = 0.25F;
    large.at(600, 399, 0) = 0.25F;
    large.at(1, 101, 0) = 0.75F;
    large.at(0, 102, 0) = 0.75F;
    for (const unsigned threads : {1U, 3U, 0U}) {
        ExecutionContext context;
        context.thread_limit = threads;
        StatisticsOptions positions;
        positions.compute.extreme_positions = true;
        const ChannelStatistics found = image_statistics(large, positions, context).front();
        CHECK(found.minimum_position == PixelIndex{3, 350});
        CHECK(found.maximum_position == PixelIndex{1, 101});
    }
}

TEST_CASE("the samples at the extremes are counted among those that count",
          "[statistics][statistics_options]") {
    // 5 x 4 with the minimum -1 three times and the maximum 7 twice, NaN and infinities.
    const std::vector<float> samples{
        0,
        1,
        2,
        3,
        7, //
        0,
        -1,
        2,
        3,
        not_a_number, //
        -1,
        1,
        7,
        3,
        -1, //
        0,
        1,
        not_a_number,
        3,
        -infinite,
    };
    const Image image = plane_image(5, 4, samples);
    StatisticsOptions options;
    // Counted without the positions or any other statistic asked for.
    options.compute = StatisticsSet{false, false, false, false, false, false};
    ChannelStatistics statistics = image_statistics(image, options).front();
    CHECK(statistics.non_finite_count == 3);
    CHECK(statistics.minimum == -1.0);
    CHECK(statistics.minimum_count == 3);
    CHECK(statistics.maximum == 7.0);
    CHECK(statistics.maximum_count == 2);
    // A region: the rows 2 and 3 hold -1 twice and 7 once.
    options.region = PixelRectangle{0, 2, 5, 2};
    statistics = image_statistics(image, options).front();
    CHECK(statistics.minimum_count == 2);
    CHECK(statistics.maximum_count == 1);
    // A range that leaves out -1 and 7: 0 three times and 3 four times remain.
    options.region.reset();
    options.range = StatisticsRange{-1.0, 7.0};
    statistics = image_statistics(image, options).front();
    CHECK(statistics.minimum == 0.0);
    CHECK(statistics.minimum_count == 3);
    CHECK(statistics.maximum == 3.0);
    CHECK(statistics.maximum_count == 4);
    // A mask that chooses the two left columns: -1 twice, 1 three times.
    options.range.reset();
    std::vector<float> mask(20, 0.0F);
    for (std::size_t y = 0; y < 4; ++y) {
        mask[y * 5] = 1.0F;
        mask[y * 5 + 1] = 0.5F;
    }
    options.mask = mask;
    statistics = image_statistics(image, options).front();
    CHECK(statistics.minimum_count == 2);
    CHECK(statistics.maximum == 1.0);
    CHECK(statistics.maximum_count == 3);
    // -0 and +0 are one value.
    const Image zeros = plane_image(3, 1, {-0.0F, 0.0F, 0.5F});
    const ChannelStatistics signed_zeros = image_statistics(zeros).front();
    CHECK(signed_zeros.minimum == 0.0);
    CHECK(signed_zeros.minimum_count == 2);
    CHECK(signed_zeros.maximum_count == 1);
    // Over many blocks on any number of threads: ties in blocks before and after a new extreme,
    // and an extreme alone in the last block.
    Image large(700, 400, 1);
    std::fill(large.samples().begin(), large.samples().end(), 0.5F);
    for (const std::size_t y : {0U, 99U, 100U, 250U, 399U}) {
        large.at(5, y, 0) = 0.25F;
    }
    large.at(7, 399, 0) = 0.125F;
    large.at(1, 101, 0) = 0.75F;
    large.at(0, 102, 0) = 0.75F;
    large.at(699, 300, 0) = 0.75F;
    for (const unsigned threads : {1U, 2U, 3U, 0U}) {
        CAPTURE(threads);
        ExecutionContext context;
        context.thread_limit = threads;
        const ChannelStatistics found =
            image_statistics(large, StatisticsOptions{}, context).front();
        CHECK(found.minimum == 0.125);
        CHECK(found.minimum_count == 1);
        CHECK(found.maximum == 0.75);
        CHECK(found.maximum_count == 3);
        CHECK(found.count == 700U * 400U);
    }
    // Every sample equal, over many blocks.
    std::fill(large.samples().begin(), large.samples().end(), 0.5F);
    const ChannelStatistics flat = image_statistics(large).front();
    CHECK(flat.minimum_count == 700U * 400U);
    CHECK(flat.maximum_count == 700U * 400U);
}

TEST_CASE("a constant channel has every spread 0", "[statistics][statistics_options]") {
    Image image(37, 23, 1);
    std::fill(image.samples().begin(), image.samples().end(), 0.375F);
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    const ChannelStatistics statistics = image_statistics(image, options).front();
    CHECK(statistics.median == 0.375);
    CHECK(statistics.standard_deviation == 0.0);
    CHECK(statistics.variance == 0.0);
    CHECK(statistics.mad == 0.0);
    CHECK(statistics.average_deviation == 0.0);
    CHECK(statistics.biweight_midvariance == 0.0);
    CHECK(statistics.noise == 0.0);
    CHECK(statistics.minimum_position == PixelIndex{0, 0});
    CHECK(statistics.maximum_position == PixelIndex{0, 0});
    // Every sample is both extremes.
    CHECK(statistics.minimum_count == 37U * 23U);
    CHECK(statistics.maximum_count == 37U * 23U);
}

TEST_CASE("samples left out by every option give NaN and no positions",
          "[statistics][statistics_options]") {
    const Image image = plane_image(3, 2, {not_a_number, 0.0F, 1.0F, infinite, 0.0F, 1.0F});
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    options.range = StatisticsRange{0.0, 1.0};
    const ChannelStatistics statistics = image_statistics(image, options).front();
    CHECK(statistics.finite_count == 4);
    CHECK(statistics.non_finite_count == 2);
    CHECK(statistics.out_of_range_count == 4);
    CHECK(statistics.count == 0);
    for (const double value : {statistics.minimum, statistics.mean, statistics.variance,
                               statistics.median, statistics.mad, statistics.average_deviation,
                               statistics.biweight_midvariance, statistics.noise}) {
        CHECK(std::isnan(value));
    }
    CHECK_FALSE(statistics.minimum_position);
    CHECK_FALSE(statistics.maximum_position);
    CHECK(statistics.minimum_count == 0);
    CHECK(statistics.maximum_count == 0);
    // A mask that chooses no pixel.
    const std::vector<float> nothing(6, 0.0F);
    StatisticsOptions masked;
    masked.mask = nothing;
    const ChannelStatistics none = image_statistics(image, masked).front();
    CHECK(none.finite_count + none.non_finite_count == 0);
    CHECK(std::isnan(none.median));
    // Inverted, the same mask chooses every pixel.
    masked.mask_inverted = true;
    CHECK(image_statistics(image, masked).front().finite_count == 4);
}

TEST_CASE("the statistics of a region are those of the region cropped, bit for bit",
          "[statistics][statistics_options]") {
    const Image image = test_image(353, 211, 2, 21);
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    options.range = StatisticsRange{0.0, 1.0};
    for (const PixelRectangle area :
         {PixelRectangle{17, 9, 101, 77}, PixelRectangle{0, 50, 353, 61},
          PixelRectangle{352, 210, 1, 1}}) {
        CAPTURE(area.x, area.y, area.width, area.height);
        options.region = area;
        const auto in_place = image_statistics(image, options);
        StatisticsOptions whole = options;
        whole.region.reset();
        const auto part = image_statistics(cropped(image, area), whole);
        for (std::size_t c = 0; c < 2; ++c) {
            ChannelStatistics moved = part[c];
            // The positions of the crop, moved to the image.
            for (std::optional<PixelIndex>* position :
                 {&moved.minimum_position, &moved.maximum_position}) {
                if (*position) {
                    (*position)->x += area.x;
                    (*position)->y += area.y;
                }
            }
            CHECK(identical(in_place[c], moved));
        }
    }
}

TEST_CASE("statistics do not depend on the number of threads with options",
          "[statistics][statistics_options]") {
    const Image image = test_image(731, 403, 2, 5);
    const std::vector<float> mask = test_mask(731, 403);
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    options.range = StatisticsRange{0.0, 1.0};
    for (const bool masked : {false, true}) {
        options.mask = masked ? std::span<const float>(mask) : std::span<const float>();
        options.region =
            masked ? std::nullopt : std::optional<PixelRectangle>(PixelRectangle{5, 7, 700, 390});
        ExecutionContext one;
        one.thread_limit = 1;
        const auto single = image_statistics(image, options, one);
        for (const unsigned threads : {2U, 5U, 0U}) {
            ExecutionContext context;
            context.thread_limit = threads;
            const auto multi = image_statistics(image, options, context);
            for (std::size_t c = 0; c < single.size(); ++c) {
                CAPTURE(masked, threads, c);
                CHECK(identical(single[c], multi[c]));
            }
        }
    }
}

TEST_CASE("the noise estimate finds the noise of white noise and of a region",
          "[statistics][statistics_options]") {
    Image image(400, 300, 1);
    std::mt19937 random(11);
    std::normal_distribution<float> noise(0.0F, 0.01F);
    for (std::size_t y = 0; y < 300; ++y) {
        for (std::size_t x = 0; x < 400; ++x) {
            // The right half is four times as noisy.
            image.at(x, y, 0) = 0.2F + noise(random) * (x < 200 ? 1.0F : 4.0F);
        }
    }
    StatisticsOptions options;
    options.compute = StatisticsSet{false, false, false, false, false, true};
    options.region = PixelRectangle{0, 0, 200, 300};
    CHECK_THAT(image_statistics(image, options).front().noise, WithinRel(0.01, 0.03));
    options.region = PixelRectangle{200, 0, 200, 300};
    CHECK_THAT(image_statistics(image, options).front().noise, WithinRel(0.04, 0.03));
    // A mask that chooses the quiet half, and NaN in it, which takes no part.
    std::vector<float> mask(400 * 300, 0.0F);
    for (std::size_t y = 0; y < 300; ++y) {
        std::fill_n(mask.begin() + static_cast<std::ptrdiff_t>(y * 400), 200, 1.0F);
    }
    image.at(10, 10, 0) = not_a_number;
    options.region.reset();
    options.mask = mask;
    const ChannelStatistics quiet = image_statistics(image, options).front();
    CHECK(quiet.non_finite_count == 1);
    CHECK_THAT(quiet.noise, WithinRel(0.01, 0.03));
    // The noise of the robust scale of white noise agrees with it.
    options.compute = all_but_noise();
    const ChannelStatistics scales = image_statistics(image, options).front();
    CHECK_THAT(scales.mad * starbench::mad_to_standard_deviation, WithinRel(0.01, 0.03));
    CHECK_THAT(std::sqrt(scales.biweight_midvariance) / starbench::biweight_to_standard_deviation,
               WithinRel(0.01, 0.03));
    CHECK_THAT(scales.average_deviation * starbench::average_deviation_to_standard_deviation,
               WithinRel(0.01, 0.03));
}

TEST_CASE("the noise of tiny images", "[statistics][statistics_options]") {
    const auto [width, height] = GENERATE(
        std::pair<std::size_t, std::size_t>{1, 1}, std::pair<std::size_t, std::size_t>{2, 1},
        std::pair<std::size_t, std::size_t>{1, 5}, std::pair<std::size_t, std::size_t>{3, 3});
    const Image image = test_image(width, height, 1, 3);
    StatisticsOptions options;
    options.compute.noise = true;
    const ChannelStatistics statistics = image_statistics(image, options).front();
    CAPTURE(width, height);
    if (statistics.count > 0) {
        CHECK(std::isfinite(statistics.noise));
        CHECK(statistics.noise >= 0.0);
    } else {
        CHECK(std::isnan(statistics.noise));
    }
}

TEST_CASE("the statistics of the luminance are those of the extracted luminance",
          "[statistics][statistics_options]") {
    Image image = starbench::test::varied_image(97, 61, 3, 8);
    starbench::test::add_special_values(image, 8);
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    options.region = PixelRectangle{3, 4, 80, 50};
    const ChannelStatistics luminance = starbench::luminance_statistics(image, options);
    const Image extracted =
        starbench::extract_luminance(image, "luminance", starbench::LuminanceKind::luminance);
    CHECK(identical(luminance, image_statistics(extracted, options).front()));
    CHECK_THROWS_AS((void)starbench::luminance_statistics(Image(4, 4, 1)), starbench::ProcessError);
}

TEST_CASE("options that do not fit the image are refused", "[statistics][statistics_options]") {
    const Image image(10, 8, 1);
    const auto refused = [&](const StatisticsOptions& options) {
        CHECK_THROWS_AS((void)image_statistics(image, options), std::invalid_argument);
    };
    StatisticsOptions options;
    options.region = PixelRectangle{0, 0, 0, 8};
    refused(options);
    options.region = PixelRectangle{5, 0, 6, 8};
    refused(options);
    options.region = PixelRectangle{0, 8, 1, 1};
    refused(options);
    options.region = PixelRectangle{std::numeric_limits<std::size_t>::max(), 0, 2, 1};
    refused(options);
    options.region = PixelRectangle{9, 7, 1, 1};
    CHECK_NOTHROW((void)image_statistics(image, options));
    options.region.reset();
    options.range = StatisticsRange{1.0, 1.0};
    refused(options);
    options.range = StatisticsRange{0.0, std::numeric_limits<double>::infinity()};
    refused(options);
    options.range = StatisticsRange{std::nan(""), 1.0};
    refused(options);
    options.range.reset();
    const std::vector<float> small(79, 1.0F);
    options.mask = small;
    refused(options);
}

TEST_CASE("statistics with options report progress and stop when cancelled",
          "[statistics][statistics_options]") {
    const Image image = test_image(500, 300, 2, 2);
    const std::vector<float> mask = test_mask(500, 300);
    StatisticsOptions options;
    options.compute = all_but_noise();
    options.compute.noise = true;
    options.mask = mask;
    options.range = StatisticsRange{0.0, 1.0};
    std::vector<double> reports;
    ExecutionContext context;
    context.progress = [&](double fraction) { reports.push_back(fraction); };
    (void)image_statistics(image, options, context);
    REQUIRE_FALSE(reports.empty());
    CHECK(std::is_sorted(reports.begin(), reports.end()));
    CHECK(reports.back() == 1.0);

    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS((void)image_statistics(image, options, cancelled), starbench::ProcessCancelled);
}

TEST_CASE("the factors to a standard deviation are those of the normal distribution",
          "[statistics][statistics_options]") {
    CHECK_THAT(starbench::average_deviation_to_standard_deviation,
               WithinRel(std::sqrt(std::numbers::pi / 2.0), 1e-15));
}
