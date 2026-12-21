// SPDX-License-Identifier: GPL-3.0-or-later

// One scale of the multiscale median transform (multiscale/median_transform.h) against a plain
// routine kept here that sorts every window, bit for bit: random planes with NaN and infinities,
// ties, signed zeros, constant planes, planes smaller than the discs, every scale up to radius 64;
// the same result with any number of threads and any memory allowed; and the properties of a
// median: a constant stays, an isolated bright sample goes at the first scale, an edge stays an
// edge.

#include "multiscale/median_transform.h"
#include "test_support.h"

#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <vector>

using starbench::ExecutionContext;
using starbench::detail::median_scale;
using starbench::detail::PlaneSize;

namespace {

bool same_bits(double a, double b) {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

/// The first sample whose bits differ, or the count if none does.
std::size_t first_difference(std::span<const double> a, std::span<const double> b) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!same_bits(a[i], b[i])) {
            return i;
        }
    }
    return a.size();
}

/// Position i of a line of n samples reflected with the edge sample repeated, period 2n.
std::size_t reflect(long i, std::size_t n) {
    const long period = 2 * static_cast<long>(n);
    long m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<long>(n) ? static_cast<std::size_t>(period - 1 - m)
                                     : static_cast<std::size_t>(m);
}

/// The median of the values, sorted as numbers with -0 below +0: the middle value or the mean of
/// the two middle values.
double plain_median(std::vector<double> values) {
    std::sort(values.begin(), values.end(), [](double a, double b) {
        return a < b || (a == b && std::signbit(a) && !std::signbit(b));
    });
    const std::size_t n = values.size();
    if (n % 2 == 1) {
        return values[n / 2];
    }
    return (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

/// The scale at one sample as the definition reads: its two windows gathered and sorted.
double plain_sample(const std::vector<double>& plane, PlaneSize size, long radius, std::size_t x,
                    std::size_t y) {
    const double centre = plane[y * size.width + x];
    if (!std::isfinite(centre)) {
        return centre;
    }
    const long r2 = radius * radius;
    std::vector<double> inner;
    std::vector<double> outer;
    for (long dy = -radius; dy <= radius; ++dy) {
        for (long dx = -radius; dx <= radius; ++dx) {
            const long d2 = dx * dx + dy * dy;
            if (d2 > r2 + radius) {
                continue;
            }
            const double v = plane[reflect(static_cast<long>(y) + dy, size.height) * size.width +
                                   reflect(static_cast<long>(x) + dx, size.width)];
            if (!std::isfinite(v)) {
                continue;
            }
            outer.push_back(v);
            if (d2 <= r2) {
                inner.push_back(v);
            }
        }
    }
    return (plain_median(inner) + plain_median(outer)) / 2.0;
}

/// The scale as the definition reads, window by window.
std::vector<double> plain_scale(const std::vector<double>& plane, PlaneSize size, long radius) {
    std::vector<double> result(plane.size());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            result[y * size.width + x] = plain_sample(plane, size, radius, x, y);
        }
    }
    return result;
}

std::vector<double> fast_scale(const std::vector<double>& plane, PlaneSize size, std::size_t radius,
                               std::size_t scratch_bytes = 1U << 26U, unsigned threads = 0) {
    std::vector<double> result(plane.size(), -7.0);
    ExecutionContext context;
    context.thread_limit = threads;
    median_scale(plane, size, radius, result, scratch_bytes, context);
    return result;
}

/// Random samples: uniform in 0..1, a share of them quantised to few levels (ties), signed
/// zeros, and NaN and infinities.
std::vector<double> random_plane(PlaneSize size, unsigned seed, bool special = true) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    std::vector<double> plane(size.count());
    for (double& v : plane) {
        const double kind = uniform(generator);
        v = uniform(generator);
        if (kind < 0.3) {
            v = std::floor(v * 4.0) / 4.0;
        } else if (kind < 0.33) {
            v = kind < 0.315 ? -0.0 : 0.0;
        } else if (special && kind < 0.36) {
            v = std::numeric_limits<double>::quiet_NaN();
        } else if (special && kind < 0.38) {
            v = kind < 0.37 ? std::numeric_limits<double>::infinity()
                            : -std::numeric_limits<double>::infinity();
        } else if (kind > 0.97) {
            v = -v * 1e3;
        }
    }
    return plane;
}

} // namespace

TEST_CASE("median transform: every scale is the plain median of its two discs, bit for bit",
          "[median_transform]") {
    for (const PlaneSize size : {PlaneSize{37, 23}, PlaneSize{70, 41}}) {
        const std::vector<double> plane =
            random_plane(size, static_cast<unsigned>(size.width * 31 + size.height));
        for (const std::size_t radius : {1U, 2U, 3U, 4U, 5U, 8U, 13U, 16U, 32U}) {
            INFO("size " << size.width << " x " << size.height << ", radius " << radius);
            const std::vector<double> expected =
                plain_scale(plane, size, static_cast<long>(radius));
            const std::vector<double> found = fast_scale(plane, size, radius);
            CHECK(first_difference(found, expected) == found.size());
        }
    }
    // Radius 64, wider than this plane: the reflection folds the discs over it several times.
    const PlaneSize small{29, 17};
    const std::vector<double> plane = random_plane(small, 5);
    CHECK(first_difference(fast_scale(plane, small, 64), plain_scale(plane, small, 64)) ==
          small.count());
}

TEST_CASE("median transform: large discs, whose counts gather ranks, bit for bit",
          "[median_transform]") {
    // Blocks that reach more than 2^15 values count them in runs of ranks and find the median
    // within its run by the positions of the disc. One thread takes the largest blocks, of twice
    // the radius across; eight threads with little memory share one block at a time, sorted by
    // buckets and traversed in strips. Checked at samples spread over the plane, the borders and
    // corners among them, against the plain routine, and the whole planes against each other.
    const auto check = [](PlaneSize size, std::size_t radius, unsigned seed) {
        const std::vector<double> plane = random_plane(size, seed);
        const std::vector<double> found = fast_scale(plane, size, radius, 1U << 26U, 1);
        CHECK(first_difference(fast_scale(plane, size, radius, 1U << 20U, 8), found) ==
              found.size());
        std::mt19937 generator(seed);
        std::vector<std::pair<std::size_t, std::size_t>> places{
            {0, 0}, {size.width - 1, 0}, {0, size.height - 1}, {size.width - 1, size.height - 1}};
        for (int k = 0; k < 40; ++k) {
            places.emplace_back(generator() % size.width, generator() % size.height);
        }
        for (const auto& [x, y] : places) {
            INFO("radius " << radius << " at " << x << ", " << y);
            CHECK(same_bits(found[y * size.width + x],
                            plain_sample(plane, size, static_cast<long>(radius), x, y)));
        }
    };
    check(PlaneSize{330, 260}, 64, 21);
    check(PlaneSize{330, 260}, 100, 22);
    // A disc wider than the plane: positions fold onto a place several times.
    check(PlaneSize{200, 190}, 300, 23);
}

TEST_CASE("median transform: planes smaller than the discs, single lines and samples",
          "[median_transform]") {
    for (const PlaneSize size :
         {PlaneSize{1, 1}, PlaneSize{1, 9}, PlaneSize{9, 1}, PlaneSize{2, 3}, PlaneSize{5, 4}}) {
        const std::vector<double> plane =
            random_plane(size, 40 + static_cast<unsigned>(size.count()));
        for (const std::size_t radius : {1U, 2U, 4U, 8U, 32U}) {
            INFO("size " << size.width << " x " << size.height << ", radius " << radius);
            CHECK(first_difference(fast_scale(plane, size, radius),
                                   plain_scale(plane, size, static_cast<long>(radius))) ==
                  size.count());
        }
    }
    // Nothing finite: every sample keeps its value.
    const PlaneSize size{6, 5};
    std::vector<double> plane(size.count(), std::numeric_limits<double>::quiet_NaN());
    plane[3] = std::numeric_limits<double>::infinity();
    const std::vector<double> found = fast_scale(plane, size, 2);
    CHECK(std::isnan(found[0]));
    CHECK(found[3] == std::numeric_limits<double>::infinity());
}

TEST_CASE("median transform: the same result with any number of threads and memory allowed",
          "[median_transform]") {
    const PlaneSize size{150, 97};
    const std::vector<double> plane = random_plane(size, 77);
    for (const std::size_t radius : {1U, 4U, 16U, 32U}) {
        INFO("radius " << radius);
        const std::vector<double> reference = fast_scale(plane, size, radius, 1U << 30U, 1);
        // No memory allowed (one block at a time, the smallest blocks), a little, plenty; one
        // thread and several.
        for (const std::size_t bytes :
             {std::size_t{0}, std::size_t{200000}, std::size_t{1} << 30U}) {
            for (const unsigned threads : {1U, 3U, 8U}) {
                INFO("bytes " << bytes << ", threads " << threads);
                CHECK(first_difference(fast_scale(plane, size, radius, bytes, threads),
                                       reference) == reference.size());
            }
        }
    }
    CHECK(first_difference(fast_scale(plane, size, 4), plain_scale(plane, size, 4)) ==
          size.count());
}

TEST_CASE("median transform: a bound per pixel has a floor of a block for each thread",
          "[median_transform]") {
    using starbench::detail::median_block_bytes;
    using starbench::detail::median_layout;
    using starbench::detail::median_scratch_bytes;
    constexpr std::size_t per_pixel = 16;
    // The fault the floor mends: 16 bytes per pixel of a plane of 1024 x 1024 leave the 64
    // threads at radius 64 one shared block.
    const PlaneSize small{1024, 1024};
    CHECK(median_layout(small, 64, per_pixel * small.count(), 64).shared);
    // With the floor, every thread has a block of its own, on small planes and large alike, up
    // to the largest radius of the processes that use it; the floor costs nothing where the
    // bound per pixel suffices.
    for (const PlaneSize size :
         {PlaneSize{1024, 1024}, PlaneSize{300, 200}, PlaneSize{6000, 4000}, PlaneSize{40, 30}}) {
        for (const std::size_t radius : {1U, 8U, 32U, 64U, 128U, 256U}) {
            for (const unsigned threads : {1U, 4U, 16U, 64U}) {
                INFO("plane " << size.width << " x " << size.height << ", radius " << radius
                              << ", threads " << threads);
                const std::size_t bytes = median_scratch_bytes(size, radius, per_pixel, threads);
                CHECK(bytes >= per_pixel * size.count());
                CHECK(bytes <=
                      std::max(per_pixel * size.count(), starbench::detail::most_median_floor));
                const auto layout = median_layout(size, radius, bytes, threads);
                CHECK_FALSE(layout.shared);
                CHECK(layout.workers == threads);
            }
        }
    }
    // What the floor costs per thread at the radii of the documentation (the block of a quarter
    // of the radius, its region 2.25 r across).
    CHECK(median_block_bytes(small, 64, 16) < 750000);
    CHECK(median_block_bytes(small, 128, 32) < 2500000);
    CHECK(median_block_bytes(small, 256, 64) < 8500000);
    CHECK(64 * median_block_bytes(small, 256, 64) <= starbench::detail::most_median_floor);
    // Beyond the cap the floor stops growing.
    CHECK(median_scratch_bytes(small, 256, per_pixel, 1024) ==
          starbench::detail::most_median_floor);

    // The same result, bit for bit, from a shared block and from a block per thread.
    const PlaneSize size{96, 80};
    const std::vector<double> plane = random_plane(size, 91);
    for (const std::size_t radius : {16U, 32U, 64U}) {
        INFO("radius " << radius);
        const std::size_t bound = per_pixel * size.count();
        const std::size_t floored = median_scratch_bytes(size, radius, per_pixel, 4);
        CHECK(median_layout(size, radius, bound, 4).shared);
        CHECK_FALSE(median_layout(size, radius, floored, 4).shared);
        CHECK(first_difference(fast_scale(plane, size, radius, bound, 4),
                               fast_scale(plane, size, radius, floored, 4)) == size.count());
    }
}

TEST_CASE("median transform: a constant stays, a bright sample goes, an edge stays",
          "[median_transform]") {
    const PlaneSize size{48, 40};
    // A constant plane, at every scale.
    const std::vector<double> constant(size.count(), 0.375);
    for (std::size_t scale = 0; scale < 6; ++scale) {
        const std::vector<double> found =
            fast_scale(constant, size, starbench::detail::median_scale_radius(scale));
        CHECK(std::all_of(found.begin(), found.end(), [](double v) { return v == 0.375; }));
    }
    // An isolated bright sample on a sky with noise disappears at the first scale: the sky
    // outnumbers it in both discs.
    std::vector<double> sky(size.count());
    std::mt19937 generator(9);
    std::uniform_real_distribution<double> noise(0.1, 0.11);
    for (double& v : sky) {
        v = noise(generator);
    }
    sky[20 * size.width + 17] = 1.0;
    const std::vector<double> smoothed = fast_scale(sky, size, 1);
    CHECK(smoothed[20 * size.width + 17] < 0.11);
    CHECK(*std::max_element(smoothed.begin(), smoothed.end()) < 0.11);
    // A straight edge, upright and level, further from the borders than the radius (closer, the
    // reflection folds the other side into the discs): every scale gives it back unchanged.
    const PlaneSize wide{140, 130};
    std::vector<double> upright(wide.count());
    std::vector<double> level(wide.count());
    for (std::size_t i = 0; i < wide.count(); ++i) {
        upright[i] = i % wide.width < 70 ? 0.2 : 0.9;
        level[i] = i / wide.width < 65 ? 0.2 : 0.9;
    }
    for (std::size_t scale = 0; scale < 6; ++scale) {
        const std::size_t radius = starbench::detail::median_scale_radius(scale);
        INFO("radius " << radius);
        CHECK(first_difference(fast_scale(upright, wide, radius), upright) == wide.count());
        CHECK(first_difference(fast_scale(level, wide, radius), level) == wide.count());
    }
}

TEST_CASE("median transform: stops when cancelled and refuses radius 0", "[median_transform]") {
    const PlaneSize size{64, 64};
    const std::vector<double> plane = random_plane(size, 3);
    std::vector<double> target(size.count());
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(median_scale(plane, size, 8, target, 1U << 20U, context),
                    starbench::ProcessCancelled);
    CHECK_THROWS_AS(median_scale(plane, size, 0, target, 1U << 20U, ExecutionContext{}),
                    std::invalid_argument);
}
