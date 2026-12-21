// SPDX-License-Identifier: GPL-3.0-or-later

// The measurements of the defect correction (frames/defect_statistics.h) against a plain
// implementation kept here: the difference of each pixel from the median of its valid neighbours
// (insertion sort of the neighbours, row by row from the top left), the robust spread of the
// differences over the whole plane (the values collected and selected with std::nth_element)
// and in tiles. The engine finds the two middle neighbours of most pixels with a sorting network,
// several pixels at once, and the spread of the whole plane by parallel radix selection; the
// results must have the same bits on random planes with NaN, infinities, zeros of both signs,
// subnormal numbers, huge values, many equal values and known defects, on planes of 1 x N, N x 1,
// 2 x 2 and others, on the four planes of a colour filter array, and with any number of threads.

#include "frames/defect_statistics.h"

#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <vector>

namespace {

using starbench::ExecutionContext;
using starbench::detail::DefectPlaneView;

// --- The plain implementation ------------------------------------------------------------------

double reference_median_of_few(float* values, std::size_t count) {
    for (std::size_t i = 1; i < count; ++i) {
        const float value = values[i];
        std::size_t j = i;
        for (; j > 0 && values[j - 1] > value; --j) {
            values[j] = values[j - 1];
        }
        values[j] = value;
    }
    if (count % 2 == 1) {
        return values[count / 2];
    }
    return (static_cast<double>(values[count / 2 - 1]) + static_cast<double>(values[count / 2])) /
           2.0;
}

double reference_median_in_place(std::vector<float>& values) {
    const std::size_t count = values.size();
    if (count == 0) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(count / 2);
    std::nth_element(values.begin(), middle, values.end());
    const double upper = *middle;
    if (count % 2 == 1) {
        return upper;
    }
    const double lower = *std::max_element(values.begin(), middle);
    return (lower + upper) / 2.0;
}

double reference_robust_spread(std::vector<float>& values) {
    const double centre = reference_median_in_place(values);
    if (std::isnan(centre)) {
        return centre;
    }
    double sum = 0.0;
    double squares = 0.0;
    for (float& value : values) {
        const double deviation = static_cast<double>(value) - centre;
        sum += deviation;
        squares += deviation * deviation;
        value = static_cast<float>(std::abs(deviation));
    }
    const double mad = reference_median_in_place(values);
    if (mad > 0.0) {
        return starbench::mad_to_standard_deviation * mad;
    }
    const double count = static_cast<double>(values.size());
    const double mean = sum / count;
    return std::sqrt(std::max(0.0, squares / count - mean * mean));
}

std::vector<float> reference_differences(const float* samples, const DefectPlaneView& view,
                                         const std::vector<std::uint8_t>& kinds) {
    const auto value = [&](std::size_t x, std::size_t y) { return samples[view.index(x, y)]; };
    const auto valid = [&](std::size_t x, std::size_t y) {
        return kinds[y * view.width + x] == 0 && std::isfinite(value(x, y));
    };
    std::vector<float> differences(view.size(), std::numeric_limits<float>::quiet_NaN());
    for (std::size_t y = 0; y < view.height; ++y) {
        for (std::size_t x = 0; x < view.width; ++x) {
            if (!valid(x, y)) {
                continue;
            }
            std::array<float, 8> around{};
            std::size_t count = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) {
                        continue;
                    }
                    const auto nx = static_cast<std::ptrdiff_t>(x) + dx;
                    const auto ny = static_cast<std::ptrdiff_t>(y) + dy;
                    if (nx < 0 || ny < 0 || nx >= static_cast<std::ptrdiff_t>(view.width) ||
                        ny >= static_cast<std::ptrdiff_t>(view.height)) {
                        continue;
                    }
                    if (valid(static_cast<std::size_t>(nx), static_cast<std::size_t>(ny))) {
                        around[count++] =
                            value(static_cast<std::size_t>(nx), static_cast<std::size_t>(ny));
                    }
                }
            }
            if (count < 3) {
                continue;
            }
            const double median = reference_median_of_few(around.data(), count);
            differences[y * view.width + x] =
                static_cast<float>(static_cast<double>(value(x, y)) - median);
        }
    }
    return differences;
}

double reference_whole(const std::vector<float>& differences) {
    std::vector<float> all;
    for (const float value : differences) {
        if (std::isfinite(value)) {
            all.push_back(value);
        }
    }
    return reference_robust_spread(all);
}

std::vector<double> reference_tiles(const std::vector<float>& differences, std::size_t width,
                                    std::size_t height, double whole) {
    constexpr std::size_t tile = 64;
    const std::size_t tiles_x = (width + tile - 1) / tile;
    const std::size_t tiles_y = (height + tile - 1) / tile;
    std::vector<double> sigma(tiles_x * tiles_y);
    std::vector<float> values;
    for (std::size_t ty = 0; ty < tiles_y; ++ty) {
        for (std::size_t tx = 0; tx < tiles_x; ++tx) {
            values.clear();
            for (std::size_t y = ty * tile; y < std::min(height, (ty + 1) * tile); ++y) {
                for (std::size_t x = tx * tile; x < std::min(width, (tx + 1) * tile); ++x) {
                    const float value = differences[y * width + x];
                    if (std::isfinite(value)) {
                        values.push_back(value);
                    }
                }
            }
            sigma[ty * tiles_x + tx] = values.size() < 32 ? whole : reference_robust_spread(values);
        }
    }
    return sigma;
}

// --- Random planes -----------------------------------------------------------------------------

/// What a plane's samples are drawn from.
enum class Mix {
    noise,   // Gaussian noise around 0.1, scaled
    special, // noise with NaN, infinities, zeros of both signs, subnormals and huge values
    ties,    // small whole numbers, zeros of both signs among them: many equal values
    binary,  // only 1 and 2, every pattern of the eight neighbours in turn
};

std::vector<float> random_samples(std::size_t count, Mix mix, std::mt19937& generator) {
    const auto unit = [&] {
        return static_cast<double>(generator() >> 8U) * 0x1.0p-24; // 0 to below 1
    };
    const auto gaussian = [&] {
        double sum = 0.0;
        for (int k = 0; k < 6; ++k) {
            sum += unit();
        }
        return sum - 3.0;
    };
    constexpr float subnormal = std::numeric_limits<float>::denorm_min();
    std::vector<float> samples(count);
    for (float& sample : samples) {
        const double u = unit();
        switch (mix) {
        case Mix::noise:
            sample = static_cast<float>(0.1 + 0.01 * gaussian());
            break;
        case Mix::special:
            if (u < 0.03) {
                sample = std::numeric_limits<float>::quiet_NaN();
            } else if (u < 0.04) {
                sample = std::numeric_limits<float>::infinity();
            } else if (u < 0.05) {
                sample = -std::numeric_limits<float>::infinity();
            } else if (u < 0.10) {
                sample = 0.0F;
            } else if (u < 0.15) {
                sample = -0.0F;
            } else if (u < 0.18) {
                sample = subnormal * static_cast<float>(1 + (generator() % 5));
            } else if (u < 0.21) {
                sample = -subnormal * static_cast<float>(1 + (generator() % 5));
            } else if (u < 0.23) {
                sample = std::numeric_limits<float>::max() * (generator() % 2 == 0 ? 1.0F : -1.0F);
            } else if (u < 0.25) {
                sample = 1e30F * static_cast<float>(gaussian());
            } else {
                sample = static_cast<float>(1e-3 * gaussian());
            }
            break;
        case Mix::ties: {
            const auto value = static_cast<int>(generator() % 7) - 3;
            sample = value == 0 && generator() % 2 == 0 ? -0.0F : static_cast<float>(value);
            break;
        }
        case Mix::binary:
            sample = generator() % 2 == 0 ? 1.0F : 2.0F;
            break;
        }
    }
    return samples;
}

std::vector<std::uint8_t> random_kinds(std::size_t count, double share, std::mt19937& generator) {
    std::vector<std::uint8_t> kinds(count, 0);
    for (std::uint8_t& kind : kinds) {
        if (static_cast<double>(generator()) / 4294967296.0 < share) {
            kind = static_cast<std::uint8_t>(1 + generator() % 2);
        }
    }
    return kinds;
}

bool same_bits(std::span<const float> a, std::span<const float> b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::bit_cast<std::uint32_t>(a[i]) != std::bit_cast<std::uint32_t>(b[i])) {
            return false;
        }
    }
    return true;
}

bool same_bits(double a, double b) {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

bool same_bits(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
                                              [](double u, double v) { return same_bits(u, v); });
}

ExecutionContext with_threads(unsigned threads) {
    ExecutionContext context;
    context.thread_limit = threads;
    return context;
}

/// Compares the differences, the whole spread and the tile spreads of one view with the plain
/// implementation, with 1, 3 and all threads.
void check_view(const std::vector<float>& samples, const DefectPlaneView& view,
                const std::vector<std::uint8_t>& kinds) {
    const std::vector<float> expected = reference_differences(samples.data(), view, kinds);
    const double expected_whole = reference_whole(expected);
    const std::vector<double> expected_tiles =
        reference_tiles(expected, view.width, view.height, expected_whole);
    for (const unsigned threads : {1U, 3U, 0U}) {
        const ExecutionContext context = with_threads(threads);
        const starbench::detail::DifferencePlane differences =
            starbench::detail::neighbour_differences(samples.data(), view, kinds, context);
        REQUIRE(same_bits(differences, expected));
        const double whole = starbench::detail::plane_spread(differences, context);
        REQUIRE(same_bits(whole, expected_whole));
        REQUIRE(same_bits(
            starbench::detail::tile_spreads(differences, view.width, view.height, whole, context),
            expected_tiles));
    }
}

} // namespace

TEST_CASE("neighbour differences and spreads match the plain implementation bit for bit",
          "[defects]") {
    std::mt19937 generator(20261210);
    const std::array<std::pair<std::size_t, std::size_t>, 12> sizes{{{1, 1},
                                                                     {1, 9},
                                                                     {9, 1},
                                                                     {2, 2},
                                                                     {3, 3},
                                                                     {4, 3},
                                                                     {5, 7},
                                                                     {6, 2},
                                                                     {17, 13},
                                                                     {64, 64},
                                                                     {131, 70},
                                                                     {200, 129}}};
    for (const Mix mix : {Mix::noise, Mix::special, Mix::ties, Mix::binary}) {
        for (const double share : {0.0, 0.05, 0.4}) {
            for (const auto& [width, height] : sizes) {
                CAPTURE(static_cast<int>(mix), share, width, height);
                const std::vector<float> samples = random_samples(width * height, mix, generator);
                const DefectPlaneView view{width, 0, 0, 1, width, height};
                check_view(samples, view, random_kinds(view.size(), share, generator));
            }
        }
    }
}

TEST_CASE("the four planes of a colour filter array match the plain implementation", "[defects]") {
    std::mt19937 generator(7);
    const std::array<std::pair<std::size_t, std::size_t>, 5> sizes{
        {{2, 2}, {3, 5}, {8, 8}, {67, 41}, {260, 133}}};
    for (const Mix mix : {Mix::noise, Mix::special, Mix::ties}) {
        for (const auto& [width, height] : sizes) {
            const std::vector<float> samples = random_samples(width * height, mix, generator);
            for (std::size_t y0 = 0; y0 < 2; ++y0) {
                for (std::size_t x0 = 0; x0 < 2; ++x0) {
                    CAPTURE(static_cast<int>(mix), width, height, x0, y0);
                    const DefectPlaneView view{
                        width, x0, y0, 2, (width - x0 + 1) / 2, (height - y0 + 1) / 2};
                    check_view(samples, view, random_kinds(view.size(), 0.05, generator));
                }
            }
        }
    }
}

TEST_CASE("a spread with a MAD of 0 is the standard deviation, as before", "[defects]") {
    // More than half of the differences equal: the MAD is 0 for the whole plane and the tiles.
    std::mt19937 generator(3);
    std::vector<float> differences(150 * 90, 0.25F);
    for (std::size_t i = 0; i < differences.size(); ++i) {
        const auto u = generator() % 10;
        if (u < 3) {
            differences[i] = static_cast<float>(generator() % 1000) * 1e-3F;
        } else if (u == 3) {
            differences[i] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    const double expected_whole = reference_whole(differences);
    const std::vector<double> expected_tiles =
        reference_tiles(differences, 150, 90, expected_whole);
    for (const unsigned threads : {1U, 4U}) {
        const ExecutionContext context = with_threads(threads);
        const double whole = starbench::detail::plane_spread(differences, context);
        REQUIRE(same_bits(whole, expected_whole));
        REQUIRE(same_bits(starbench::detail::tile_spreads(differences, 150, 90, whole, context),
                          expected_tiles));
    }
    // No finite difference at all.
    const std::vector<float> none(40, std::numeric_limits<float>::quiet_NaN());
    REQUIRE(std::isnan(starbench::detail::plane_spread(none, {})));
}

TEST_CASE("the spread of a large plane matches the plain implementation", "[defects]") {
    // Large enough for the radix selection to take several passes, with many equal values.
    std::mt19937 generator(11);
    for (const Mix mix : {Mix::noise, Mix::special, Mix::ties}) {
        CAPTURE(static_cast<int>(mix));
        const std::size_t width = 1100;
        const std::size_t height = 1000;
        const std::vector<float> samples = random_samples(width * height, mix, generator);
        const DefectPlaneView view{width, 0, 0, 1, width, height};
        const std::vector<std::uint8_t> kinds = random_kinds(view.size(), 0.01, generator);
        const std::vector<float> expected = reference_differences(samples.data(), view, kinds);
        const double expected_whole = reference_whole(expected);
        const starbench::detail::DifferencePlane differences =
            starbench::detail::neighbour_differences(samples.data(), view, kinds, {});
        REQUIRE(same_bits(differences, expected));
        REQUIRE(same_bits(starbench::detail::plane_spread(differences, {}), expected_whole));
        REQUIRE(same_bits(starbench::detail::plane_spread(differences, with_threads(1)),
                          expected_whole));
    }
}
