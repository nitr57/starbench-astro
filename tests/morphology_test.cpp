// SPDX-License-Identifier: GPL-3.0-or-later

// Morphology on one plane (multiscale/morphology.h) against brute force: the maximum and
// minimum over a disk, connected parts against a flood fill, the nearest pixels of a set; and
// the process morphological_filter, built on them, against the same brute force.

#include "multiscale/morphology.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::PlaneSize;

namespace {

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// Uniform random samples in -1..1.
std::vector<float> random_plane(std::size_t count, unsigned seed) {
    std::vector<float> plane(count);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(-1.0F, 1.0F);
    for (float& sample : plane) {
        sample = distribution(generator);
    }
    return plane;
}

/// A random set of pixels: each pixel is in it with the given probability.
std::vector<std::uint8_t> random_set(std::size_t count, double probability, unsigned seed) {
    std::vector<std::uint8_t> set(count);
    std::mt19937 generator(seed);
    std::bernoulli_distribution distribution(probability);
    for (std::uint8_t& member : set) {
        member = distribution(generator) ? 1 : 0;
    }
    return set;
}

/// The largest or smallest usable sample at offsets dx^2 + dy^2 <= radius^2 inside the plane,
/// by looking at every offset; unusable samples keep their values.
std::vector<float> brute_disk_extreme(std::span<const float> source, PlaneSize size, double radius,
                                      bool maximum, std::span<const std::uint8_t> usable) {
    std::vector<float> target(source.begin(), source.end());
    if (radius < 1.0) {
        return target;
    }
    const auto reach = static_cast<std::ptrdiff_t>(std::floor(radius));
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    const auto height = static_cast<std::ptrdiff_t>(size.height);
    const auto is_usable = [&](std::ptrdiff_t index) {
        return usable.empty() || usable[static_cast<std::size_t>(index)] != 0;
    };
    for (std::ptrdiff_t y = 0; y < height; ++y) {
        for (std::ptrdiff_t x = 0; x < width; ++x) {
            if (!is_usable(y * width + x)) {
                continue;
            }
            float best = source[static_cast<std::size_t>(y * width + x)];
            for (std::ptrdiff_t dy = -reach; dy <= reach; ++dy) {
                for (std::ptrdiff_t dx = -reach; dx <= reach; ++dx) {
                    const auto distance = static_cast<double>(dx * dx + dy * dy);
                    const std::ptrdiff_t nx = x + dx;
                    const std::ptrdiff_t ny = y + dy;
                    if (distance > radius * radius || nx < 0 || ny < 0 || nx >= width ||
                        ny >= height || !is_usable(ny * width + nx)) {
                        continue;
                    }
                    const float sample = source[static_cast<std::size_t>(ny * width + nx)];
                    best = maximum ? std::max(best, sample) : std::min(best, sample);
                }
            }
            target[static_cast<std::size_t>(y * width + x)] = best;
        }
    }
    return target;
}

/// Connected parts by a flood fill from each unlabelled pixel of the set, in rows from the top.
std::pair<std::vector<std::uint32_t>, std::size_t>
flood_fill_parts(std::span<const std::uint8_t> set, PlaneSize size) {
    std::vector<std::uint32_t> labels(set.size(), 0);
    std::uint32_t count = 0;
    const auto width = static_cast<std::ptrdiff_t>(size.width);
    const auto height = static_cast<std::ptrdiff_t>(size.height);
    for (std::size_t start = 0; start < set.size(); ++start) {
        if (set[start] == 0 || labels[start] != 0) {
            continue;
        }
        ++count;
        std::deque<std::size_t> queue{start};
        labels[start] = count;
        while (!queue.empty()) {
            const std::size_t at = queue.front();
            queue.pop_front();
            const auto x = static_cast<std::ptrdiff_t>(at % size.width);
            const auto y = static_cast<std::ptrdiff_t>(at / size.width);
            for (std::ptrdiff_t dy = -1; dy <= 1; ++dy) {
                for (std::ptrdiff_t dx = -1; dx <= 1; ++dx) {
                    const std::ptrdiff_t nx = x + dx;
                    const std::ptrdiff_t ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height) {
                        continue;
                    }
                    const auto next = static_cast<std::size_t>(ny * width + nx);
                    if (set[next] != 0 && labels[next] == 0) {
                        labels[next] = count;
                        queue.push_back(next);
                    }
                }
            }
        }
    }
    return {labels, count};
}

double squared_distance(std::size_t a, std::size_t b, std::size_t width) {
    const double dx = static_cast<double>(a % width) - static_cast<double>(b % width);
    const double dy = static_cast<double>(a / width) - static_cast<double>(b / width);
    return dx * dx + dy * dy;
}

const Process& morphological_filter() {
    const Process* process = starbench::find_process("morphological_filter");
    REQUIRE(process != nullptr);
    return *process;
}

} // namespace

TEST_CASE("the maximum and minimum over a disk equal brute force", "[morphology]") {
    struct Case {
        std::size_t width;
        std::size_t height;
    };
    for (const Case c : {Case{37, 29}, Case{1, 23}, Case{31, 1}, Case{6, 5}}) {
        const PlaneSize size{.width = c.width, .height = c.height};
        const std::vector<float> source = random_plane(size.count(), 3);
        // Unusable samples hold NaN, infinities and ordinary values: none takes part.
        std::vector<std::uint8_t> usable = random_set(size.count(), 0.85, 4);
        std::vector<float> marked = source;
        for (std::size_t i = 0; i < marked.size(); ++i) {
            if (usable[i] == 0) {
                const std::size_t kind = i % 4;
                marked[i] = kind == 0   ? std::numeric_limits<float>::quiet_NaN()
                            : kind == 1 ? std::numeric_limits<float>::infinity()
                            : kind == 2 ? -std::numeric_limits<float>::infinity()
                                        : 5.0F;
            }
        }
        for (const double radius :
             {0.0, 0.5, 0.99, 1.0, 1.4, 1.5, 2.0, 2.5, 2.9, 3.0, 3.7, 6.0, 12.3, 50.0}) {
            for (const bool maximum : {true, false}) {
                for (const bool with_mask : {false, true}) {
                    CAPTURE(c.width, c.height, radius, maximum, with_mask);
                    const std::span<const std::uint8_t> mask =
                        with_mask ? std::span<const std::uint8_t>(usable)
                                  : std::span<const std::uint8_t>();
                    const std::vector<float>& input = with_mask ? marked : source;
                    const std::vector<float> expected =
                        brute_disk_extreme(input, size, radius, maximum, mask);
                    for (const unsigned threads : {1U, 0U}) {
                        ExecutionContext context;
                        context.thread_limit = threads;
                        std::vector<float> target(size.count(), -7.0F);
                        starbench::detail::disk_extreme(input, target, size, radius, maximum, mask,
                                                        context);
                        for (std::size_t i = 0; i < target.size(); ++i) {
                            CAPTURE(threads, i);
                            REQUIRE(same_bits(target[i], expected[i]));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("connected parts equal a flood fill and are numbered in rows", "[morphology]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        double probability;
    };
    unsigned seed = 10;
    for (const Case c :
         {Case{41, 33, 0.0}, Case{41, 33, 0.2}, Case{41, 33, 0.45}, Case{41, 33, 0.6},
          Case{41, 33, 1.0}, Case{1, 50, 0.5}, Case{50, 1, 0.5}, Case{200, 150, 0.4}}) {
        CAPTURE(c.width, c.height, c.probability);
        const PlaneSize size{.width = c.width, .height = c.height};
        const std::vector<std::uint8_t> set = random_set(size.count(), c.probability, ++seed);
        const auto [expected, expected_count] = flood_fill_parts(set, size);
        std::vector<std::uint32_t> labels;
        const std::size_t count =
            starbench::detail::connected_parts(set, size, labels, ExecutionContext{});
        CHECK(count == expected_count);
        CHECK(labels == expected);
    }

    // Shapes whose pixels are joined only in rows further down (a U, a cup, a spiral) and shapes
    // connected only through corners (a V and a zigzag).
    const std::vector<std::string> rows{
        "#...#.#.....#", //
        "#...#..#...#.", //
        "#...#...#.#..", //
        "#####....#...", //
        ".............", //
        "##.##.#######", //
        ".#.#..#.....#", //
        ".###..#.###.#", //
        "......#.#.#.#", //
        "......#...#.#", //
        "......#####.#", //
        ".#..........#", //
        "#.#.#########", //
    };
    const PlaneSize size{.width = rows[0].size(), .height = rows.size()};
    std::vector<std::uint8_t> set;
    for (const std::string& row : rows) {
        for (const char cell : row) {
            set.push_back(cell == '#' ? 1 : 0);
        }
    }
    const auto [expected, expected_count] = flood_fill_parts(set, size);
    std::vector<std::uint32_t> labels;
    CHECK(starbench::detail::connected_parts(set, size, labels, ExecutionContext{}) ==
          expected_count);
    CHECK(labels == expected);
    // The U, the V of diagonal steps, the cup below the U, the spiral with the line below it,
    // and the zigzag at the bottom left.
    CHECK(expected_count == 5);
}

TEST_CASE("the nearest pixels of a set equal brute force", "[morphology]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        double probability;
    };
    unsigned seed = 30;
    for (const Case c : {Case{43, 31, 0.002}, Case{43, 31, 0.02}, Case{43, 31, 0.3},
                         Case{43, 31, 1.0}, Case{1, 40, 0.1}, Case{40, 1, 0.1}}) {
        CAPTURE(c.width, c.height, c.probability);
        const PlaneSize size{.width = c.width, .height = c.height};
        std::vector<std::uint8_t> set = random_set(size.count(), c.probability, ++seed);
        // At least one pixel, in a corner, so that the distances are finite.
        set[size.count() - 1] = 1;
        for (const unsigned threads : {1U, 0U}) {
            ExecutionContext context;
            context.thread_limit = threads;
            const auto nearest = starbench::detail::nearest_set_pixels(set, size, context);
            REQUIRE(nearest.squared_distance.size() == size.count());
            REQUIRE(nearest.nearest.size() == size.count());
            for (std::size_t i = 0; i < size.count(); ++i) {
                double best = std::numeric_limits<double>::infinity();
                for (std::size_t j = 0; j < size.count(); ++j) {
                    if (set[j] != 0) {
                        best = std::min(best, squared_distance(i, j, size.width));
                    }
                }
                CAPTURE(threads, i);
                REQUIRE(static_cast<double>(nearest.squared_distance[i]) == best);
                const std::uint32_t found = nearest.nearest[i];
                REQUIRE(found < size.count());
                REQUIRE(set[found] != 0);
                REQUIRE(squared_distance(i, found, size.width) == best);
                if (set[i] != 0) {
                    REQUIRE(found == i);
                }
            }
        }
    }

    // An empty set: every distance is infinite and every pixel its own.
    const PlaneSize size{.width = 9, .height = 7};
    const std::vector<std::uint8_t> empty(size.count(), 0);
    const auto nearest = starbench::detail::nearest_set_pixels(empty, size, ExecutionContext{});
    for (std::size_t i = 0; i < size.count(); ++i) {
        CHECK(std::isinf(nearest.squared_distance[i]));
        CHECK(nearest.nearest[i] == i);
    }
}

TEST_CASE("the nearest pixel can be more than 65535 rows away", "[morphology]") {
    const PlaneSize size{.width = 1, .height = 131074};
    std::vector<std::uint8_t> set(size.count(), 0);
    set.front() = set.back() = 1;
    const auto nearest = starbench::detail::nearest_set_pixels(set, size, ExecutionContext{});
    // Both squared distances exceed the range of a 32-bit index.
    CHECK(nearest.nearest[65537] == size.count() - 1);
    CHECK(nearest.squared_distance[65537] == 65536.0F * 65536.0F);

    const PlaneSize pair{.width = 2, .height = 65539};
    set.assign(pair.count(), 0);
    set[0] = set[3] = 1;
    const auto across = starbench::detail::nearest_set_pixels(set, pair, ExecutionContext{});
    CHECK(across.nearest[pair.count() - 2] == 3);
    CHECK(across.squared_distance.back() == 65537.0F * 65537.0F);
}

TEST_CASE("morphological_filter declares its parameters", "[morphological_filter]") {
    const auto& declaration = morphological_filter().declaration();
    CHECK(declaration.label == "Morphological Filter");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK_FALSE(declaration.makes_selection);
    const ParameterSet defaults = morphological_filter().default_parameters();
    CHECK(defaults.choice("operation") == "dilate");
    CHECK(defaults.real("radius") == 2.0);
    ParameterSet set = defaults;
    CHECK_THROWS_AS(set.set("radius", 0.4), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("radius", 101.0), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("operation", std::string("median")), starbench::ParameterError);
}

TEST_CASE("morphological_filter equals brute force and keeps special values",
          "[morphological_filter]") {
    constexpr std::size_t width = 29;
    constexpr std::size_t height = 23;
    Image image = starbench::test::varied_image(width, height, 3, 5);
    starbench::test::add_special_values(image, 5);
    const PlaneSize size{.width = width, .height = height};
    for (const char* operation : {"dilate", "erode", "open", "close"}) {
        for (const double radius : {0.5, 1.0, 2.0, 3.5, 40.0}) {
            CAPTURE(operation, radius);
            ParameterSet parameters = morphological_filter().default_parameters();
            parameters.set("operation", std::string(operation));
            parameters.set("radius", radius);
            Image result = image;
            morphological_filter().apply(result, parameters);
            REQUIRE(result.channels() == 3);
            CHECK(result.metadata() == image.metadata());
            const std::string name = operation;
            const bool first_maximum = name == "dilate" || name == "close";
            const bool two_passes = name == "open" || name == "close";
            for (std::size_t c = 0; c < 3; ++c) {
                const auto plane = image.plane(c);
                std::vector<std::uint8_t> usable(plane.size());
                for (std::size_t i = 0; i < plane.size(); ++i) {
                    usable[i] = std::isfinite(plane[i]) ? 1 : 0;
                }
                std::vector<float> expected =
                    brute_disk_extreme(plane, size, radius, first_maximum, usable);
                if (two_passes) {
                    expected = brute_disk_extreme(expected, size, radius, !first_maximum, usable);
                }
                const auto got = result.plane(c);
                for (std::size_t i = 0; i < plane.size(); ++i) {
                    CAPTURE(c, i);
                    REQUIRE(same_bits(got[i], expected[i]));
                    if (usable[i] == 0) {
                        REQUIRE(same_bits(got[i], plane[i]));
                    }
                }
            }
        }
    }
}
