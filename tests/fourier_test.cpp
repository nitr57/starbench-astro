// SPDX-License-Identifier: GPL-3.0-or-later

// The Fourier transform of lines (multiscale/fourier.h) against the defining sums in long double,
// its convolution against the circular sums within the bound it states, and the wide smoothing of
// smooth_plane through it against the direct sums of the same plane filters and the reference
// of multiscale_reference.h.

#include "multiscale/fourier.h"
#include "multiscale/plane_filters.h"
#include "multiscale_reference.h"

#include <starbench/process.h>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <random>
#include <span>
#include <stdexcept>
#include <vector>

using starbench::detail::ComplexSample;
using starbench::detail::FourierTransform;
using starbench::detail::PlaneSize;
using starbench::detail::SymmetricConvolution;
using starbench::detail::SymmetricKernel;

namespace {

std::vector<ComplexSample> random_line(std::size_t n, unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> distribution(-1.0, 1.0);
    std::vector<ComplexSample> line(n);
    for (ComplexSample& sample : line) {
        sample.re = distribution(generator);
        sample.im = distribution(generator);
    }
    return line;
}

std::vector<float> random_plane(PlaneSize size, unsigned seed, float low, float high) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(low, high);
    std::vector<float> plane(size.count());
    for (float& sample : plane) {
        sample = distribution(generator);
    }
    return plane;
}

double euclidean(std::span<const ComplexSample> line) {
    double sum = 0.0;
    for (const ComplexSample& sample : line) {
        sum += sample.re * sample.re + sample.im * sample.im;
    }
    return std::sqrt(sum);
}

/// The distance from a float to the next one away from 0.
double float_step(float value) {
    const float magnitude = std::abs(value);
    return static_cast<double>(std::nextafter(magnitude, std::numeric_limits<float>::infinity()) -
                               magnitude);
}

/// The kernel with zero weights appended up to taps weights beyond the centre: the same sums,
/// through the Fourier transform once taps exceeds largest_direct_taps.
SymmetricKernel widened(SymmetricKernel kernel, std::size_t taps) {
    kernel.weights.resize(taps + 1, 0.0);
    return kernel;
}

} // namespace

TEST_CASE("the Fourier transform of a line is the defining sum", "[multiscale][fourier]") {
    using starbench::detail::fourier_length;
    CHECK(fourier_length(0) == 1);
    CHECK(fourier_length(1) == 1);
    CHECK(fourier_length(5) == 8);
    CHECK(fourier_length(1024) == 1024);
    CHECK(fourier_length(1025) == 2048);
    for (const std::size_t bad : {std::size_t{0}, std::size_t{3}, std::size_t{12}}) {
        CHECK_THROWS_AS(FourierTransform(bad), std::invalid_argument);
    }
    // Lengths beyond the largest transform fail at once, before anything is made.
    using starbench::detail::largest_fourier_length;
    CHECK(fourier_length(largest_fourier_length) == largest_fourier_length);
    CHECK(fourier_length(largest_fourier_length / 2 + 1) == largest_fourier_length);
    CHECK_THROWS_AS(fourier_length(largest_fourier_length + 1), std::length_error);
    CHECK_THROWS_AS(fourier_length(std::numeric_limits<std::size_t>::max()), std::length_error);
    if (largest_fourier_length <= std::numeric_limits<std::size_t>::max() / 2) {
        CHECK_THROWS_AS(FourierTransform(2 * largest_fourier_length), std::invalid_argument);
    }

    for (const std::size_t n :
         {std::size_t{1}, std::size_t{2}, std::size_t{8}, std::size_t{64}, std::size_t{1024}}) {
        CAPTURE(n);
        const FourierTransform transform(n);
        const std::vector<ComplexSample> line = random_line(n, static_cast<unsigned>(n));
        std::vector<ComplexSample> forward = line;
        transform.transform(forward, false);
        // The defining sum in long double, with the angle reduced exactly (j m mod n).
        for (std::size_t m = 0; m < n; ++m) {
            long double re = 0.0L;
            long double im = 0.0L;
            for (std::size_t j = 0; j < n; ++j) {
                const long double angle = -2.0L * std::numbers::pi_v<long double> *
                                          static_cast<long double>((j * m) % n) /
                                          static_cast<long double>(n);
                re += line[j].re * std::cos(angle) - line[j].im * std::sin(angle);
                im += line[j].re * std::sin(angle) + line[j].im * std::cos(angle);
            }
            CHECK(std::abs(forward[m].re - static_cast<double>(re)) <= 1e-12);
            CHECK(std::abs(forward[m].im - static_cast<double>(im)) <= 1e-12);
        }
        // The inverse, divided by n, gives the line back.
        transform.transform(forward, true);
        for (std::size_t j = 0; j < n; ++j) {
            CHECK(std::abs(forward[j].re / static_cast<double>(n) - line[j].re) <= 1e-14);
            CHECK(std::abs(forward[j].im / static_cast<double>(n) - line[j].im) <= 1e-14);
        }
        std::vector<ComplexSample> wrong(n + 1);
        CHECK_THROWS_AS(transform.transform(wrong, false), std::invalid_argument);
    }
}

TEST_CASE("the convolution through the Fourier transform keeps its error bound",
          "[multiscale][fourier]") {
    // Kernels of random positive weights of sum 1, with spacing 1 and 3, against the circular
    // sums in long double. The bound is that of multiscale/fourier.h, computed for the line, with
    // |h|_2^2 <= w_max and the unit roundoff of long double for the transform of the kernel.
    const double u = std::ldexp(1.0, -53);
    const double u_s = static_cast<double>(std::numeric_limits<long double>::epsilon()) / 2.0;
    for (const std::size_t n : {std::size_t{16}, std::size_t{256}, std::size_t{4096}}) {
        for (const std::size_t spacing : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(n, spacing);
            const std::size_t taps = std::min<std::size_t>(40, (n / 2 - 1) / spacing);
            std::mt19937 generator(static_cast<unsigned>(n + spacing));
            std::uniform_real_distribution<double> distribution(0.1, 1.0);
            SymmetricKernel kernel;
            kernel.spacing = spacing;
            kernel.weights.resize(taps + 1);
            double total = 0.0;
            for (std::size_t k = 0; k <= taps; ++k) {
                kernel.weights[k] = distribution(generator);
                total += k == 0 ? kernel.weights[k] : 2.0 * kernel.weights[k];
            }
            double largest = 0.0;
            for (std::size_t k = 0; k <= taps; ++k) {
                kernel.weights[k] /= total;
                largest = std::max(largest, kernel.weights[k]);
            }
            const SymmetricConvolution convolution(kernel, n);
            const std::vector<ComplexSample> line = random_line(n, 31);
            std::vector<ComplexSample> result = line;
            convolution.apply(result);

            const double t = std::log2(static_cast<double>(n));
            const double gamma = 4.0 * u / (1.0 - 4.0 * u);
            const double eta = 6.0 * u + gamma * (std::numbers::sqrt2 + 6.0 * u);
            const double c = t * eta / (1.0 - t * eta);
            const double gamma_s = 4.0 * u_s / (1.0 - 4.0 * u_s);
            const double eta_s = 6.0 * u_s + gamma_s * (std::numbers::sqrt2 + 6.0 * u_s);
            const double c_s = t * eta_s / (1.0 - t * eta_s);
            const double spread = c_s * std::sqrt(static_cast<double>(n) * largest);
            const double bound = euclidean(line) * (3.0 * c + 2.0 * u + spread) * (1.0 + c) *
                                 (1.0 + c) * (1.0 + u + spread);
            long double squared_error = 0.0L;
            for (std::size_t i = 0; i < n; ++i) {
                long double re = 0.0L;
                long double im = 0.0L;
                const auto ki = static_cast<std::ptrdiff_t>(taps);
                for (std::ptrdiff_t k = -ki; k <= ki; ++k) {
                    const auto shift = k * static_cast<std::ptrdiff_t>(spacing);
                    const auto j = static_cast<std::size_t>(
                        (static_cast<std::ptrdiff_t>(i) - shift + static_cast<std::ptrdiff_t>(n)) %
                        static_cast<std::ptrdiff_t>(n));
                    const auto w = static_cast<long double>(
                        kernel.weights[static_cast<std::size_t>(std::abs(k))]);
                    re += w * line[j].re;
                    im += w * line[j].im;
                }
                squared_error += (result[i].re - re) * (result[i].re - re) +
                                 (result[i].im - im) * (result[i].im - im);
            }
            CHECK(static_cast<double>(std::sqrt(squared_error)) <= bound);
        }
    }
    SymmetricKernel wide;
    wide.weights.assign(9, 1.0 / 17.0);
    CHECK_THROWS_AS(SymmetricConvolution(wide, 16), std::invalid_argument);
    CHECK_NOTHROW(SymmetricConvolution(wide, 32));
    // A spacing whose reach would wrap around std::size_t is refused, not written out of bounds.
    SymmetricKernel overflowing;
    overflowing.weights = {0.5, 0.25};
    overflowing.spacing = std::numeric_limits<std::size_t>::max() / 2 + 1;
    CHECK_THROWS_AS(SymmetricConvolution(overflowing, 8), std::invalid_argument);
    overflowing.spacing = 3;
    CHECK_THROWS_AS(SymmetricConvolution(overflowing, 4), std::invalid_argument);
    CHECK_NOTHROW(SymmetricConvolution(overflowing, 8));
}

TEST_CASE("smoothing through the Fourier transform gives the direct sums",
          "[multiscale][fourier]") {
    // The same sums once directly (a reach of 160) and once by the wide sums (the kernel widened
    // by zero weights to 403 beyond the centre): the sums before rounding lie within 3e-8 of each
    // other (samples of -1 to 1), so a result differs by at most a unit in the last place of a
    // float and that, across the strips of the column pass, for lines shorter than the kernel
    // (folded) and longer (transformed), with and without unusable samples, in place.
    REQUIRE(starbench::detail::largest_direct_taps == 400);
    const SymmetricKernel kernel = starbench::detail::gaussian_kernel(40.0);
    const SymmetricKernel wide = widened(kernel, 403);
    REQUIRE(starbench::detail::smooths_directly(kernel));
    REQUIRE_FALSE(starbench::detail::smooths_directly(wide));
    for (const PlaneSize size : {PlaneSize{131, 37}, PlaneSize{70, 9}, PlaneSize{1, 1},
                                 PlaneSize{3, 50}, PlaneSize{200, 2}, PlaneSize{17, 1}}) {
        CAPTURE(size.width, size.height);
        const std::vector<float> plane = random_plane(size, 12, -1.0F, 1.0F);
        std::vector<std::uint8_t> holes(size.count(), 1);
        for (std::size_t i = 0; i < size.count(); i += 7) {
            holes[i] = 0;
        }
        for (const bool masked : {false, true}) {
            CAPTURE(masked);
            const std::span<const std::uint8_t> usable =
                masked ? std::span<const std::uint8_t>(holes) : std::span<const std::uint8_t>();
            std::vector<float> denominators;
            std::vector<float> direct(size.count());
            std::vector<float> transformed(size.count());
            starbench::detail::smooth_plane(plane, direct, size, kernel, usable, denominators, {});
            starbench::detail::smooth_plane(plane, transformed, size, wide, usable, denominators,
                                            {});
            std::size_t same = 0;
            for (std::size_t i = 0; i < size.count(); ++i) {
                CAPTURE(i);
                CHECK(std::abs(transformed[i] - direct[i]) <= float_step(direct[i]) + 3e-8);
                if (std::bit_cast<std::uint32_t>(transformed[i]) ==
                    std::bit_cast<std::uint32_t>(direct[i])) {
                    ++same;
                }
            }
            // Most results are the same bits.
            CHECK(static_cast<double>(same) >= 0.9 * static_cast<double>(size.count()));
            std::vector<float> in_place = plane;
            starbench::detail::smooth_plane(in_place, in_place, size, wide, usable, denominators,
                                            {});
            CHECK(in_place == transformed);
        }
    }
}

TEST_CASE("wide smoothing is 0 exactly where nothing usable is in reach", "[multiscale][fourier]") {
    // A Gaussian of sigma 101 (reach 404). Usable samples only in the first 10 columns of a wide
    // plane, only in the first 10 rows of a tall one (the column pass then meets columns with
    // usable rows elsewhere but none within the reach), and only in a small patch of a plane
    // larger than the reach in both directions: the samples further than the reach from all of
    // them are +0 exactly, the others the weighted mean of the usable ones within reach, also
    // where only the outermost tap meets one. The same with 0 instead of the unusable samples and
    // no mask: 0 exactly beyond the reach of every sample other than 0.
    const SymmetricKernel kernel = starbench::detail::gaussian_kernel(101.0);
    REQUIRE(kernel.reach() == 404);
    struct Case {
        PlaneSize size;
        std::size_t x0, y0, x1, y1; // the usable rectangle, ends excluded
    };
    for (const Case c : {Case{{1000, 3}, 0, 0, 10, 3}, Case{{3, 1000}, 0, 0, 3, 10},
                         Case{{1000, 900}, 50, 60, 55, 63}}) {
        CAPTURE(c.size.width, c.size.height);
        const PlaneSize size = c.size;
        const std::vector<float> random = random_plane(size, 5, 0.0F, 1.0F);
        std::vector<std::uint8_t> usable(size.count(), 0);
        std::vector<float> plane(size.count(), std::numeric_limits<float>::quiet_NaN());
        std::vector<float> zeros(size.count(), 0.0F);
        for (std::size_t y = c.y0; y < c.y1; ++y) {
            for (std::size_t x = c.x0; x < c.x1; ++x) {
                usable[y * size.width + x] = 1;
                plane[y * size.width + x] = random[y * size.width + x];
                zeros[y * size.width + x] = random[y * size.width + x];
            }
        }
        const std::vector<double> expected = starbench::test::separable_convolution(
            std::vector<double>(zeros.begin(), zeros.end()), {size.width, size.height},
            kernel.weights, usable);
        std::vector<float> result(size.count());
        std::vector<float> plain(size.count());
        std::vector<float> denominators;
        starbench::detail::smooth_plane(plane, result, size, kernel, usable, denominators, {});
        starbench::detail::smooth_plane(zeros, plain, size, kernel, {}, denominators, {});
        std::size_t beyond = 0;
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                CAPTURE(x, y);
                const std::size_t i = y * size.width + x;
                const bool far =
                    x >= c.x1 + 404 || y >= c.y1 + 404 || x + 404 < c.x0 || y + 404 < c.y0;
                if (far) {
                    ++beyond;
                    CHECK(std::bit_cast<std::uint32_t>(result[i]) == 0U);
                    CHECK(std::bit_cast<std::uint32_t>(plain[i]) == 0U);
                } else {
                    CHECK(std::abs(result[i] - expected[i]) <= 1e-6);
                    CHECK(plain[i] >= 0.0F);
                }
            }
        }
        CHECK(beyond > 0);
    }
}

TEST_CASE("wide smoothing is not disturbed by bright samples out of reach",
          "[multiscale][fourier]") {
    // A line of samples from 0.5 to 1 with one sample D times as bright (D up to 1e30), and the
    // case of the review: 2^60 and 1 half a transform apart, the rest 0 or without a value. A
    // result whose reach does not hold the bright sample is the exact sum rounded, within a unit
    // in the last place; one whose reach holds it is within half a unit plus 1.2e-7 D.
    const SymmetricKernel kernel = starbench::detail::gaussian_kernel(101.0);
    const PlaneSize size{3288, 1};
    for (const double bright : {1e3, 1e6, 1e12, 1e18, 1e30}) {
        CAPTURE(bright);
        std::vector<float> plane = random_plane(size, 21, 0.5F, 1.0F);
        plane[600] = static_cast<float>(bright);
        std::vector<float> result(size.count());
        std::vector<float> denominators;
        starbench::detail::smooth_plane(plane, result, size, kernel, {}, denominators, {});
        const std::vector<double> expected =
            starbench::test::separable_convolution(std::vector<double>(plane.begin(), plane.end()),
                                                   {size.width, size.height}, kernel.weights, {});
        for (std::size_t x = 0; x < size.width; ++x) {
            CAPTURE(x);
            const double error = std::abs(result[x] - expected[x]);
            if (x > 600 + 404 || x + 404 < 600) {
                CHECK(error <= float_step(static_cast<float>(expected[x])));
            } else {
                CHECK(error <= float_step(static_cast<float>(expected[x])) + 1.2e-7 * bright);
            }
        }
    }
    for (const bool masked : {false, true}) {
        CAPTURE(masked);
        std::vector<float> plane(size.count(),
                                 masked ? std::numeric_limits<float>::quiet_NaN() : 0.0F);
        plane[600] = std::ldexp(1.0F, 60);
        plane[2648] = 1.0F;
        const std::vector<std::uint8_t> usable =
            masked ? starbench::detail::finite_mask(plane) : std::vector<std::uint8_t>();
        std::vector<float> result(size.count());
        std::vector<float> denominators;
        starbench::detail::smooth_plane(plane, result, size, kernel, usable, denominators, {});
        // Alone within its reach, the faint sample gives the centre weight times itself, or
        // with normalised convolution itself.
        const double expected = masked ? 1.0 : kernel.weights[0];
        CHECK(std::abs(result[2648] - expected) <= float_step(static_cast<float>(expected)));
    }
}

TEST_CASE("smoothing through the Fourier transform does not depend on the threads",
          "[multiscale][fourier]") {
    const PlaneSize size{301, 203};
    const std::vector<float> plane = random_plane(size, 8, 0.0F, 1.0F);
    std::vector<std::uint8_t> usable(size.count(), 1);
    for (std::size_t i = 3; i < size.count(); i += 101) {
        usable[i] = 0;
    }
    const SymmetricKernel kernel = starbench::detail::gaussian_kernel(150.0);
    for (const bool masked : {false, true}) {
        CAPTURE(masked);
        const std::span<const std::uint8_t> mask =
            masked ? std::span<const std::uint8_t>(usable) : std::span<const std::uint8_t>();
        std::vector<float> denominators;
        starbench::ExecutionContext one;
        one.thread_limit = 1;
        std::vector<float> single(size.count());
        starbench::detail::smooth_plane(plane, single, size, kernel, mask, denominators, one);
        std::vector<float> many(size.count());
        starbench::detail::smooth_plane(plane, many, size, kernel, mask, denominators, {});
        CHECK(single == many);
    }
}

TEST_CASE("wide smoothing keeps transformed ranges of magnitudes apart", "[multiscale][fourier]") {
    // 500 samples of 2^60 in a row, far more than a range adds tap by tap, so that both the bright
    // range and the faint one go through the transform: results beyond the bright samples' reach
    // are those of the faint ones alone, within a unit in the last place. Ones elsewhere, zeros
    // elsewhere (with ones in a block further on), and samples without a value elsewhere; along
    // rows and along columns.
    const SymmetricKernel kernel = starbench::detail::gaussian_kernel(101.0);
    REQUIRE(kernel.reach() == 404);
    const std::size_t n = 3288; // with twice the reach a transform of 4096
    const float bright = std::ldexp(1.0F, 60);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const int background : {0, 1, 2}) {
        std::vector<float> line(n, background == 0 ? 1.0F : background == 1 ? 0.0F : nan);
        for (std::size_t x = 600; x < 1100; ++x) {
            line[x] = bright;
        }
        if (background != 0) {
            for (std::size_t x = 2300; x < n; ++x) {
                line[x] = 1.0F;
            }
        }
        const std::vector<std::uint8_t> mask =
            background == 2 ? starbench::detail::finite_mask(line) : std::vector<std::uint8_t>();
        std::vector<double> clean(line.begin(), line.end());
        for (double& v : clean) {
            v = std::isfinite(v) ? v : 0.0;
        }
        const std::vector<double> expected =
            starbench::test::separable_convolution(clean, {n, 1}, kernel.weights, mask);
        for (const bool transposed : {false, true}) {
            CAPTURE(background, transposed);
            const PlaneSize size = transposed ? PlaneSize{1, n} : PlaneSize{n, 1};
            std::vector<float> result(n);
            std::vector<float> denominators;
            starbench::detail::smooth_plane(line, result, size, kernel, mask, denominators, {});
            for (std::size_t x = 1100 + 404; x < n; ++x) {
                CAPTURE(x);
                if (background != 0 && x + 404 < 2300) {
                    CHECK(std::bit_cast<std::uint32_t>(result[x]) == 0U);
                } else {
                    CHECK(std::abs(result[x] - expected[x]) <=
                          float_step(static_cast<float>(expected[x])));
                }
            }
        }
    }
}

TEST_CASE("wide smoothing treats signed kernels and values beyond float as the direct sums",
          "[multiscale][fourier]") {
    // Weights 3 and -1 (sum 1), padded with zero weights past largest_direct_taps: with a mask the
    // result at the left border is (3 - 2 - 2) / (3 - 1 - 1) = -1, not limited to the range of
    // the samples. The same weights padded to 401 sum directly.
    SymmetricKernel signed_kernel;
    signed_kernel.weights = {3.0, -1.0};
    const std::vector<float> plane{1.0F, 2.0F, std::numeric_limits<float>::quiet_NaN()};
    const std::vector<std::uint8_t> usable = starbench::detail::finite_mask(plane);
    std::vector<float> denominators;
    std::vector<float> wide(3);
    std::vector<float> direct(3);
    starbench::detail::smooth_plane(plane, wide, {3, 1}, widened(signed_kernel, 401), usable,
                                    denominators, {});
    starbench::detail::smooth_plane(plane, direct, {3, 1}, widened(signed_kernel, 400), usable,
                                    denominators, {});
    CHECK(wide[0] == -1.0F);
    CHECK(wide == direct);

    // A centre weight of 2 on the largest float: the first pass gives infinity, which the second
    // meets in a line long enough to be transformed; its zero weights make NaN of it, as they do
    // in the direct sums.
    SymmetricKernel doubling;
    doubling.weights = {2.0};
    const std::vector<float> largest(1000, std::numeric_limits<float>::max());
    std::vector<float> wide_large(1000);
    std::vector<float> direct_large(1000);
    starbench::detail::smooth_plane(largest, wide_large, {1, 1000}, widened(doubling, 401), {},
                                    denominators, {});
    starbench::detail::smooth_plane(largest, direct_large, {1, 1000}, widened(doubling, 400), {},
                                    denominators, {});
    for (std::size_t i = 0; i < 1000; ++i) {
        CAPTURE(i);
        CHECK(std::isnan(wide_large[i]) == std::isnan(direct_large[i]));
        CHECK(std::isinf(wide_large[i]) == std::isinf(direct_large[i]));
    }
}
