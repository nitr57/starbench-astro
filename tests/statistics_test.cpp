// SPDX-License-Identifier: GPL-3.0-or-later

// Image statistics. Reference values come from sorting a copy of the samples and from sums in
// long double precision.

#include "statistics_range.h"
#include "test_support.h"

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
#include <random>
#include <thread>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using starbench::ChannelStatistics;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::image_statistics;

namespace {

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

/// A one-row mono image with the given samples.
Image row(const std::vector<float>& samples) {
    Image image(samples.size(), 1, 1);
    std::copy(samples.begin(), samples.end(), image.samples().begin());
    return image;
}

ChannelStatistics mono_statistics(const std::vector<float>& samples,
                                  const ExecutionContext& context = {}) {
    const auto statistics = image_statistics(row(samples), context);
    REQUIRE(statistics.size() == 1);
    return statistics.front();
}

/// Median by definition: sort, take the middle value or the mean of the two middle values.
double reference_median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) * 0.5;
}

/// Reference statistics of the finite samples, computed the simple way.
ChannelStatistics reference(const std::vector<float>& samples) {
    ChannelStatistics expected;
    std::vector<double> finite;
    for (const float sample : samples) {
        if (std::isfinite(sample)) {
            finite.push_back(static_cast<double>(sample));
        } else {
            ++expected.non_finite_count;
        }
    }
    expected.finite_count = finite.size();
    if (finite.empty()) {
        return expected;
    }
    expected.minimum = *std::min_element(finite.begin(), finite.end());
    expected.maximum = *std::max_element(finite.begin(), finite.end());
    long double sum = 0.0L;
    for (const double value : finite) {
        sum += value;
    }
    const long double mean = sum / static_cast<long double>(finite.size());
    long double squares = 0.0L;
    for (const double value : finite) {
        squares += (value - mean) * (value - mean);
    }
    expected.mean = static_cast<double>(mean);
    expected.standard_deviation =
        static_cast<double>(std::sqrt(squares / static_cast<long double>(finite.size())));
    expected.median = reference_median(finite);
    std::vector<double> deviations;
    for (const double value : finite) {
        deviations.push_back(std::abs(value - expected.median));
    }
    expected.mad = reference_median(deviations);
    return expected;
}

void check_against_reference(const std::vector<float>& samples, unsigned threads = 0) {
    ExecutionContext context;
    context.thread_limit = threads;
    const ChannelStatistics actual = mono_statistics(samples, context);
    const ChannelStatistics expected = reference(samples);
    CHECK(actual.finite_count == expected.finite_count);
    CHECK(actual.non_finite_count == expected.non_finite_count);
    // Order statistics are exact.
    CHECK(actual.minimum == expected.minimum);
    CHECK(actual.maximum == expected.maximum);
    CHECK(actual.median == expected.median);
    CHECK(actual.mad == expected.mad);
    // Sums in double precision.
    CHECK_THAT(actual.mean, WithinRel(expected.mean, 1e-12));
    CHECK_THAT(actual.standard_deviation, WithinRel(expected.standard_deviation, 1e-9));
}

/// Bitwise equality of two statistics, so that NaN equals NaN.
bool same(const ChannelStatistics& a, const ChannelStatistics& b) {
    const auto bits_equal = [](double x, double y) {
        return std::memcmp(&x, &y, sizeof(double)) == 0;
    };
    return a.finite_count == b.finite_count && a.non_finite_count == b.non_finite_count &&
           bits_equal(a.minimum, b.minimum) && bits_equal(a.maximum, b.maximum) &&
           bits_equal(a.mean, b.mean) && bits_equal(a.standard_deviation, b.standard_deviation) &&
           bits_equal(a.median, b.median) && bits_equal(a.mad, b.mad);
}

/// More samples than the selection collects directly, so that its histogram passes run.
constexpr std::size_t large = 600001;

} // namespace

TEST_CASE("statistics of a few hand-checked values", "[statistics]") {
    // Sorted: 1 2 3 4 100. Median 3; deviations 2 1 0 1 97, sorted 0 1 1 2 97: MAD 1.
    const ChannelStatistics odd = mono_statistics({4.0F, 100.0F, 1.0F, 3.0F, 2.0F});
    CHECK(odd.finite_count == 5);
    CHECK(odd.non_finite_count == 0);
    CHECK(odd.minimum == 1.0);
    CHECK(odd.maximum == 100.0);
    CHECK(odd.mean == 22.0);
    // Squared deviations from 22: 441 400 361 324 6084, sum 7610.
    CHECK_THAT(odd.standard_deviation, WithinRel(std::sqrt(7610.0 / 5.0), 1e-15));
    CHECK(odd.median == 3.0);
    CHECK(odd.mad == 1.0);

    // Even count: the mean of the two middle values. Sorted 1 2 4 10: median 3; deviations
    // 2 1 1 7, sorted 1 1 2 7: MAD 1.5.
    const ChannelStatistics even = mono_statistics({10.0F, 1.0F, 4.0F, 2.0F});
    CHECK(even.median == 3.0);
    CHECK(even.mad == 1.5);
    CHECK(even.mean == 4.25);

    const ChannelStatistics single = mono_statistics({0.125F});
    CHECK(single.median == 0.125);
    CHECK(single.mad == 0.0);
    CHECK(single.standard_deviation == 0.0);
    CHECK(single.minimum == 0.125);
    CHECK(single.maximum == 0.125);
}

TEST_CASE("statistics ignore NaN and infinite samples", "[statistics]") {
    const ChannelStatistics statistics =
        mono_statistics({not_a_number, 2.0F, infinite, 1.0F, -infinite, 3.0F, not_a_number});
    CHECK(statistics.finite_count == 3);
    CHECK(statistics.non_finite_count == 4);
    CHECK(statistics.minimum == 1.0);
    CHECK(statistics.maximum == 3.0);
    CHECK(statistics.mean == 2.0);
    CHECK(statistics.median == 2.0);
    CHECK(statistics.mad == 1.0);
}

TEST_CASE("a channel without finite samples gives NaN and no exception", "[statistics]") {
    for (const auto& samples : {std::vector<float>{not_a_number},
                                std::vector<float>{infinite, -infinite, not_a_number}}) {
        ChannelStatistics statistics;
        REQUIRE_NOTHROW(statistics = mono_statistics(samples));
        CHECK(statistics.finite_count == 0);
        CHECK(statistics.non_finite_count == samples.size());
        CHECK(std::isnan(statistics.minimum));
        CHECK(std::isnan(statistics.maximum));
        CHECK(std::isnan(statistics.mean));
        CHECK(std::isnan(statistics.standard_deviation));
        CHECK(std::isnan(statistics.median));
        CHECK(std::isnan(statistics.mad));
    }

    // A large channel of NaN next to a normal one.
    Image image(1000, 700, 2);
    std::fill(image.plane(0).begin(), image.plane(0).end(), not_a_number);
    std::fill(image.plane(1).begin(), image.plane(1).end(), 0.5F);
    const auto statistics = image_statistics(image);
    REQUIRE(statistics.size() == 2);
    CHECK(statistics[0].finite_count == 0);
    CHECK(statistics[0].non_finite_count == 700000);
    CHECK(std::isnan(statistics[0].median));
    CHECK(statistics[1].median == 0.5);
    CHECK(statistics[1].mad == 0.0);
    CHECK(statistics[1].standard_deviation == 0.0);
}

TEST_CASE("an empty image has no channel statistics", "[statistics]") {
    CHECK(image_statistics(Image()).empty());
}

TEST_CASE("statistics match the sorted reference on many kinds of data", "[statistics]") {
    std::mt19937 generator(3);
    SECTION("small sets of every size from 1 to 40, with ties and negative values") {
        std::uniform_int_distribution<int> level(-5, 5);
        for (std::size_t n = 1; n <= 40; ++n) {
            CAPTURE(n);
            std::vector<float> samples;
            for (std::size_t i = 0; i < n; ++i) {
                samples.push_back(static_cast<float>(level(generator)) * 0.25F);
            }
            check_against_reference(samples);
        }
    }
    SECTION("a sky background with stars, odd and even counts, several thread counts") {
        std::normal_distribution<float> sky(0.002F, 0.0003F);
        std::uniform_real_distribution<float> star(0.01F, 1.0F);
        std::uniform_int_distribution<int> percent(0, 99);
        for (const std::size_t n : {large, large + 1}) {
            std::vector<float> samples;
            for (std::size_t i = 0; i < n; ++i) {
                const int p = percent(generator);
                samples.push_back(p == 0 ? not_a_number : p < 3 ? star(generator) : sky(generator));
            }
            for (const unsigned threads : {1U, 5U, 0U}) {
                CAPTURE(n, threads);
                check_against_reference(samples, threads);
            }
        }
    }
    SECTION("uniform values over a wide range, including negative ones and -0") {
        std::uniform_real_distribution<float> uniform(-1.0F, 1.0F);
        for (const std::size_t n : {large, large + 1}) {
            CAPTURE(n);
            std::vector<float> samples;
            for (std::size_t i = 0; i < n; ++i) {
                samples.push_back(uniform(generator));
            }
            samples[17] = -0.0F;
            samples[18] = 0.0F;
            check_against_reference(samples);
        }
    }
    SECTION("16-bit data: many equal values") {
        std::normal_distribution<float> counts(1200.0F, 30.0F);
        std::vector<float> samples;
        for (std::size_t i = 0; i < large + 1; ++i) {
            samples.push_back(std::round(counts(generator)) / 65535.0F);
        }
        check_against_reference(samples);
    }
}

TEST_CASE("the median of an even count can lie between two separate groups", "[statistics]") {
    // The two middle values lie in different bins of the first histogram pass, so the upper one
    // is found outside the bin of the lower one: once with a bin small enough to be collected,
    // once with a bin of equal values too large for that.
    std::mt19937 generator(5);
    std::uniform_real_distribution<float> near_low(0.1F, 0.1001F);
    std::uniform_real_distribution<float> near_high(0.9F, 0.9001F);
    std::vector<float> spread;
    std::vector<float> equal;
    for (std::size_t i = 0; i < 200000; ++i) {
        spread.push_back(near_low(generator));
        spread.push_back(near_high(generator));
    }
    for (std::size_t i = 0; i < 300000; ++i) {
        equal.push_back(0.25F);
        equal.push_back(0.75F);
    }
    check_against_reference(spread);
    check_against_reference(equal);
    const ChannelStatistics statistics = mono_statistics(equal);
    CHECK(statistics.median == 0.5);
    CHECK(statistics.mad == 0.25);
    CHECK(statistics.mean == 0.5);
    CHECK(statistics.standard_deviation == 0.25);
}

TEST_CASE("a constant channel has MAD and standard deviation 0", "[statistics]") {
    for (const std::size_t n : {std::size_t{7}, large, large + 1}) {
        CAPTURE(n);
        const ChannelStatistics statistics = mono_statistics(std::vector<float>(n, 0.1F));
        CHECK(statistics.median == static_cast<double>(0.1F));
        CHECK(statistics.mean == static_cast<double>(0.1F));
        CHECK(statistics.mad == 0.0);
        CHECK(statistics.standard_deviation == 0.0);
    }
}

TEST_CASE("mean and standard deviation keep their accuracy on a large channel", "[statistics]") {
    // 16.7 million samples alternating between two values whose sum in float would lose
    // several digits: mean (a + b) / 2, standard deviation |a - b| / 2.
    const float a = 0.001F;
    const float b = 0.0013F;
    Image image(4096, 4096, 1);
    auto samples = image.samples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = i % 2 == 0 ? a : b;
    }
    const auto statistics = image_statistics(image);
    const double mean = (static_cast<double>(a) + static_cast<double>(b)) / 2.0;
    const double deviation = (static_cast<double>(b) - static_cast<double>(a)) / 2.0;
    CHECK_THAT(statistics[0].mean, WithinRel(mean, 1e-13));
    CHECK_THAT(statistics[0].standard_deviation, WithinRel(deviation, 1e-9));
    CHECK(statistics[0].median == mean);
    CHECK_THAT(statistics[0].mad, WithinRel(deviation, 1e-15));
}

TEST_CASE("statistics of RGB channels are computed separately", "[statistics]") {
    Image image(3, 1, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t x = 0; x < 3; ++x) {
            image.at(x, 0, c) = static_cast<float>(c * 10 + x);
        }
    }
    const auto statistics = image_statistics(image);
    REQUIRE(statistics.size() == 3);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(statistics[c].median == static_cast<double>(c * 10 + 1));
        CHECK(statistics[c].minimum == static_cast<double>(c * 10));
        CHECK(statistics[c].mad == 1.0);
    }
}

TEST_CASE("statistics do not depend on the number of threads", "[statistics]") {
    const Image image = starbench::test::varied_image(1201, 707, 3, 9);
    ExecutionContext one;
    one.thread_limit = 1;
    const auto single = image_statistics(image, one);
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const unsigned threads : {2U, 3U, 7U, cores, 0U}) {
        CAPTURE(threads);
        ExecutionContext context;
        context.thread_limit = threads;
        const auto multi = image_statistics(image, context);
        REQUIRE(multi.size() == single.size());
        for (std::size_t c = 0; c < single.size(); ++c) {
            CAPTURE(c);
            CHECK(same(multi[c], single[c]));
        }
    }
}

TEST_CASE("statistics report rising progress up to 1 on the calling thread", "[statistics]") {
    const unsigned threads = GENERATE(1U, 4U);
    CAPTURE(threads);
    std::vector<double> fractions;
    bool other_thread = false;
    const auto caller = std::this_thread::get_id();
    ExecutionContext context;
    context.thread_limit = threads;
    context.progress = [&](double fraction) {
        fractions.push_back(fraction);
        other_thread = other_thread || std::this_thread::get_id() != caller;
    };
    (void)image_statistics(starbench::test::varied_image(1001, 801, 3, 2), context);
    CHECK_FALSE(other_thread);
    REQUIRE(fractions.size() > 3);
    CHECK(fractions.back() == 1.0);
    bool rising = true;
    for (std::size_t i = 0; i < fractions.size(); ++i) {
        rising = rising && fractions[i] >= 0.0 && fractions[i] <= 1.0 &&
                 (i == 0 || fractions[i] >= fractions[i - 1]);
    }
    CHECK(rising);
}

TEST_CASE("statistics stop when cancelled", "[statistics]") {
    const Image image = starbench::test::varied_image(1001, 801, 3, 2);
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS((void)image_statistics(image, context), starbench::ProcessCancelled);

    // Cancelled at the first progress report, in the middle of the work.
    cancel = false;
    context.progress = [&](double fraction) {
        if (fraction > 0.0) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS((void)image_statistics(image, context), starbench::ProcessCancelled);
}

TEST_CASE("the MAD scale factor is 1 / q(3/4) of the standard normal distribution",
          "[statistics]") {
    // q(3/4) = 0.6744897501960817 (the upper quartile of the standard normal distribution).
    CHECK_THAT(starbench::mad_to_standard_deviation, WithinRel(1.0 / 0.6744897501960817, 1e-5));
}

TEST_CASE("the median and the count of a range are those of the sorted samples in it",
          "[statistics]") {
    std::mt19937 generator(11);
    std::uniform_real_distribution<float> unit(-0.5F, 1.5F);
    std::vector<float> samples(10001);
    for (float& sample : samples) {
        sample = unit(generator);
    }
    samples[3] = not_a_number;
    samples[4] = infinite;
    samples[5] = -infinite;
    for (const auto& [lower, upper] : {std::pair{0.0, 1.0}, std::pair{0.25, 0.2500001},
                                       std::pair{-1.0, 2.0}, std::pair{2.0, 3.0}}) {
        CAPTURE(lower, upper);
        std::vector<float> inside;
        for (const float sample : samples) {
            if (static_cast<double>(sample) >= lower && static_cast<double>(sample) <= upper) {
                inside.push_back(sample);
            }
        }
        std::sort(inside.begin(), inside.end());
        for (const unsigned threads : {1U, 5U}) {
            ExecutionContext context;
            context.thread_limit = threads;
            CHECK(starbench::detail::range_count(samples, lower, upper, context) == inside.size());
            const auto median = starbench::detail::range_median(samples, lower, upper, context);
            const auto full = starbench::detail::range_statistics(samples, lower, upper, context);
            CHECK(median.count == inside.size());
            CHECK(full.count == inside.size());
            CHECK(std::isnan(median.mad));
            if (inside.empty()) {
                CHECK(std::isnan(median.median));
                continue;
            }
            const std::size_t middle = (inside.size() - 1) / 2;
            const double expected = inside.size() % 2 == 1
                                        ? static_cast<double>(inside[middle])
                                        : (static_cast<double>(inside[middle]) +
                                           static_cast<double>(inside[middle + 1])) *
                                              0.5;
            CHECK(median.median == expected);
            CHECK(full.median == expected);
        }
    }
    CHECK(starbench::detail::range_count(samples, 1.0, 0.0, {}) == 0);
    CHECK(starbench::detail::range_count(samples, 0.0, std::numeric_limits<double>::infinity(),
                                         {}) == 0);
}
