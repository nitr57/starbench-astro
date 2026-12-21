// SPDX-License-Identifier: GPL-3.0-or-later

// The decompositions built on medians (multiscale/median_wavelet.h). Each layer against a plain
// reference kept here that follows the definition step by step: a median of every disc sorted
// as it stands, the noise of the median residual by sorting, the smoothing by direct convolution
// in two dimensions (multiscale_reference.h); with NaN and infinities, at the borders, and on
// planes down to one sample. Then the layers and the residual add up to the plane; the same
// result with any number of threads; cancellation; the memory stated; invalid arguments.

#include "multiscale/median_transform.h"
#include "multiscale/median_wavelet.h"
#include "multiscale/starlet.h"
#include "multiscale_reference.h"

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
#include <stdexcept>
#include <vector>

using starbench::ExecutionContext;
using starbench::detail::MedianDecomposition;
using starbench::detail::MedianLayer;
using starbench::detail::PlaneSize;

namespace {

/// Position i of a line of n samples reflected with the edge sample repeated, period 2n (the
/// border rule of the medians).
std::size_t reflect_repeated(long i, std::size_t n) {
    const long period = 2 * static_cast<long>(n);
    long m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<long>(n) ? static_cast<std::size_t>(period - 1 - m)
                                     : static_cast<std::size_t>(m);
}

/// The middle value of the sorted values, or the mean of the two middle values.
double plain_median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

/// One scale of the median transform as its definition reads (median_transform.h): at a finite
/// sample the mean of the medians of the finite samples of the discs dx^2 + dy^2 <= r^2 and
/// <= r^2 + r; a sample that is not finite is copied.
std::vector<double> plain_scale(const std::vector<double>& plane, PlaneSize size, long radius) {
    std::vector<double> result(plane.size());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double centre = plane[y * size.width + x];
            if (!std::isfinite(centre)) {
                result[y * size.width + x] = centre;
                continue;
            }
            std::vector<double> inner;
            std::vector<double> outer;
            for (long dy = -radius; dy <= radius; ++dy) {
                for (long dx = -radius; dx <= radius; ++dx) {
                    const long d2 = dx * dx + dy * dy;
                    if (d2 > radius * radius + radius) {
                        continue;
                    }
                    const double v =
                        plane[reflect_repeated(static_cast<long>(y) + dy, size.height) *
                                  size.width +
                              reflect_repeated(static_cast<long>(x) + dx, size.width)];
                    if (!std::isfinite(v)) {
                        continue;
                    }
                    outer.push_back(v);
                    if (d2 <= radius * radius) {
                        inner.push_back(v);
                    }
                }
            }
            result[y * size.width + x] = (plain_median(inner) + plain_median(outer)) / 2.0;
        }
    }
    return result;
}

/// The noise of the clipped background (statistics_range.h) by sorting: 1.4826 times the MAD of
/// the finite values, then of those within 3 noise widths of their median, until the set holds
/// still, the level moves by at most a thousandth of the noise, or ten rounds. 0 without values.
double plain_clipped_noise(const std::vector<float>& values) {
    double lower = -std::numeric_limits<double>::max();
    double upper = static_cast<double>(std::numeric_limits<float>::max());
    std::size_t count = 0;
    bool found = false;
    double level = 0.0;
    double noise = 0.0;
    for (int round = 0; round < 10; ++round) {
        std::vector<double> kept;
        for (const float v : values) {
            const auto d = static_cast<double>(v);
            if (std::isfinite(d) && d >= lower && d <= upper) {
                kept.push_back(d);
            }
        }
        if (kept.empty()) {
            break;
        }
        const double median = plain_median(kept);
        std::vector<double> deviations;
        for (const double v : kept) {
            deviations.push_back(std::abs(v - median));
        }
        const double next_noise = 1.4826 * plain_median(deviations);
        const bool settled = found && std::abs(median - level) <= 0.001 * next_noise;
        found = true;
        level = median;
        noise = next_noise;
        if (kept.size() == count || settled) {
            break;
        }
        count = kept.size();
        const double next_lower = median - 3.0 * noise;
        const double next_upper =
            std::min(static_cast<double>(std::numeric_limits<float>::max()), median + 3.0 * noise);
        if (next_lower == lower && next_upper == upper) {
            break;
        }
        lower = next_lower;
        upper = next_upper;
    }
    return noise;
}

/// A sky with stars of several widths, some brighter than 1, a dark lane, white noise, and,
/// with holes, NaN and infinities scattered over it (also at the borders).
std::vector<float> test_plane(PlaneSize size, unsigned seed, bool holes) {
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.0, 0.01);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    std::vector<starbench::test::Star> stars;
    for (int i = 0; i < 4; ++i) {
        stars.push_back({.x = uniform(random) * w,
                         .y = uniform(random) * h,
                         .peak = 0.2 + 1.5 * uniform(random),
                         .width = 0.6 + 3.0 * uniform(random)});
    }
    const std::vector<double> sky = starbench::test::star_field(
        starbench::test::Size{.width = size.width, .height = size.height}, 0.2, stars);
    std::vector<float> plane(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double lane =
                std::abs(static_cast<double>(x) - 0.3 * w - 0.3 * static_cast<double>(y));
            const std::size_t i = y * size.width + x;
            plane[i] = static_cast<float>(sky[i] - 0.05 * std::exp(-0.5 * lane * lane / 4.0) +
                                          noise(random));
        }
    }
    if (holes) {
        for (std::size_t i = 3; i < plane.size(); i += 29) {
            plane[i] = std::numeric_limits<float>::quiet_NaN();
        }
        for (std::size_t i = 11; i < plane.size(); i += 43) {
            plane[i] = (i / 43) % 2 == 0 ? std::numeric_limits<float>::infinity()
                                         : -std::numeric_limits<float>::infinity();
        }
        plane[0] = std::numeric_limits<float>::quiet_NaN();
    }
    return plane;
}

std::vector<std::uint8_t> usable_of(const std::vector<float>& plane) {
    std::vector<std::uint8_t> usable(plane.size());
    bool all = true;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        usable[i] = std::isfinite(plane[i]) ? 1 : 0;
        all = all && usable[i] != 0;
    }
    return all ? std::vector<std::uint8_t>{} : usable;
}

bool same_bits(double a, double b) {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}

/// Each layer of for_each_median_layer against the reference, step by step: from the engine's
/// finer plane of the layer, the reference computes the coarser plane and the marks, and the
/// engine's must match (the medians bit for bit, the smoothing within the rounding of its float
/// planes). The first finer plane is the plane with NaN at its unusable samples.
void check_against_reference(const std::vector<float>& plane, PlaneSize size,
                             MedianDecomposition decomposition, std::size_t layers) {
    const std::vector<std::uint8_t> usable = usable_of(plane);
    const auto taken = [&](std::size_t s) { return usable.empty() || usable[s] != 0; };
    const bool hybrid = decomposition == MedianDecomposition::median_wavelet;
    std::size_t visits = 0;
    starbench::detail::for_each_median_layer(
        plane, size, decomposition, layers, usable, ExecutionContext{}, 0.2,
        [&](const MedianLayer& layer, const ExecutionContext&) {
            REQUIRE(layer.layer == visits);
            ++visits;
            INFO("layer " << layer.layer << ", plane " << size.width << " x " << size.height);
            REQUIRE(layer.finer.size() == size.count());
            REQUIRE(layer.coarser.size() == size.count());
            REQUIRE(layer.scratch.size() == size.count());
            REQUIRE(layer.bright.size() == (hybrid ? size.count() : 0));
            std::vector<double> finer(layer.finer.begin(), layer.finer.end());
            if (layer.layer == 0) {
                for (std::size_t s = 0; s < size.count(); ++s) {
                    if (taken(s)) {
                        REQUIRE(same_bits(finer[s], static_cast<double>(plane[s])));
                    } else {
                        REQUIRE(std::isnan(finer[s]));
                    }
                }
            }
            const auto radius = static_cast<long>(
                starbench::detail::median_layer_radius(decomposition, layer.layer));
            const std::vector<double> median = plain_scale(finer, size, radius);
            if (!hybrid) {
                for (std::size_t s = 0; s < size.count(); ++s) {
                    INFO("sample " << s);
                    REQUIRE(same_bits(layer.coarser[s], median[s]));
                }
                return;
            }
            // The median residual, its noise, the marks, and the plane without the significant
            // residual, smoothed with the B3 spline of taps 2^layer apart.
            std::vector<float> residual(size.count());
            for (std::size_t s = 0; s < size.count(); ++s) {
                residual[s] = static_cast<float>(finer[s] - median[s]);
            }
            const double limit = 3.0 * plain_clipped_noise(residual);
            std::vector<double> kept(size.count(), 0.0);
            for (std::size_t s = 0; s < size.count(); ++s) {
                if (!taken(s)) {
                    REQUIRE(layer.bright[s] == 0);
                    continue;
                }
                const double m = finer[s] - median[s];
                // c - m as the definition writes it, which rounds unlike the median itself where
                // the residual is far larger than the median.
                kept[s] = std::abs(m) > limit ? finer[s] - m : finer[s];
                // A residual this close to the limit may fall on either side of it.
                if (std::abs(std::abs(m) - limit) > 1e-9 * (limit + 1e-30)) {
                    INFO("sample " << s << ", residual " << m << ", limit " << limit);
                    REQUIRE(layer.bright[s] == (m > limit ? 1 : 0));
                }
            }
            const std::vector<double> smoothed = starbench::test::direct_convolution(
                kept, starbench::test::Size{.width = size.width, .height = size.height},
                starbench::test::b3_weights(), std::size_t{1} << layer.layer, usable);
            double largest = 0.0;
            for (std::size_t s = 0; s < size.count(); ++s) {
                if (taken(s)) {
                    largest = std::max(largest, std::abs(kept[s]));
                }
            }
            for (std::size_t s = 0; s < size.count(); ++s) {
                INFO("sample " << s);
                if (!taken(s)) {
                    REQUIRE(std::isnan(layer.coarser[s]));
                    continue;
                }
                REQUIRE(std::abs(layer.coarser[s] - smoothed[s]) <= 1e-6 * largest);
            }
        });
    CHECK(visits == layers);
}

PlaneSize size_of(std::size_t width, std::size_t height) {
    return PlaneSize{.width = width, .height = height};
}

} // namespace

TEST_CASE("median layers: radii and limits", "[median_wavelet]") {
    using starbench::detail::max_median_layers;
    using starbench::detail::median_layer_radius;
    CHECK(median_layer_radius(MedianDecomposition::median, 0) == 1);
    CHECK(median_layer_radius(MedianDecomposition::median, 8) == 256);
    CHECK(median_layer_radius(MedianDecomposition::median_wavelet, 0) == 2);
    CHECK(median_layer_radius(MedianDecomposition::median_wavelet, 7) == 256);
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        CHECK(median_layer_radius(d, max_median_layers(d) - 1) ==
              starbench::detail::largest_median_layer_radius);
    }
}

TEST_CASE("median layers against the plain reference", "[median_wavelet]") {
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        INFO("median-wavelet " << (d == MedianDecomposition::median_wavelet));
        // A plane with stars, a lane, noise and special values, the borders included, up to a
        // radius of 32 (disc larger than the plane's height at the last layer).
        check_against_reference(test_plane(size_of(61, 47), 1, true), size_of(61, 47), d,
                                d == MedianDecomposition::median_wavelet ? 5 : 6);
        check_against_reference(test_plane(size_of(53, 38), 2, false), size_of(53, 38), d, 4);
        // Tiny planes at every layer, up to radius 256.
        const std::size_t all = starbench::detail::max_median_layers(d);
        for (const PlaneSize size : {size_of(1, 1), size_of(1, 9), size_of(9, 1), size_of(3, 2),
                                     size_of(5, 4), size_of(2, 7)}) {
            check_against_reference(test_plane(size, 3, false), size, d, all);
        }
        check_against_reference(test_plane(size_of(7, 5), 4, true), size_of(7, 5), d, all);
        // A range of values beyond the rounding of a double: 2^-60 about a sample of 1, whose
        // plane without its residual rounds to 0.
        std::vector<float> tiny(81, 0x1p-60F);
        tiny[40] = 1.0F;
        check_against_reference(tiny, size_of(9, 9), d, 1);
    }
}

TEST_CASE("median layers and residual add up to the plane", "[median_wavelet]") {
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        for (const bool holes : {false, true}) {
            INFO("median-wavelet " << (d == MedianDecomposition::median_wavelet) << ", holes "
                                   << holes);
            const PlaneSize size = size_of(97, 83);
            const std::vector<float> plane = test_plane(size, 5, holes);
            const std::vector<std::uint8_t> usable = usable_of(plane);
            const std::size_t layers = starbench::detail::max_median_layers(d);
            const starbench::detail::MedianLayers result =
                starbench::detail::median_decompose(plane, size, d, layers, usable);
            REQUIRE(result.details.size() == layers);
            REQUIRE(result.residual.size() == size.count());
            REQUIRE(result.bright.size() ==
                    (d == MedianDecomposition::median_wavelet ? layers : 0));
            for (std::size_t s = 0; s < size.count(); ++s) {
                INFO("sample " << s);
                const bool taken = usable.empty() || usable[s] != 0;
                double sum = result.residual[s];
                double magnitude = std::abs(result.residual[s]);
                for (const auto& detail : result.details) {
                    sum += detail[s];
                    magnitude += std::abs(detail[s]);
                }
                if (!taken) {
                    REQUIRE(std::isnan(sum));
                    continue;
                }
                REQUIRE(std::isfinite(sum));
                // Each detail is one rounding in double precision, and so is each addition.
                REQUIRE(std::abs(sum - static_cast<double>(plane[s])) <=
                        4.0 * static_cast<double>(layers + 1) * 0x1p-53 * magnitude);
            }
        }
    }
}

TEST_CASE("the stored median layers are those the visitor receives, marks included",
          "[median_wavelet]") {
    // The visitor's planes and marks are checked against the reference above; the stored
    // details, marks and residual must be the same bits, and some samples are marked bright.
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        const bool hybrid = d == MedianDecomposition::median_wavelet;
        INFO("median-wavelet " << hybrid);
        const PlaneSize size = size_of(61, 47);
        const std::vector<float> plane = test_plane(size, 8, true);
        const std::vector<std::uint8_t> usable = usable_of(plane);
        const std::size_t layers = 4;
        const starbench::detail::MedianLayers stored =
            starbench::detail::median_decompose(plane, size, d, layers, usable);
        REQUIRE(stored.details.size() == layers);
        REQUIRE(stored.bright.size() == (hybrid ? layers : 0));
        std::size_t marked = 0;
        starbench::detail::for_each_median_layer(
            plane, size, d, layers, usable, ExecutionContext{}, 0.2,
            [&](const MedianLayer& layer, const ExecutionContext&) {
                INFO("layer " << layer.layer);
                for (std::size_t s = 0; s < size.count(); ++s) {
                    REQUIRE(same_bits(stored.details[layer.layer][s],
                                      layer.finer[s] - layer.coarser[s]));
                    if (layer.layer + 1 == layers) {
                        REQUIRE(same_bits(stored.residual[s], layer.coarser[s]));
                    }
                }
                if (hybrid) {
                    REQUIRE(std::equal(layer.bright.begin(), layer.bright.end(),
                                       stored.bright[layer.layer].begin(),
                                       stored.bright[layer.layer].end()));
                    marked += static_cast<std::size_t>(
                        std::count(layer.bright.begin(), layer.bright.end(), std::uint8_t{1}));
                }
            });
        CHECK((marked > 0) == hybrid);
    }
}

TEST_CASE("median layers of a constant plane are 0", "[median_wavelet]") {
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        const PlaneSize size = size_of(40, 31);
        const std::vector<float> plane(size.count(), 0.375F);
        const starbench::detail::MedianLayers result = starbench::detail::median_decompose(
            plane, size, d, starbench::detail::max_median_layers(d), {});
        for (const auto& detail : result.details) {
            for (const double v : detail) {
                REQUIRE(v == 0.0);
            }
        }
        for (const double v : result.residual) {
            REQUIRE(v == 0.375);
        }
        for (const auto& marks : result.bright) {
            for (const std::uint8_t v : marks) {
                REQUIRE(v == 0);
            }
        }
    }
}

TEST_CASE("median layers give the same result with any number of threads", "[median_wavelet]") {
    // More samples than one block of the loops over whole planes (2^16).
    const PlaneSize size = size_of(301, 233);
    const std::vector<float> plane = test_plane(size, 6, true);
    const std::vector<std::uint8_t> usable = usable_of(plane);
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        INFO("median-wavelet " << (d == MedianDecomposition::median_wavelet));
        ExecutionContext one;
        one.thread_limit = 1;
        const starbench::detail::MedianLayers reference =
            starbench::detail::median_decompose(plane, size, d, 6, usable, one);
        for (const unsigned threads : {2U, 7U, 0U}) {
            INFO("threads " << threads);
            ExecutionContext context;
            context.thread_limit = threads;
            const starbench::detail::MedianLayers result =
                starbench::detail::median_decompose(plane, size, d, 6, usable, context);
            REQUIRE(result.bright == reference.bright);
            for (std::size_t j = 0; j < reference.details.size(); ++j) {
                for (std::size_t s = 0; s < size.count(); ++s) {
                    REQUIRE(same_bits(result.details[j][s], reference.details[j][s]));
                }
            }
            for (std::size_t s = 0; s < size.count(); ++s) {
                REQUIRE(same_bits(result.residual[s], reference.residual[s]));
            }
        }
    }
}

TEST_CASE("median layers report progress and stop when cancelled", "[median_wavelet]") {
    const PlaneSize size = size_of(120, 90);
    const std::vector<float> plane = test_plane(size, 7, false);
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        INFO("median-wavelet " << (d == MedianDecomposition::median_wavelet));
        // Progress rises to 1 over the layers and their visits.
        std::vector<double> reports;
        ExecutionContext watched;
        watched.progress = [&](double fraction) { reports.push_back(fraction); };
        std::vector<std::size_t> visited;
        starbench::detail::for_each_median_layer(
            plane, size, d, 4, {}, watched, 0.3,
            [&](const MedianLayer& layer, const ExecutionContext& part) {
                visited.push_back(layer.layer);
                part.report_progress(1.0);
            });
        CHECK(visited == std::vector<std::size_t>{0, 1, 2, 3});
        REQUIRE(!reports.empty());
        CHECK(std::is_sorted(reports.begin(), reports.end()));
        CHECK(reports.back() == 1.0);

        // Cancelled halfway: the call throws, no later layer is visited, and the stored
        // decomposition is never returned.
        std::atomic<bool> cancel{false};
        ExecutionContext cancelling;
        cancelling.cancel = &cancel;
        cancelling.progress = [&](double fraction) {
            if (fraction > 0.5) {
                cancel = true;
            }
        };
        std::size_t visits_after = 0;
        CHECK_THROWS_AS(starbench::detail::for_each_median_layer(
                            plane, size, d, 6, {}, cancelling, 0.2,
                            [&](const MedianLayer&, const ExecutionContext&) {
                                if (cancel) {
                                    ++visits_after;
                                }
                            }),
                        starbench::ProcessCancelled);
        CHECK(visits_after == 0);
        cancel = false;
        starbench::detail::MedianLayers result;
        CHECK_THROWS_AS(result =
                            starbench::detail::median_decompose(plane, size, d, 6, {}, cancelling),
                        starbench::ProcessCancelled);
        CHECK(result.details.empty());
        CHECK(result.residual.empty());

        // Cancelled before the start: nothing is visited.
        cancel = true;
        std::size_t visits = 0;
        CHECK_THROWS_AS(starbench::detail::for_each_median_layer(
                            plane, size, d, 2, {}, cancelling, 0.2,
                            [&](const MedianLayer&, const ExecutionContext&) { ++visits; }),
                        starbench::ProcessCancelled);
        CHECK(visits == 0);
    }
}

TEST_CASE("median layers throw when cancelled at any progress report, the last layer's included",
          "[median_wavelet]") {
    // One and two layers of a small constant plane on one thread, cancelled at each report in
    // turn: the call throws, the visitor is never called after the cancellation, and the stored
    // decomposition is never returned, also when the report is the last before the last visit
    // or the visitor's own last one.
    const PlaneSize size = size_of(8, 8);
    const std::vector<float> plane(size.count(), 0.5F);
    for (const auto d : {MedianDecomposition::median, MedianDecomposition::median_wavelet}) {
        for (const std::size_t layers : {std::size_t{1}, std::size_t{2}}) {
            for (const bool stored : {false, true}) {
                INFO("median-wavelet " << (d == MedianDecomposition::median_wavelet) << ", layers "
                                       << layers << ", stored " << stored);
                std::size_t reports = 0;
                ExecutionContext counting;
                counting.thread_limit = 1;
                counting.progress = [&](double) { ++reports; };
                const auto visitor = [](const MedianLayer&, const ExecutionContext& part) {
                    part.report_progress(1.0);
                };
                if (stored) {
                    (void)starbench::detail::median_decompose(plane, size, d, layers, {}, counting);
                } else {
                    starbench::detail::for_each_median_layer(plane, size, d, layers, {}, counting,
                                                             0.2, visitor);
                }
                REQUIRE(reports > 2);
                for (std::size_t at = 0; at < reports; ++at) {
                    INFO("cancelled at report " << at << " of " << reports);
                    std::atomic<bool> cancel{false};
                    std::size_t seen = 0;
                    ExecutionContext cancelling;
                    cancelling.thread_limit = 1;
                    cancelling.cancel = &cancel;
                    cancelling.progress = [&](double) {
                        if (seen++ == at) {
                            cancel = true;
                        }
                    };
                    std::size_t visits_after = 0;
                    if (stored) {
                        starbench::detail::MedianLayers result;
                        CHECK_THROWS_AS(result = starbench::detail::median_decompose(
                                            plane, size, d, layers, {}, cancelling),
                                        starbench::ProcessCancelled);
                        CHECK(result.details.empty());
                        CHECK(result.residual.empty());
                    } else {
                        CHECK_THROWS_AS(
                            starbench::detail::for_each_median_layer(
                                plane, size, d, layers, {}, cancelling, 0.2,
                                [&](const MedianLayer& layer, const ExecutionContext& part) {
                                    if (cancel) {
                                        ++visits_after;
                                    }
                                    visitor(layer, part);
                                }),
                            starbench::ProcessCancelled);
                        CHECK(visits_after == 0);
                    }
                }
            }
        }
    }
}

TEST_CASE("median layers state their working memory", "[median_wavelet]") {
    using starbench::detail::median_layer_working_bytes;
    using starbench::detail::median_scratch_bytes;
    // A large plane: the planes take their stated bytes, the medians 16 bytes per pixel or the
    // floor of a block per thread, at most most_median_floor.
    const PlaneSize large = size_of(6000, 4000);
    for (const unsigned threads : {1U, 8U, 64U}) {
        const std::size_t count = large.count();
        CHECK(median_layer_working_bytes(large, MedianDecomposition::median, 9, false, threads) ==
              20 * count + median_scratch_bytes(large, 256, 16, threads));
        CHECK(median_layer_working_bytes(large, MedianDecomposition::median_wavelet, 8, false,
                                         threads) ==
              25 * count + median_scratch_bytes(large, 256, 16, threads));
        CHECK(median_layer_working_bytes(large, MedianDecomposition::median_wavelet, 8, true,
                                         threads) ==
              29 * count + median_scratch_bytes(large, 256, 16, threads));
        CHECK(median_layer_working_bytes(large, MedianDecomposition::median_wavelet, 8, true,
                                         threads) <=
              29 * count + std::max(16 * count, starbench::detail::most_median_floor));
    }
    // A small plane at a large radius: the floor of the medians, a block per thread, bounded by
    // most_median_floor.
    const PlaneSize small = size_of(512, 512);
    std::size_t largest = 0;
    for (std::size_t j = 0; j < 8; ++j) {
        largest =
            std::max(largest, median_scratch_bytes(small,
                                                   starbench::detail::median_layer_radius(
                                                       MedianDecomposition::median_wavelet, j),
                                                   16, 8));
    }
    CHECK(median_layer_working_bytes(small, MedianDecomposition::median_wavelet, 8, false, 8) ==
          25 * small.count() + largest);
    CHECK(largest <= starbench::detail::most_median_floor);
    // Fewer layers need no more.
    CHECK(median_layer_working_bytes(small, MedianDecomposition::median_wavelet, 3, false, 8) <=
          median_layer_working_bytes(small, MedianDecomposition::median_wavelet, 8, false, 8));
}

TEST_CASE("median layers refuse invalid arguments", "[median_wavelet]") {
    const PlaneSize size = size_of(8, 8);
    const std::vector<float> plane(size.count(), 0.5F);
    const auto run = [&](MedianDecomposition d, std::size_t layers, std::span<const float> p,
                         std::span<const std::uint8_t> usable, double share) {
        starbench::detail::for_each_median_layer(
            p, size, d, layers, usable, ExecutionContext{}, share,
            [](const MedianLayer&, const ExecutionContext&) {});
    };
    CHECK_THROWS_AS(run(MedianDecomposition::median, 0, plane, {}, 0.2), std::invalid_argument);
    CHECK_THROWS_AS(run(MedianDecomposition::median, 10, plane, {}, 0.2), std::invalid_argument);
    CHECK_THROWS_AS(run(MedianDecomposition::median_wavelet, 9, plane, {}, 0.2),
                    std::invalid_argument);
    CHECK_THROWS_AS(run(MedianDecomposition::median, 1, std::span(plane).first(10), {}, 0.2),
                    std::invalid_argument);
    const std::vector<std::uint8_t> short_mask(10, 1);
    CHECK_THROWS_AS(run(MedianDecomposition::median, 1, plane, short_mask, 0.2),
                    std::invalid_argument);
    CHECK_THROWS_AS(run(MedianDecomposition::median, 1, plane, {}, 1.5), std::invalid_argument);
    CHECK_NOTHROW(run(MedianDecomposition::median, 9, plane, {}, 0.0));
    CHECK_NOTHROW(run(MedianDecomposition::median_wavelet, 8, plane, {}, 1.0));
}
