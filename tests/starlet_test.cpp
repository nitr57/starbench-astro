// SPDX-License-Identifier: GPL-3.0-or-later

// The multiscale decomposition (multiscale/starlet.h) and the plane filters under it
// (multiscale/plane_filters.h). Expected values are computed independently
// (multiscale_reference.h): the mirror rule by explicit reflection, convolutions directly in two
// dimensions in double precision, the impulse response against the analytic cubic B-spline, and the
// noise factors from the impulse response of the transform itself.

#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale_reference.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::detail::PlaneSize;
using starbench::test::reflect;

namespace {

/// The engine's plane size as the reference's.
starbench::test::Size ref(PlaneSize size) { return {size.width, size.height}; }

/// A plane of random samples.
std::vector<float> random_plane(PlaneSize size, unsigned seed, float low = 0.0F,
                                float high = 1.0F) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(low, high);
    std::vector<float> plane(size.count());
    for (float& sample : plane) {
        sample = distribution(generator);
    }
    return plane;
}

const std::vector<double>& b3 = starbench::test::b3_weights();

/// The smoothed planes c_1 .. c_layers of the transform, copied during the visits.
std::vector<std::vector<float>> smoothed_planes(const std::vector<float>& plane, PlaneSize size,
                                                std::size_t layers,
                                                const std::vector<std::uint8_t>& usable,
                                                const ExecutionContext& context = {}) {
    std::vector<std::vector<float>> result;
    starbench::detail::for_each_starlet_layer(
        plane, size, layers, usable, context, 0.5,
        [&](std::size_t layer, std::span<const float> /*finer*/, std::span<const float> coarser,
            const ExecutionContext& /*part*/) {
            CHECK(layer == result.size());
            result.emplace_back(coarser.begin(), coarser.end());
        });
    return result;
}

/// The cubic B-spline, (|x-2|^3 - 4|x-1|^3 + 6|x|^3 - 4|x+1|^3 + |x+2|^3) / 12, which Starck and
/// Murtagh (2006) give as the scaling function of the transform.
double b3_spline(double x) {
    const auto cube = [](double v) { return std::abs(v) * v * v; };
    return (std::abs(cube(x - 2.0)) - 4.0 * std::abs(cube(x - 1.0)) + 6.0 * std::abs(cube(x)) -
            4.0 * std::abs(cube(x + 1.0)) + std::abs(cube(x + 2.0))) /
           12.0;
}

} // namespace

TEST_CASE("the mirror rule reflects at the first and last sample", "[multiscale]") {
    using starbench::detail::mirror_index;
    CHECK(mirror_index(-1, 5) == 1);
    CHECK(mirror_index(-4, 5) == 4);
    CHECK(mirror_index(-5, 5) == 3);
    CHECK(mirror_index(5, 5) == 3);
    CHECK(mirror_index(8, 5) == 0);
    CHECK(mirror_index(9, 5) == 1);
    CHECK(mirror_index(-3, 2) == 1);
    CHECK(mirror_index(1000, 1) == 0);
    CHECK(mirror_index(-1000, 1) == 0);
    for (const std::size_t n : {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{7}}) {
        for (std::ptrdiff_t i = -50; i <= 50; ++i) {
            CAPTURE(n, i);
            CHECK(mirror_index(i, n) == reflect(i, n));
        }
    }
}

TEST_CASE("the smoothed planes match direct convolution, also at the borders and on tiny planes",
          "[multiscale]") {
    // Planes so small that the spacing of the later scales reaches across them several times.
    for (const PlaneSize size : {PlaneSize{1, 1}, PlaneSize{2, 1}, PlaneSize{1, 3}, PlaneSize{2, 2},
                                 PlaneSize{7, 5}, PlaneSize{40, 23}}) {
        CAPTURE(size.width, size.height);
        const std::vector<float> plane = random_plane(size, 3);
        const auto smoothed = smoothed_planes(plane, size, 4, {});
        std::vector<double> expected(plane.begin(), plane.end());
        for (std::size_t j = 0; j < 4; ++j) {
            CAPTURE(j);
            expected = starbench::test::direct_convolution(expected, ref(size), b3,
                                                           std::size_t{1} << j, {});
            double largest = 0.0;
            for (std::size_t i = 0; i < size.count(); ++i) {
                largest = std::max(largest, std::abs(smoothed[j][i] - expected[i]));
            }
            // Float storage of each pass on values within 0 .. 1.
            CHECK(largest < 4e-7);
        }
        if (size.count() == 1) {
            for (const auto& c : smoothed) {
                CHECK(c[0] == plane[0]);
            }
        }
    }
}

TEST_CASE("the impulse response of the smoothed planes is the sampled B3 spline", "[multiscale]") {
    // The two-scale relation of the B3 spline gives, for the cascade h_j of the transform,
    // h_j * s = 2^-j phi(x / 2^j) per axis, with s the samples of phi at the integers,
    // (1/6, 2/3, 1/6). The impulse response c_j, convolved with s along both axes, must be
    // 4^-j phi(x / 2^j) phi(y / 2^j).
    const PlaneSize size{129, 129};
    std::vector<float> plane(size.count(), 0.0F);
    const std::size_t centre = 64;
    plane[centre * size.width + centre] = 1.0F;
    const auto smoothed = smoothed_planes(plane, size, 4, {});
    const std::vector<double> samples{b3_spline(0.0), b3_spline(1.0)};
    CHECK_THAT(samples[0], WithinAbs(2.0 / 3.0, 1e-15));
    CHECK_THAT(samples[1], WithinAbs(1.0 / 6.0, 1e-15));
    CHECK_THAT(b3_spline(2.0), WithinAbs(0.0, 1e-15));
    for (std::size_t j = 1; j <= 4; ++j) {
        CAPTURE(j);
        const std::vector<double> response(smoothed[j - 1].begin(), smoothed[j - 1].end());
        const std::vector<double> convolved =
            starbench::test::direct_convolution(response, ref(size), samples, 1, {});
        const double scale = std::ldexp(1.0, static_cast<int>(j));
        double largest = 0.0;
        double peak = 0.0;
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const double u = (static_cast<double>(x) - static_cast<double>(centre)) / scale;
                const double v = (static_cast<double>(y) - static_cast<double>(centre)) / scale;
                const double expected = b3_spline(u) * b3_spline(v) / (scale * scale);
                peak = std::max(peak, expected);
                largest = std::max(largest, std::abs(convolved[y * size.width + x] - expected));
            }
        }
        // Float storage of the planes: a few units of 2^-24 of the peak.
        CHECK(largest <= 4e-7 * peak);
    }
}

TEST_CASE("the noise factors follow from the impulse response and agree with the published table",
          "[multiscale]") {
    // The noise of unit white noise in layer j is the root of the sum of the squares of the
    // layer's impulse response, which the decomposition of an impulse gives directly.
    const PlaneSize size{513, 513};
    std::vector<float> plane(size.count(), 0.0F);
    plane[256 * size.width + 256] = 1.0F;
    const auto layers = starbench::detail::starlet_decompose(plane, size, 7, {});
    // Starck and Murtagh (2006), chapter 2, to three decimals.
    const std::array<double, 7> published{0.889, 0.200, 0.086, 0.041, 0.020, 0.010, 0.005};
    for (std::size_t j = 0; j < 7; ++j) {
        CAPTURE(j);
        double squares = 0.0;
        for (const float w : layers.details[j]) {
            squares += static_cast<double>(w) * static_cast<double>(w);
        }
        const double measured = std::sqrt(squares);
        CHECK_THAT(starbench::detail::starlet_noise_factor(j), WithinRel(measured, 1e-6));
        CHECK_THAT(starbench::detail::starlet_noise_factor(j), WithinAbs(published[j], 0.002));
    }
    CHECK_THAT(starbench::detail::starlet_noise_factor(0), WithinAbs(0.8908, 0.0001));
    CHECK_THAT(starbench::detail::starlet_noise_factor(1), WithinAbs(0.2007, 0.0001));
}

TEST_CASE("the noise factor of several layers together follows from their impulse response",
          "[multiscale]") {
    const PlaneSize size{513, 513};
    std::vector<float> plane(size.count(), 0.0F);
    plane[256 * size.width + 256] = 1.0F;
    const auto layers = starbench::detail::starlet_decompose(plane, size, 7, {});
    for (const auto& [first, last] : std::vector<std::pair<std::size_t, std::size_t>>{
             {0, 1}, {1, 2}, {0, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 7}}) {
        CAPTURE(first, last);
        double squares = 0.0;
        double as_independent = 0.0;
        for (std::size_t i = 0; i < size.count(); ++i) {
            double sum = 0.0;
            for (std::size_t j = first; j < last; ++j) {
                sum += static_cast<double>(layers.details[j][i]);
            }
            squares += sum * sum;
        }
        for (std::size_t j = first; j < last; ++j) {
            as_independent += std::pow(starbench::detail::starlet_noise_factor(j), 2.0);
        }
        const double factor = starbench::detail::starlet_band_noise_factor(first, last);
        CHECK_THAT(factor, WithinRel(std::sqrt(squares), 1e-6));
        if (last == first + 1) {
            CHECK_THAT(factor, WithinRel(starbench::detail::starlet_noise_factor(first), 1e-12));
        } else {
            CHECK(factor > 1.05 * std::sqrt(as_independent));
        }
    }
    CHECK_THAT(starbench::detail::starlet_band_noise_factor(1, 3), WithinAbs(0.2548, 0.0001));
    CHECK_THAT(starbench::detail::starlet_band_noise_factor(1, 4), WithinAbs(0.2687, 0.0001));
    CHECK_THROWS_AS(starbench::detail::starlet_band_noise_factor(2, 2), std::invalid_argument);
    CHECK_THROWS_AS(starbench::detail::starlet_band_noise_factor(0, 11), std::invalid_argument);
}

TEST_CASE("the layers and the residual add up to the plane within the stated bound",
          "[multiscale]") {
    // Bound (starlet.h): |sum - plane| <= 2^-24 (sum of |w_j| + |plane|), plus a subnormal step.
    const PlaneSize size{97, 61};
    for (const unsigned seed : {1U, 2U}) {
        CAPTURE(seed);
        // Values over many orders of magnitude, of both signs, and special values.
        std::vector<float> plane = random_plane(size, seed, -1.0F, 1.0F);
        std::mt19937 generator(seed);
        std::uniform_real_distribution<float> exponent(-20.0F, 20.0F);
        for (float& sample : plane) {
            sample *= std::exp2(exponent(generator));
        }
        plane[5] = std::numeric_limits<float>::quiet_NaN();
        plane[300] = std::numeric_limits<float>::infinity();
        plane[301] = -std::numeric_limits<float>::infinity();
        const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
        REQUIRE_FALSE(usable.empty());
        const auto layers = starbench::detail::starlet_decompose(plane, size, 6, usable);
        const std::vector<float> rebuilt = starbench::detail::starlet_reconstruct(layers);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            CAPTURE(i);
            if (std::isnan(plane[i])) {
                CHECK(std::isnan(rebuilt[i]));
                continue;
            }
            if (std::isinf(plane[i])) {
                CHECK(rebuilt[i] == plane[i]);
                continue;
            }
            double magnitude = std::abs(static_cast<double>(plane[i]));
            for (const auto& detail : layers.details) {
                magnitude += std::abs(static_cast<double>(detail[i]));
            }
            const double bound = std::ldexp(magnitude, -24) * (1.0 + 1e-6) + std::ldexp(1.0, -149);
            CHECK(std::abs(static_cast<double>(rebuilt[i]) - static_cast<double>(plane[i])) <=
                  bound);
            // The special samples do not spread: every layer but the first, and the residual,
            // are finite.
            for (std::size_t j = 1; j < layers.details.size(); ++j) {
                CHECK(std::isfinite(layers.details[j][i]));
            }
            CHECK(std::isfinite(layers.residual[i]));
        }
    }
}

TEST_CASE("unusable samples take no part in the smoothing", "[multiscale]") {
    const PlaneSize size{23, 17};
    std::vector<float> plane = random_plane(size, 9);
    plane[3 * 23 + 4] = std::numeric_limits<float>::quiet_NaN();
    plane[3 * 23 + 5] = std::numeric_limits<float>::infinity();
    plane[10 * 23 + 22] = -std::numeric_limits<float>::infinity();
    // A whole column without values.
    for (std::size_t y = 0; y < size.height; ++y) {
        plane[y * 23 + 12] = std::numeric_limits<float>::quiet_NaN();
    }
    const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
    const auto smoothed = smoothed_planes(plane, size, 3, usable);
    std::vector<double> expected(plane.begin(), plane.end());
    for (std::size_t j = 0; j < 3; ++j) {
        CAPTURE(j);
        expected = starbench::test::direct_convolution(expected, ref(size), b3, std::size_t{1} << j,
                                                       usable);
        for (std::size_t i = 0; i < size.count(); ++i) {
            CAPTURE(i);
            REQUIRE(std::isfinite(smoothed[j][i]));
            if (usable[i] != 0) {
                CHECK_THAT(smoothed[j][i], WithinAbs(expected[i], 4e-7));
            }
        }
    }
}

TEST_CASE("the decomposition does not depend on the number of threads", "[multiscale]") {
    const PlaneSize size{613, 409};
    std::vector<float> plane = random_plane(size, 5);
    plane[1000] = std::numeric_limits<float>::quiet_NaN();
    const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
    ExecutionContext one;
    one.thread_limit = 1;
    const auto reference = starbench::detail::starlet_decompose(plane, size, 5, usable, one);
    for (const unsigned threads : {2U, 3U, 0U}) {
        CAPTURE(threads);
        ExecutionContext context;
        context.thread_limit = threads;
        const auto layers = starbench::detail::starlet_decompose(plane, size, 5, usable, context);
        // Bit for bit (details[0] is NaN where the plane is).
        CHECK(std::memcmp(layers.residual.data(), reference.residual.data(),
                          layers.residual.size() * sizeof(float)) == 0);
        for (std::size_t j = 0; j < 5; ++j) {
            CHECK(std::memcmp(layers.details[j].data(), reference.details[j].data(),
                              layers.details[j].size() * sizeof(float)) == 0);
        }
    }
}

TEST_CASE("the decomposition holds two planes whatever the number of layers", "[multiscale]") {
    // The memory stated in starlet.h: every visit sees c_j and c_{j+1} in the same two buffers,
    // which take turns, so no plane is allocated per layer.
    const PlaneSize size{64, 48};
    const std::vector<float> plane = random_plane(size, 6);
    std::vector<const float*> finer_buffers;
    std::vector<const float*> coarser_buffers;
    starbench::detail::for_each_starlet_layer(
        plane, size, starbench::detail::max_starlet_layers, {}, {}, 0.5,
        [&](std::size_t, std::span<const float> finer, std::span<const float> coarser,
            const ExecutionContext&) {
            CHECK(finer.size() == size.count());
            CHECK(coarser.size() == size.count());
            finer_buffers.push_back(finer.data());
            coarser_buffers.push_back(coarser.data());
        });
    REQUIRE(finer_buffers.size() == starbench::detail::max_starlet_layers);
    CHECK(finer_buffers[0] != plane.data()); // the input is copied, not changed
    for (std::size_t j = 0; j < finer_buffers.size(); ++j) {
        CAPTURE(j);
        CHECK(finer_buffers[j] == finer_buffers[j % 2]);
        CHECK(coarser_buffers[j] == finer_buffers[(j + 1) % 2]);
    }
    CHECK(finer_buffers[0] != finer_buffers[1]);
}

TEST_CASE("the decomposition reports progress and can be cancelled", "[multiscale]") {
    const PlaneSize size{200, 150};
    const std::vector<float> plane = random_plane(size, 6);
    std::vector<double> fractions;
    ExecutionContext context;
    context.progress = [&](double fraction) { fractions.push_back(fraction); };
    (void)starbench::detail::starlet_decompose(plane, size, 4, {}, context);
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));

    std::atomic<bool> cancel{false};
    ExecutionContext cancelling;
    cancelling.cancel = &cancel;
    cancelling.progress = [&](double fraction) {
        if (fraction > 0.3) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::detail::starlet_decompose(plane, size, 4, {}, cancelling),
                    starbench::ProcessCancelled);
}

TEST_CASE("the Gaussian kernel is truncated at four sigma and sums to 1", "[multiscale]") {
    for (const double sigma : {0.3, 1.0, 2.5, 10.0}) {
        CAPTURE(sigma);
        const auto kernel = starbench::detail::gaussian_kernel(sigma);
        CHECK(kernel.spacing == 1);
        REQUIRE(kernel.weights.size() == static_cast<std::size_t>(std::ceil(4.0 * sigma)) + 1);
        double sum = kernel.weights[0];
        for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
            sum += 2.0 * kernel.weights[k];
            const auto d = static_cast<double>(k);
            CHECK_THAT(kernel.weights[k] / kernel.weights[0],
                       WithinRel(std::exp(-0.5 * d * d / (sigma * sigma)), 1e-12));
        }
        CHECK_THAT(sum, WithinAbs(1.0, 1e-14));
    }
    CHECK_THROWS(starbench::detail::gaussian_kernel(0.0));
}

TEST_CASE("Gaussian smoothing matches direct convolution", "[multiscale]") {
    const PlaneSize size{31, 12};
    std::vector<float> plane = random_plane(size, 8);
    plane[40] = std::numeric_limits<float>::quiet_NaN();
    const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
    for (const double sigma : {0.5, 2.0, 6.0}) {
        CAPTURE(sigma);
        const auto kernel = starbench::detail::gaussian_kernel(sigma);
        std::vector<float> result(size.count());
        std::vector<float> denominators;
        starbench::detail::smooth_plane(plane, result, size, kernel, usable, denominators, {});
        const std::vector<double> expected = starbench::test::direct_convolution(
            std::vector<double>(plane.begin(), plane.end()), ref(size), kernel.weights, 1, usable);
        for (std::size_t i = 0; i < size.count(); ++i) {
            CAPTURE(i);
            CHECK_THAT(result[i], WithinAbs(expected[i], 3e-7));
        }
        // In place gives the same.
        std::vector<float> in_place = plane;
        starbench::detail::smooth_plane(in_place, in_place, size, kernel, usable, denominators, {});
        CHECK(in_place == result);
    }
}

TEST_CASE("smoothing with three weights gives the bits of the general kernel", "[multiscale]") {
    // A kernel of three weights takes a pass of its own. The same weights with a fourth of 0
    // take the general one: the 0 adds +0 to sums that are never -0, so on finite samples the
    // two must agree bit for bit, with and without unusable samples, across the strips of the
    // column pass, for planes smaller than the reach and in place.
    for (const PlaneSize size : {PlaneSize{131, 37}, PlaneSize{70, 9}, PlaneSize{1, 1},
                                 PlaneSize{3, 50}, PlaneSize{200, 2}}) {
        CAPTURE(size.width, size.height);
        const std::vector<float> plane = random_plane(size, 12, -1.0F, 1.0F);
        std::vector<std::uint8_t> holes(size.count(), 1);
        for (std::size_t i = 0; i < size.count(); i += 7) {
            holes[i] = 0;
        }
        for (const std::size_t scale : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
            CAPTURE(scale);
            const starbench::detail::SymmetricKernel three =
                starbench::detail::starlet_kernel(scale);
            starbench::detail::SymmetricKernel four = three;
            four.weights.push_back(0.0);
            for (const bool masked : {false, true}) {
                CAPTURE(masked);
                const std::span<const std::uint8_t> usable =
                    masked ? std::span<const std::uint8_t>(holes) : std::span<const std::uint8_t>();
                std::vector<float> denominators;
                std::vector<float> fast(size.count());
                std::vector<float> general(size.count());
                starbench::detail::smooth_plane(plane, fast, size, three, usable, denominators, {});
                starbench::detail::smooth_plane(plane, general, size, four, usable, denominators,
                                                {});
                CHECK(std::memcmp(fast.data(), general.data(), fast.size() * sizeof(float)) == 0);
                std::vector<float> in_place = plane;
                starbench::detail::smooth_plane(in_place, in_place, size, three, usable,
                                                denominators, {});
                CHECK(std::memcmp(in_place.data(), general.data(),
                                  in_place.size() * sizeof(float)) == 0);
            }
        }
    }
}

TEST_CASE("the local minimum and maximum are the smallest and largest usable sample in the "
          "clipped window",
          "[multiscale]") {
    // Sizes across the strips of the column pass, and windows from 1 sample to far beyond the
    // plane, with lengths that do and do not divide the extended lines.
    for (const PlaneSize size : {PlaneSize{70, 9}, PlaneSize{1, 1}, PlaneSize{131, 3},
                                 PlaneSize{5, 40}, PlaneSize{2, 2}}) {
        CAPTURE(size.width, size.height);
        std::vector<float> plane = random_plane(size, 10);
        if (size.count() > 101) {
            plane[100] = std::numeric_limits<float>::quiet_NaN();
            plane[101] = -std::numeric_limits<float>::infinity();
        }
        if (size.count() > 102) {
            plane[102] = std::numeric_limits<float>::infinity();
        }
        const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
        for (const std::size_t radius : {std::size_t{0}, std::size_t{1}, std::size_t{3},
                                         std::size_t{6}, std::size_t{13}, std::size_t{80}}) {
            for (const bool maximum : {false, true}) {
                CAPTURE(radius, maximum);
                std::vector<float> result = plane;
                if (maximum) {
                    starbench::detail::local_maximum(result, size, radius, usable, {});
                } else {
                    starbench::detail::local_minimum(result, size, radius, usable, {});
                }
                const auto r = static_cast<std::ptrdiff_t>(radius);
                for (std::size_t y = 0; y < size.height; ++y) {
                    for (std::size_t x = 0; x < size.width; ++x) {
                        float expected =
                            (maximum ? -1.0F : 1.0F) * std::numeric_limits<float>::infinity();
                        for (std::ptrdiff_t dy = -r; dy <= r; ++dy) {
                            for (std::ptrdiff_t dx = -r; dx <= r; ++dx) {
                                const std::ptrdiff_t yy = static_cast<std::ptrdiff_t>(y) + dy;
                                const std::ptrdiff_t xx = static_cast<std::ptrdiff_t>(x) + dx;
                                if (yy < 0 || xx < 0 ||
                                    yy >= static_cast<std::ptrdiff_t>(size.height) ||
                                    xx >= static_cast<std::ptrdiff_t>(size.width)) {
                                    continue;
                                }
                                const auto index = static_cast<std::size_t>(yy) * size.width +
                                                   static_cast<std::size_t>(xx);
                                if (usable.empty() || usable[index] != 0) {
                                    expected = maximum ? std::max(expected, plane[index])
                                                       : std::min(expected, plane[index]);
                                }
                            }
                        }
                        CHECK(result[y * size.width + x] == expected);
                    }
                }
            }
        }
    }

    // Where no usable sample is within reach, the result is +infinity (-infinity for the
    // maximum).
    const PlaneSize size{20, 1};
    std::vector<float> plane(size.count(), std::numeric_limits<float>::quiet_NaN());
    plane[0] = 0.5F;
    const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
    std::vector<float> largest = plane;
    starbench::detail::local_minimum(plane, size, 2, usable, {});
    CHECK(plane[2] == 0.5F);
    CHECK(plane[3] == std::numeric_limits<float>::infinity());
    starbench::detail::local_maximum(largest, size, 2, usable, {});
    CHECK(largest[2] == 0.5F);
    CHECK(largest[3] == -std::numeric_limits<float>::infinity());

    // The minimum and maximum keep the sign of a zero where it is the only extreme in reach.
    std::vector<float> zeros{-0.0F, 1.0F, 2.0F};
    starbench::detail::local_maximum(zeros, PlaneSize{3, 1}, 0, {}, {});
    CHECK(std::signbit(zeros[0]));
    starbench::detail::local_minimum(zeros, PlaneSize{3, 1}, 1, {}, {});
    CHECK(std::signbit(zeros[0]));
    CHECK(std::signbit(zeros[1]));
}

TEST_CASE("the noise estimate finds the sigma of white noise past stars", "[multiscale]") {
    const PlaneSize size{400, 300};
    for (const double sigma : {0.001, 0.02}) {
        CAPTURE(sigma);
        std::mt19937 generator(12);
        std::normal_distribution<double> noise(0.0, sigma);
        std::vector<float> plane(size.count());
        for (float& sample : plane) {
            sample = static_cast<float>(0.1 + noise(generator));
        }
        // 60 stars of peak 0.5 and sigma 1.5 pixels, about one per 2000 pixels.
        std::uniform_real_distribution<double> position(5.0, 395.0);
        for (int s = 0; s < 60; ++s) {
            const double sx = position(generator);
            const double sy = position(generator) * 0.75;
            for (std::size_t y = 0; y < size.height; ++y) {
                for (std::size_t x = 0; x < size.width; ++x) {
                    const double dx = static_cast<double>(x) - sx;
                    const double dy = static_cast<double>(y) - sy;
                    const double r2 = dx * dx + dy * dy;
                    if (r2 < 100.0) {
                        plane[y * size.width + x] +=
                            static_cast<float>(0.5 * std::exp(-r2 / (2.0 * 1.5 * 1.5)));
                    }
                }
            }
        }
        std::vector<float> finer;
        std::vector<float> coarser;
        starbench::detail::for_each_starlet_layer(plane, size, 1, {}, {}, 0.0,
                                                  [&](std::size_t, std::span<const float> f,
                                                      std::span<const float> c,
                                                      const ExecutionContext&) {
                                                      finer.assign(f.begin(), f.end());
                                                      coarser.assign(c.begin(), c.end());
                                                  });
        std::vector<float> scratch(size.count());
        const double estimate = starbench::detail::estimate_noise(finer, coarser, {}, scratch, {});
        // The stars raise the first layer above the noise on several percent of the pixels
        // (more at the smaller sigma, where they stand 500 noise widths high), which moves the
        // median absolute deviation up by about as much: measured 6.5 and 1 percent. The MAD of
        // 120000 coefficients is within about one percent of its expectation.
        CHECK(estimate >= sigma * 0.98);
        CHECK(estimate <= sigma * (sigma < 0.01 ? 1.08 : 1.03));
    }
}
