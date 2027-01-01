// SPDX-License-Identifier: GPL-3.0-or-later

// Sources in a row across the image (engine/src/stars/source_rows.h).

#include "stars/source_rows.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>
#include <vector>

using starbench::detail::SourcePlace;
using starbench::detail::sources_in_rows;

namespace {

constexpr double width = 3000.0;
constexpr double height = 2000.0;
constexpr double distance = 1.6;

/// A number from 0 to 1, the same with every standard library.
double unit(std::mt19937& random) { return static_cast<double>(random()) / 4294967296.0; }

std::vector<SourcePlace> field(std::size_t count, std::mt19937& random) {
    std::vector<SourcePlace> places;
    for (std::size_t i = 0; i < count; ++i) {
        const double x = width * unit(random);
        places.push_back({x, height * unit(random)});
    }
    return places;
}

std::size_t count_marked(const std::vector<char>& marked) {
    return static_cast<std::size_t>(std::count(marked.begin(), marked.end(), 1));
}

} // namespace

TEST_CASE("Stars spread at random are in no row", "[source_rows]") {
    std::mt19937 random(5);
    for (const std::size_t count : {0U, 1U, 5U, 30U, 300U, 3000U}) {
        for (int pattern = 0; pattern < 12; ++pattern) {
            CAPTURE(count, pattern);
            const std::vector<SourcePlace> places = field(count, random);
            const std::vector<char> marked = sources_in_rows(places, width, height, distance);
            CHECK(marked.size() == count);
            CHECK(count_marked(marked) == 0);
        }
    }
}

TEST_CASE("Sources along a line are found among the stars", "[source_rows]") {
    std::mt19937 random(7);
    const auto on_path = [](double x, double from) { return SourcePlace{x, from + 0.37 * x}; };
    for (const std::size_t stars : {40U, 400U, 4000U}) {
        for (const int rows : {1, 2}) {
            CAPTURE(stars, rows);
            // The flashes among the brightest, not all of them ahead of the stars.
            std::vector<SourcePlace> places = field(20, random);
            for (int flash = 0; flash < 18; ++flash) {
                const double x = 90.0 + 160.0 * flash;
                places.push_back(on_path(x, 500.0));
                if (rows == 2) {
                    places.push_back(on_path(x + 40.0, 530.0));
                }
            }
            const std::size_t bright = places.size();
            const std::vector<SourcePlace> fainter = field(stars, random);
            places.insert(places.end(), fainter.begin(), fainter.end());
            const std::vector<char> marked = sources_in_rows(places, width, height, distance);
            for (std::size_t i = 0; i < places.size(); ++i) {
                const auto off = [&](double from) {
                    return std::abs(places[i].y - from - 0.37 * places[i].x) /
                           std::hypot(1.0, 0.37);
                };
                const double nearest = rows == 2 ? std::min(off(500.0), off(530.0)) : off(500.0);
                CAPTURE(i, nearest);
                if (i >= 20 && i < bright) {
                    CHECK(marked[i] == 1);
                }
                // Nothing far from the lines; the line found may lie a little off the true one.
                if (nearest > 3.0 * distance) {
                    CHECK(marked[i] == 0);
                }
            }
        }
    }
}

TEST_CASE("A few sources in line are left alone", "[source_rows]") {
    std::mt19937 random(9);
    std::vector<SourcePlace> places;
    for (int i = 0; i < 5; ++i) {
        places.push_back({300.0 + 500.0 * i, 400.0});
    }
    const std::vector<SourcePlace> stars = field(300, random);
    places.insert(places.end(), stars.begin(), stars.end());
    CHECK(count_marked(sources_in_rows(places, width, height, distance)) == 0);
}

TEST_CASE("Clusters, galaxies and the spikes of a star are no rows", "[source_rows]") {
    std::mt19937 random(11);
    const auto gauss = [&] {
        return std::sqrt(-2.0 * std::log(1.0 - unit(random))) *
               std::cos(2.0 * std::numbers::pi * unit(random));
    };
    SECTION("a cluster, and a galaxy seen from the side") {
        for (const double thickness : {260.0, 60.0}) {
            for (int pattern = 0; pattern < 6; ++pattern) {
                CAPTURE(thickness, pattern);
                std::vector<SourcePlace> places;
                for (int i = 0; i < 1500; ++i) {
                    const double along = 260.0 * gauss();
                    const double across = thickness * gauss();
                    places.push_back(
                        {1500.0 + 0.8 * along - 0.6 * across, 1000.0 + 0.6 * along + 0.8 * across});
                }
                CHECK(count_marked(sources_in_rows(places, width, height, distance)) == 0);
            }
        }
    }
    SECTION("knots in the spikes of a star") {
        std::vector<SourcePlace> places = field(300, random);
        for (int knot = -14; knot <= 14; ++knot) {
            if (knot != 0) {
                places.insert(places.begin(), {1400.0 + 15.0 * knot, 900.0});
                places.insert(places.begin(), {1400.0, 900.0 + 15.0 * knot});
            }
        }
        CHECK(count_marked(sources_in_rows(places, width, height, distance)) == 0);
    }
}
