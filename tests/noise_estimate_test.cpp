// SPDX-License-Identifier: GPL-3.0-or-later

// The noise estimate from the multiresolution support (multiscale/noise_estimate.h): against
// known truths on synthetic planes (Gaussian, Poisson, uniform and quantised noise, hot pixels,
// a dense star field, nebulosity with stars), each within a stated tolerance; the fallbacks to
// fewer layers and to the first-layer MAD; degenerate planes; independence of the number of
// threads, bit for bit; the search on the bins against the exact search; and the engine against
// the reference computation of multiscale_reference.h, written separately from the paper.

#include "multiscale/noise_estimate.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale_reference.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::detail::estimate_noise_support;
using starbench::detail::NoiseEstimate;
using starbench::detail::PlaneSize;

namespace {

/// Uniform numbers in (0, 1) and normal deviates from std::mt19937, the same on every system
/// (as with_noise in multiscale_reference.cpp makes them).
class Numbers {
  public:
    explicit Numbers(unsigned seed) : generator_(seed) {}

    double uniform() { return (static_cast<double>(generator_()) + 0.5) / 4294967296.0; }

    double normal() {
        if (spare_) {
            spare_ = false;
            return other_;
        }
        constexpr double two_pi = 6.283185307179586476925286766559;
        const double radius = std::sqrt(-2.0 * std::log(uniform()));
        const double angle = two_pi * uniform();
        other_ = radius * std::sin(angle);
        spare_ = true;
        return radius * std::cos(angle);
    }

    /// A Poisson deviate of mean lambda (below about 100), by multiplying uniform numbers
    /// (D. E. Knuth, The Art of Computer Programming, vol. 2, 3.4.1).
    int poisson(double lambda) {
        const double limit = std::exp(-lambda);
        double product = uniform();
        int k = 0;
        while (product > limit) {
            product *= uniform();
            ++k;
        }
        return k;
    }

  private:
    std::mt19937 generator_;
    double other_ = 0.0;
    bool spare_ = false;
};

/// A plane with a value and the truth of its noise.
struct Case {
    std::vector<float> plane;
    PlaneSize size;
    double truth = 0.0;
};

constexpr PlaneSize square{512, 512};

/// Gaussian stars of the given count, total flux log-uniform from low to high, standard deviation
/// width pixels, added to plane (within 6 widths of each centre).
void add_stars(std::vector<double>& plane, PlaneSize size, std::size_t count, double low,
               double high, double width, unsigned seed) {
    Numbers numbers(seed);
    const auto reach = static_cast<std::ptrdiff_t>(std::ceil(6.0 * width));
    for (std::size_t s = 0; s < count; ++s) {
        const double x = 5.0 + numbers.uniform() * (static_cast<double>(size.width) - 10.0);
        const double y = 5.0 + numbers.uniform() * (static_cast<double>(size.height) - 10.0);
        const double flux = std::exp(std::log(low) + numbers.uniform() * std::log(high / low));
        const double peak = flux / (2.0 * 3.14159265358979323846 * width * width);
        for (std::ptrdiff_t dy = -reach; dy <= reach; ++dy) {
            for (std::ptrdiff_t dx = -reach; dx <= reach; ++dx) {
                const auto px = static_cast<std::ptrdiff_t>(x) + dx;
                const auto py = static_cast<std::ptrdiff_t>(y) + dy;
                if (px < 0 || py < 0 || px >= static_cast<std::ptrdiff_t>(size.width) ||
                    py >= static_cast<std::ptrdiff_t>(size.height)) {
                    continue;
                }
                const double ex = static_cast<double>(px) - x;
                const double ey = static_cast<double>(py) - y;
                plane[static_cast<std::size_t>(py) * size.width + static_cast<std::size_t>(px)] +=
                    peak * std::exp(-(ex * ex + ey * ey) / (2.0 * width * width));
            }
        }
    }
}

/// Filamentary nebulosity from 0 to amplitude: white noise smoothed to scales of 8 and 32
/// pixels (the starlet smoothing of the engine), exponentiated.
std::vector<double> nebula(PlaneSize size, double amplitude, unsigned seed) {
    Numbers numbers(seed);
    std::vector<float> white(size.count());
    for (float& v : white) {
        v = static_cast<float>(numbers.normal());
    }
    std::vector<float> a(size.count());
    std::vector<float> b(size.count());
    std::vector<float> denominators;
    std::vector<float> fine;
    std::copy(white.begin(), white.end(), a.begin());
    for (std::size_t j = 0; j < 6; ++j) {
        starbench::detail::smooth_plane(a, b, size, starbench::detail::starlet_kernel(j), {},
                                        denominators, {});
        a.swap(b);
        if (j == 3) {
            fine = a;
        }
    }
    std::vector<double> field(size.count());
    const auto spread = [](const std::vector<float>& v) {
        double sum = 0.0;
        double squares = 0.0;
        for (const float x : v) {
            sum += x;
            squares += static_cast<double>(x) * x;
        }
        const double n = static_cast<double>(v.size());
        return std::sqrt(squares / n - (sum / n) * (sum / n));
    };
    const double sf = spread(fine);
    const double sc = spread(a);
    double highest = 0.0;
    for (std::size_t i = 0; i < field.size(); ++i) {
        field[i] = std::exp(1.2 * (0.5 * fine[i] / sf + a[i] / sc));
        highest = std::max(highest, field[i]);
    }
    for (double& v : field) {
        v *= amplitude / highest;
    }
    return field;
}

/// level + noise of standard deviation sigma, as floats.
std::vector<float> with_gaussian(const std::vector<double>& truth, double sigma, unsigned seed) {
    Numbers numbers(seed);
    std::vector<float> plane(truth.size());
    for (std::size_t i = 0; i < truth.size(); ++i) {
        plane[i] = static_cast<float>(truth[i] + sigma * numbers.normal());
    }
    return plane;
}

Case gaussian(PlaneSize size = square, double sigma = 0.01, unsigned seed = 1) {
    return {with_gaussian(std::vector<double>(size.count(), 0.2), sigma, seed), size, sigma};
}

Case poisson() {
    // Low counts: skewed noise. 20 electrons scaled to 0.2.
    Numbers numbers(2);
    std::vector<float> plane(square.count());
    for (float& v : plane) {
        v = static_cast<float>(numbers.poisson(20.0) * 0.01);
    }
    return {plane, square, std::sqrt(20.0) * 0.01};
}

Case uniform() {
    Numbers numbers(3);
    std::vector<float> plane(square.count());
    for (float& v : plane) {
        v = static_cast<float>(0.3 + 0.01 * std::sqrt(12.0) * (numbers.uniform() - 0.5));
    }
    return {plane, square, 0.01};
}

/// Gaussian noise of the given fraction of a step of 16 bits, rounded to whole steps; the truth
/// is the standard deviation of the rounded noise.
Case quantised(double steps) {
    Numbers numbers(4);
    constexpr double step = 1.0 / 65535.0;
    std::vector<float> plane(square.count());
    double sum = 0.0;
    double squares = 0.0;
    for (float& v : plane) {
        const double rounded = std::round((0.01 + steps * step * numbers.normal()) / step) * step;
        v = static_cast<float>(rounded);
        sum += rounded - 0.01;
        squares += (rounded - 0.01) * (rounded - 0.01);
    }
    const double n = static_cast<double>(plane.size());
    return {plane, square, std::sqrt(squares / n - (sum / n) * (sum / n))};
}

/// Gaussian noise of 0.01 with the given fraction of pixels at 0.9.
Case hot(double fraction) {
    Case c = gaussian(square, 0.01, 5);
    Numbers numbers(6);
    for (float& v : c.plane) {
        if (numbers.uniform() < fraction) {
            v = 0.9F;
        }
    }
    return c;
}

/// 3000 stars on 512 x 512 pixels, of 0.02 to 20 in flux, with noise of 0.002.
Case dense_stars() {
    std::vector<double> truth(square.count(), 0.05);
    add_stars(truth, square, 3000, 0.02, 20.0, 1.5, 7);
    return {with_gaussian(truth, 0.002, 8), square, 0.002};
}

/// Nebulosity of up to 0.05 with 1500 stars and noise of 0.002.
Case nebula_and_stars() {
    std::vector<double> truth = nebula(square, 0.05, 9);
    for (double& v : truth) {
        v += 0.02;
    }
    add_stars(truth, square, 1500, 0.02, 20.0, 1.5, 10);
    return {with_gaussian(truth, 0.002, 11), square, 0.002};
}

NoiseEstimate estimate(const Case& c, const ExecutionContext& context = {},
                       std::size_t exact_up_to = starbench::detail::noise_exact_samples) {
    return estimate_noise_support(c.plane, c.size, {}, context, exact_up_to);
}

/// The first-layer MAD of all samples (estimate_noise).
double first_layer_mad(std::span<const float> plane, PlaneSize size,
                       const std::vector<std::uint8_t>& usable) {
    std::vector<float> coarser(size.count());
    std::vector<float> scratch(size.count());
    std::vector<float> denominators;
    starbench::detail::smooth_plane(plane, coarser, size, starbench::detail::starlet_kernel(0),
                                    usable, denominators, {});
    return starbench::detail::estimate_noise(plane, coarser, usable, scratch, {});
}

std::vector<double> as_double(std::span<const float> plane) { return {plane.begin(), plane.end()}; }

} // namespace

TEST_CASE("The noise estimate finds the noise of known planes", "[noise_estimate]") {
    struct Expected {
        std::string name;
        Case c;
        double tolerance;
    };
    // Tolerances are about twice the error measured, which the first-layer MAD exceeds on all
    // but the Gaussian and Poisson planes: there it is 25 % high on uniform noise, 23 % and 50 %
    // low on the quantised planes, 22 % high with 1 % hot pixels, 80 % high on the dense star
    // field and 30 % high on the nebula with stars.
    const std::vector<Expected> cases{
        {"Gaussian", gaussian(), 0.005},
        {"Poisson, 20 electrons", poisson(), 0.01},
        {"uniform", uniform(), 0.03},
        {"quantised, 0.5 of a step", quantised(0.5), 0.02},
        {"quantised, 0.3 of a step", quantised(0.3), 0.03},
        {"0.1 % hot pixels", hot(0.001), 0.01},
        {"1 % hot pixels", hot(0.01), 0.01},
        {"dense star field", dense_stars(), 0.06},
        {"nebula with stars", nebula_and_stars(), 0.03},
    };
    for (const Expected& e : cases) {
        CAPTURE(e.name);
        const NoiseEstimate result = estimate(e.c);
        CAPTURE(result.sigma / e.c.truth - 1.0, result.layers, result.kept, result.usable);
        CHECK_THAT(result.sigma, WithinRel(e.c.truth, e.tolerance));
        CHECK(result.layers >= 2);
        CHECK(result.usable == e.c.size.count());
        CHECK(result.kept >= result.usable / 20);
    }
}

TEST_CASE("The noise estimate is unbiased on large Gaussian planes", "[noise_estimate]") {
    // 4 million samples: the standard deviation is known to 4e-4; the narrowing c_J is what
    // makes the estimate right to that.
    const Case c = gaussian({2048, 2048}, 0.003, 12);
    const NoiseEstimate result = estimate(c);
    CHECK(result.layers == 4);
    CHECK_THAT(result.sigma, WithinRel(0.003, 0.0015));
    // About 1.03 percent of white noise is significant in one of four layers.
    CHECK_THAT(static_cast<double>(result.kept) / static_cast<double>(result.usable),
               WithinAbs(0.9897, 0.001));
}

TEST_CASE("The noise estimate falls back to fewer layers and to the first-layer MAD",
          "[noise_estimate]") {
    SECTION("A star field that the support of four layers covers") {
        const NoiseEstimate result = estimate(dense_stars());
        CHECK(result.layers < 4);
        CHECK(result.layers >= 2);
    }
    SECTION("A tenth of the pixels hot: no number of layers leaves enough") {
        const Case c = hot(0.1);
        const NoiseEstimate result = estimate(c);
        CHECK(result.layers == 0);
        CHECK(result.kept == 0);
        CHECK(result.sigma == first_layer_mad(c.plane, c.size, {}));
    }
}

TEST_CASE("The noise estimate of degenerate planes", "[noise_estimate]") {
    SECTION("No samples") {
        const NoiseEstimate result = estimate_noise_support({}, {0, 0}, {}, {});
        CHECK(result.sigma == 0.0);
        CHECK(result.usable == 0);
    }
    SECTION("All zero and constant: no noise") {
        for (const float value : {0.0F, 0.3F}) {
            const std::vector<float> plane(300 * 200, value);
            const NoiseEstimate result = estimate_noise_support(plane, {300, 200}, {}, {});
            CHECK(result.sigma == 0.0);
            CHECK(result.layers == 0);
        }
    }
    SECTION("A constant plane with one bright pixel: no noise") {
        std::vector<float> plane(300 * 200, 0.3F);
        plane[150 * 300 + 100] = 1.0F;
        CHECK(estimate_noise_support(plane, {300, 200}, {}, {}).sigma == 0.0);
    }
    SECTION("Tiny planes") {
        for (const PlaneSize size : {PlaneSize{1, 1}, PlaneSize{2, 3}, PlaneSize{5, 1},
                                     PlaneSize{7, 7}, PlaneSize{1, 300}, PlaneSize{40, 3}}) {
            CAPTURE(size.width, size.height);
            const Case c = gaussian(size, 0.01, 13);
            const NoiseEstimate result = estimate(c);
            CHECK(std::isfinite(result.sigma));
            CHECK(result.sigma >= 0.0);
            CHECK(result.sigma < 0.05);
            CHECK(result.usable == size.count());
        }
    }
    SECTION("A plane of structure without noise: smooth, no level of noise to find") {
        std::vector<double> truth(256 * 256, 0.1);
        add_stars(truth, {256, 256}, 400, 0.5, 20.0, 2.0, 14);
        std::vector<float> plane(truth.size());
        std::transform(truth.begin(), truth.end(), plane.begin(),
                       [](double v) { return static_cast<float>(v); });
        const NoiseEstimate result = estimate_noise_support(plane, {256, 256}, {}, {});
        CHECK(std::isfinite(result.sigma));
        // Without noise the crossing is a level that the stars' own wings set; the estimate
        // claims no more noise than the first-layer MAD does.
        CHECK(result.sigma >= 0.0);
        CHECK(result.sigma <= first_layer_mad(plane, {256, 256}, {}));
    }
    SECTION("Every sample unusable") {
        const std::vector<float> plane(100 * 100, std::numeric_limits<float>::quiet_NaN());
        const std::vector<std::uint8_t> none(plane.size(), 0);
        const NoiseEstimate result = estimate_noise_support(plane, {100, 100}, none, {});
        CHECK(result.sigma == 0.0);
        CHECK(result.usable == 0);
    }
    SECTION("Sizes that do not fit") {
        const std::vector<float> plane(10);
        CHECK_THROWS(estimate_noise_support(plane, {3, 3}, {}, {}));
        const std::vector<std::uint8_t> mask(9);
        CHECK_THROWS(estimate_noise_support(plane, {5, 2}, mask, {}));
    }
}

TEST_CASE("The noise estimate leaves out unusable samples", "[noise_estimate]") {
    SECTION("Holes of NaN and infinities") {
        for (const PlaneSize size : {square, PlaneSize{1200, 1000}}) {
            CAPTURE(size.width);
            Case c = gaussian(size, 0.01, 15);
            std::vector<std::uint8_t> usable(c.plane.size(), 1);
            for (std::size_t i = 0; i < c.plane.size(); i += 1009) {
                c.plane[i] = i % 2 == 0 ? std::numeric_limits<float>::quiet_NaN()
                                        : std::numeric_limits<float>::infinity();
                usable[i] = 0;
            }
            // A border of NaN, as registration leaves.
            for (std::size_t y = 0; y < size.height; ++y) {
                for (std::size_t x = 0; x < 20; ++x) {
                    c.plane[y * size.width + x] = std::numeric_limits<float>::quiet_NaN();
                    usable[y * size.width + x] = 0;
                }
            }
            const NoiseEstimate result = estimate_noise_support(c.plane, size, usable, {});
            CHECK_THAT(result.sigma, WithinRel(0.01, 0.01));
            CHECK(result.layers == 4);
            const auto count =
                static_cast<std::size_t>(std::count(usable.begin(), usable.end(), 1));
            CHECK(result.usable == count);
        }
    }
    SECTION("A selection: the noise of the selected half") {
        const PlaneSize size{600, 400};
        Numbers numbers(16);
        std::vector<float> plane(size.count());
        std::vector<std::uint8_t> left(size.count());
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const bool in = x < size.width / 2;
                plane[y * size.width + x] =
                    static_cast<float>(0.2 + (in ? 0.01 : 0.03) * numbers.normal());
                left[y * size.width + x] = in ? 1 : 0;
            }
        }
        const NoiseEstimate result = estimate_noise_support(plane, size, left, {});
        CHECK_THAT(result.sigma, WithinRel(0.01, 0.015));
        CHECK(result.usable == size.count() / 2);
    }
}

TEST_CASE("The noise estimate does not depend on the number of threads", "[noise_estimate]") {
    // Exact search (a small plane) and search on the bins (above noise_exact_samples), with and
    // without unusable samples.
    for (const PlaneSize size : {PlaneSize{300, 200}, PlaneSize{1100, 1000}}) {
        for (const bool holes : {false, true}) {
            CAPTURE(size.width, holes);
            std::vector<double> truth(size.count(), 0.05);
            add_stars(truth, size, size.count() / 200, 0.02, 20.0, 1.5, 17);
            std::vector<float> plane = with_gaussian(truth, 0.002, 18);
            std::vector<std::uint8_t> usable;
            if (holes) {
                usable.assign(plane.size(), 1);
                for (std::size_t i = 7; i < plane.size(); i += 1013) {
                    plane[i] = std::numeric_limits<float>::quiet_NaN();
                    usable[i] = 0;
                }
            }
            ExecutionContext one;
            one.thread_limit = 1;
            const NoiseEstimate first = estimate_noise_support(plane, size, usable, one);
            CHECK(first.layers >= 2);
            for (const unsigned threads : {2U, 3U, 7U, 0U}) {
                ExecutionContext context;
                context.thread_limit = threads;
                const NoiseEstimate other = estimate_noise_support(plane, size, usable, context);
                CHECK(std::bit_cast<std::uint64_t>(other.sigma) ==
                      std::bit_cast<std::uint64_t>(first.sigma));
                CHECK(other.layers == first.layers);
                CHECK(other.kept == first.kept);
            }
        }
    }
}

TEST_CASE("A workspace kept over many planes gives every estimate's bits and does not grow",
          "[noise_estimate]") {
    // Planes one after the other as the frame processes measure them: of two sizes (the exact
    // search and the bins with the lattice), with and without unusable samples, so that the
    // memory a plane leaves behind is used by planes unlike it.
    starbench::detail::NoiseWorkspace workspace;
    std::size_t held = 0;
    for (int round = 0; round < 3; ++round) {
        unsigned seed = 40;
        for (const PlaneSize size : {PlaneSize{1100, 1000}, PlaneSize{300, 200}}) {
            for (const bool holes : {true, false}) {
                CAPTURE(round, size.width, holes);
                std::vector<double> truth(size.count(), 0.05);
                add_stars(truth, size, size.count() / 200, 0.02, 20.0, 1.5, ++seed);
                std::vector<float> plane = with_gaussian(truth, 0.002, ++seed);
                std::vector<std::uint8_t> usable;
                if (holes) {
                    usable.assign(plane.size(), 1);
                    for (std::size_t i = 11; i < plane.size(); i += 997) {
                        plane[i] = std::numeric_limits<float>::quiet_NaN();
                        usable[i] = 0;
                    }
                }
                for (const unsigned threads : {1U, 3U, 0U}) {
                    ExecutionContext context;
                    context.thread_limit = threads;
                    const NoiseEstimate alone =
                        estimate_noise_support(plane, size, usable, context);
                    const NoiseEstimate kept =
                        estimate_noise_support(plane, size, usable, context,
                                               starbench::detail::noise_exact_samples, &workspace);
                    CHECK(std::bit_cast<std::uint64_t>(kept.sigma) ==
                          std::bit_cast<std::uint64_t>(alone.sigma));
                    CHECK(kept.layers == alone.layers);
                    CHECK(kept.kept == alone.kept);
                    CHECK(std::bit_cast<std::uint64_t>(starbench::detail::noise_sigma(
                              plane, size, usable, context, &workspace)) ==
                          std::bit_cast<std::uint64_t>(alone.sigma));
                }
            }
        }
        // The first round made all the memory the estimates need; the others reuse it.
        CHECK(workspace.bytes() > 0);
        if (round == 0) {
            held = workspace.bytes();
        } else {
            CHECK(workspace.bytes() == held);
        }
    }
}

namespace {

/// A plane of a sky level with stars and noise, from std::mt19937 by arithmetic alone (no function
/// of the mathematical library), so that its bits are the same on every system: the noise the sum
/// of twelve uniform numbers less 6, the stars bumps of (1 - r^2 / 16)^2 within 4 pixels.
std::vector<float> portable_plane(PlaneSize size, unsigned seed) {
    std::mt19937 generator(seed);
    const auto uniform = [&] { return (static_cast<double>(generator()) + 0.5) / 4294967296.0; };
    std::vector<double> values(size.count(), 0.1);
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    const auto height = static_cast<std::ptrdiff_t>(size.height);
    for (std::size_t star = 0; star < size.count() / 500; ++star) {
        const double x = uniform() * static_cast<double>(size.width);
        const double y = uniform() * static_cast<double>(size.height);
        const double peak = 0.01 + 0.5 * uniform() * uniform();
        for (std::ptrdiff_t dy = -4; dy <= 4; ++dy) {
            for (std::ptrdiff_t dx = -4; dx <= 4; ++dx) {
                const std::ptrdiff_t px = static_cast<std::ptrdiff_t>(x) + dx;
                const std::ptrdiff_t py = static_cast<std::ptrdiff_t>(y) + dy;
                if (px < 0 || py < 0 || px >= width || py >= height) {
                    continue;
                }
                const double ex = static_cast<double>(px) - x;
                const double ey = static_cast<double>(py) - y;
                const double fall = 1.0 - (ex * ex + ey * ey) / 16.0;
                if (fall > 0.0) {
                    values[static_cast<std::size_t>(py * width + px)] += peak * fall * fall;
                }
            }
        }
    }
    std::vector<float> plane(size.count());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        double sum = 0.0;
        for (int k = 0; k < 12; ++k) {
            sum += uniform();
        }
        plane[i] = static_cast<float>(values[i] + 0.003 * (sum - 6.0));
    }
    return plane;
}

} // namespace

TEST_CASE("The noise estimate keeps its bits", "[noise_estimate]") {
    // The estimate as it was before its tiles went to per-thread workers and its bins became
    // one array (measured then, on these planes): exact search and search on the bins, with and
    // without unusable samples, with any number of threads.
    struct Expected {
        PlaneSize size;
        bool holes;
        double sigma;
        std::size_t layers;
        std::size_t kept;
    };
    const std::vector<Expected> cases{
        {{300, 200}, false, 0x1.8e8987fc76381p-9, 4, 4287},
        {{300, 200}, true, 0x1.8b61beb780bb1p-9, 3, 25929},
        {{1100, 1000}, false, 0x1.8a6d17aad2529p-9, 4, 89186},
        {{1100, 1000}, true, 0x1.8b66176d841f3p-9, 4, 89732},
        {{2500, 1700}, false, 0x1.8a4a6cab78434p-9, 4, 314076},
        {{2500, 1700}, true, 0x1.8af1e03ea7f1p-9, 4, 315609},
    };
    for (const Expected& expected : cases) {
        CAPTURE(expected.size.width, expected.holes);
        std::vector<float> plane = portable_plane(
            expected.size, static_cast<unsigned>(expected.size.width + (expected.holes ? 1 : 0)));
        std::vector<std::uint8_t> usable;
        if (expected.holes) {
            usable.assign(plane.size(), 1);
            for (std::size_t i = 5; i < plane.size(); i += 1009) {
                plane[i] = std::numeric_limits<float>::quiet_NaN();
                usable[i] = 0;
            }
        }
        for (const unsigned threads : {1U, 5U, 0U}) {
            CAPTURE(threads);
            ExecutionContext context;
            context.thread_limit = threads;
            const NoiseEstimate result =
                estimate_noise_support(plane, expected.size, usable, context);
            CHECK(std::bit_cast<std::uint64_t>(result.sigma) ==
                  std::bit_cast<std::uint64_t>(expected.sigma));
            CHECK(result.layers == expected.layers);
            CHECK(result.kept == expected.kept);
        }
    }
}

TEST_CASE("The search on the bins agrees with the exact search", "[noise_estimate]") {
    // Above noise_exact_samples the search ends on the bins; it places the cut to 1/128 of the
    // seed and counts the bin at the cut in proportion. Measured: within 3e-5 of the exact
    // search on these planes.
    const PlaneSize size{1100, 1000};
    std::vector<double> stars(size.count(), 0.05);
    add_stars(stars, size, 6000, 0.02, 20.0, 1.5, 19);
    std::vector<double> flat(size.count(), 0.2);
    for (const auto& [name, plane] :
         {std::pair{std::string("Gaussian"), with_gaussian(flat, 0.01, 20)},
          std::pair{std::string("stars"), with_gaussian(stars, 0.002, 21)}}) {
        CAPTURE(name);
        const NoiseEstimate binned = estimate_noise_support(plane, size, {}, {});
        const NoiseEstimate exact =
            estimate_noise_support(plane, size, {}, {}, std::numeric_limits<std::size_t>::max());
        CHECK(binned.layers == exact.layers);
        CHECK_THAT(binned.sigma, WithinRel(exact.sigma, 2e-4));
    }
}

TEST_CASE("The noise estimate matches the reference computation", "[noise_estimate]") {
    // Single against double precision: the details of samples near 0.1 to 5 in floats are off
    // by up to about 1e-5 of the noise, which moves the cut and the crossing by as much.
    const starbench::test::Size size{96, 80};
    for (const unsigned seed : {22U, 23U, 24U}) {
        for (const bool holes : {false, true}) {
            CAPTURE(seed, holes);
            std::vector<double> truth(size.count(), 0.1);
            add_stars(truth, {size.width, size.height}, 40 * (seed - 21), 0.05, 5.0, 1.3, seed);
            const std::vector<float> noisy = with_gaussian(truth, 0.01, seed + 100);
            std::vector<std::uint8_t> usable;
            std::vector<float> plane = noisy;
            if (holes) {
                usable.assign(plane.size(), 1);
                for (std::size_t i = 3; i < plane.size(); i += 97) {
                    plane[i] = std::numeric_limits<float>::quiet_NaN();
                    usable[i] = 0;
                }
            }
            std::size_t layers = 0;
            const double expected =
                starbench::test::reference_support_noise(as_double(noisy), size, usable, &layers);
            const NoiseEstimate result =
                estimate_noise_support(plane, {size.width, size.height}, usable, {});
            CHECK(result.layers == layers);
            CHECK_THAT(result.sigma, WithinRel(expected, 1e-4));
        }
    }
}
