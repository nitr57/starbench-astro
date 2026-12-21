// SPDX-License-Identifier: GPL-3.0-or-later

// The building blocks of Multiscale Detail: the noise from differences of neighbours
// (multiscale/neighbour_noise.h), the noise-level function (multiscale/noise_level.h), the
// estimate by iterative filtering with the support (multiscale/support_estimate.h) and the
// compact-source model (multiscale/compact_sources.h). Each against the reference written from
// its definition (multiscale_reference.h) and against known truth: white and correlated noise of
// known width, noise that grows with the light, stars of known height and flux; with NaN and
// infinities, planes one sample wide, and any number of threads.

#include "multiscale/compact_sources.h"
#include "multiscale/median_transform.h"
#include "multiscale/median_wavelet.h"
#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_level.h"
#include "multiscale/opponent_colour.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale/support_estimate.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/multiscale_detail.h>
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
using starbench::Image;
using starbench::ParameterSet;
using starbench::detail::PlaneSize;
using starbench::test::Size;

namespace {

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

std::vector<double> normal_field(std::size_t count, unsigned seed) {
    const std::vector<float> z =
        starbench::test::with_noise(std::vector<double>(count, 0.0), 1.0, seed);
    return std::vector<double>(z.begin(), z.end());
}

/// White noise of standard deviation 1 blurred by a Gaussian of width blur (0: none) and scaled
/// back to standard deviation 1.
std::vector<double> blurred_noise(Size size, unsigned seed, double blur) {
    std::vector<double> z = normal_field(size.count(), seed);
    if (blur > 0.0) {
        z = starbench::test::separable_convolution(z, size, starbench::test::gaussian_weights(blur),
                                                   {});
        double squares = 0.0;
        for (const double v : z) {
            squares += v * v;
        }
        const double scale = std::sqrt(static_cast<double>(z.size()) / squares);
        for (double& v : z) {
            v *= scale;
        }
    }
    return z;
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

void add_holes(std::vector<float>& plane) {
    for (std::size_t i = 7; i < plane.size(); i += 89) {
        plane[i] = std::numeric_limits<float>::quiet_NaN();
    }
    for (std::size_t i = 40; i < plane.size(); i += 307) {
        plane[i] = std::numeric_limits<float>::infinity();
    }
}

std::vector<double> as_doubles(const std::vector<float>& plane) {
    return std::vector<double>(plane.begin(), plane.end());
}

/// The difference of a value from the expected one, infinite where the value is not finite
/// (std::max would pass over a NaN).
double finite_difference(double value, double expected) {
    return std::isfinite(value) ? std::abs(value - expected)
                                : std::numeric_limits<double>::infinity();
}

/// A sky with a broad nebula and stars of known peaks, and white noise of sigma.
struct Field {
    Size size;
    std::vector<starbench::test::Star> stars;
    std::vector<double> truth;
    std::vector<float> noisy;
};

Field star_field(Size size, double sigma, unsigned seed) {
    Field field;
    field.size = size;
    for (std::size_t k = 0; k < 9; ++k) {
        const auto row = static_cast<double>(k / 3);
        const auto column = static_cast<double>(k % 3);
        field.stars.push_back({.x = (0.2 + 0.3 * column) * static_cast<double>(size.width) + 0.3,
                               .y = (0.2 + 0.3 * row) * static_cast<double>(size.height) - 0.2,
                               .peak = sigma * (5.0 + 60.0 * static_cast<double>(k)),
                               .width = 1.0 + 0.15 * static_cast<double>(k)});
    }
    field.truth = starbench::test::star_field(size, 0.1, field.stars);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double dx = static_cast<double>(x) - 0.6 * static_cast<double>(size.width);
            field.truth[y * size.width + x] += 0.02 * std::exp(-dx * dx / 2000.0);
        }
    }
    const std::vector<double> z = normal_field(size.count(), seed);
    field.noisy.resize(size.count());
    for (std::size_t i = 0; i < z.size(); ++i) {
        field.noisy[i] = static_cast<float>(field.truth[i] + sigma * z[i]);
    }
    return field;
}

} // namespace

TEST_CASE("multiscale neighbour noise: the factors of blurred noise", "[multiscale_noise]") {
    for (std::size_t j = 0; j < 8; ++j) {
        CAPTURE(j);
        CHECK(std::abs(starbench::detail::blurred_starlet_noise_factor(j, 0.0) -
                       starbench::detail::starlet_noise_factor(j)) <= 1e-12);
    }
    CHECK(starbench::detail::blurred_noise_correlation(0.0, 1) == 0.0);
    CHECK(starbench::detail::neighbour_blur(0) == 0.0);
    CHECK(starbench::detail::neighbour_blur(starbench::detail::neighbour_blur_count - 1) == 1.5);
    // Correlation falls with the lag and rises with the blur.
    CHECK(starbench::detail::blurred_noise_correlation(0.6, 1) >
          starbench::detail::blurred_noise_correlation(0.6, 2));
    CHECK(starbench::detail::blurred_noise_correlation(1.0, 1) >
          starbench::detail::blurred_noise_correlation(0.6, 1));
    // Blurred noise keeps more of its power in the larger layers.
    CHECK(starbench::detail::blurred_starlet_noise_factor(2, 0.8) >
          2.0 * starbench::detail::blurred_starlet_noise_factor(2, 0.0));
}

TEST_CASE("multiscale neighbour noise: white and correlated noise of known width",
          "[multiscale_noise]") {
    const Size size{.width = 300, .height = 240};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    for (const double blur : {0.0, 0.6, 1.0}) {
        CAPTURE(blur);
        // A nebula and stars over the noise: the differences of neighbours hold little of them.
        Field field = star_field(size, 0.0, 1);
        const std::vector<double> z = blurred_noise(size, 2, blur);
        std::vector<float> plane(size.count());
        std::vector<float> noise(size.count());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            plane[i] = static_cast<float>(field.truth[i] + 0.01 * z[i]);
            noise[i] = static_cast<float>(0.01 * z[i]);
        }
        const starbench::detail::NeighbourNoise measured =
            starbench::detail::neighbour_noise(plane, plane_size, {}, {});
        CAPTURE(measured.sigma, measured.blur, measured.lag1, measured.lag2);
        CHECK(std::abs(measured.sigma / 0.01 - 1.0) < 0.04);
        CHECK(std::abs(measured.blur - blur) <= 0.1);
        // The noise of each layer against the noise alone, decomposed.
        const auto layers = starbench::detail::starlet_decompose(noise, plane_size, 5, {});
        for (std::size_t j = 0; j < 5; ++j) {
            CAPTURE(j);
            const std::vector<double> values(layers.details[j].begin(), layers.details[j].end());
            const double spread = starbench::test::robust_sigma(values);
            CHECK(std::abs(measured.layer_noise(j) / spread - 1.0) < 0.06);
        }
        // The reference, from the same plane.
        const starbench::test::ReferenceNoise reference =
            starbench::test::reference_neighbour_noise(as_doubles(plane), size, 5);
        CHECK(measured.blur == reference.blur);
        CHECK(std::abs(measured.sigma / reference.sigma - 1.0) < 1e-5);
        for (std::size_t j = 0; j < 5; ++j) {
            CHECK(std::abs(measured.layer_noise(j) / reference.layers[j] - 1.0) < 1e-5);
        }
    }
}

TEST_CASE("multiscale neighbour noise: special values, narrow planes and threads",
          "[multiscale_noise]") {
    const Size size{.width = 97, .height = 83};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    std::vector<float> plane = star_field(size, 0.01, 3).noisy;
    add_holes(plane);
    const std::vector<std::uint8_t> usable = usable_of(plane);
    const auto one = starbench::detail::neighbour_noise(plane, plane_size, usable, threads(1));
    const auto many = starbench::detail::neighbour_noise(plane, plane_size, usable, threads(7));
    CHECK(one.sigma == many.sigma);
    CHECK(one.blur == many.blur);
    const auto reference = starbench::test::reference_neighbour_noise(as_doubles(plane), size, 5);
    CHECK(std::abs(one.sigma / reference.sigma - 1.0) < 1e-5);
    CHECK(one.blur == reference.blur);
    // One sample wide, along a column or a row; one sample; a constant plane.
    for (const PlaneSize narrow :
         {PlaneSize{.width = 1, .height = 500}, PlaneSize{.width = 500, .height = 1}}) {
        std::vector<float> line(narrow.count());
        const std::vector<double> z = normal_field(line.size(), 4);
        for (std::size_t i = 0; i < line.size(); ++i) {
            line[i] = static_cast<float>(0.3 + 0.01 * z[i]);
        }
        const auto measured = starbench::detail::neighbour_noise(line, narrow, {}, {});
        CHECK(std::abs(measured.sigma / 0.01 - 1.0) < 0.15);
    }
    const std::vector<float> single{0.5F};
    CHECK(starbench::detail::neighbour_noise(single, PlaneSize{.width = 1, .height = 1}, {}, {})
              .sigma == 0.0);
    // The clipping ends when the median stays where it was: the differences at lag 1 of this row
    // (0, +-1, +-2, +-10, +-100, +-101, +-102) give the MAD 10, then 2 of those within 3 widths;
    // the median stays 0, so 1.4826 times 2 counts, not the 1.4826 of a third round that would
    // still drop +-10.
    const std::vector<float> row{0.0F,   1.0F, 0.0F,   2.0F, 0.0F,   10.0F, 0.0F,
                                 100.0F, 0.0F, 101.0F, 0.0F, 102.0F, 0.0F,  0.0F};
    const auto clipped =
        starbench::detail::neighbour_noise(row, PlaneSize{.width = 14, .height = 1}, {}, {});
    CHECK(std::abs(clipped.lag1 - 2.0 * 1.4826) < 1e-9);
    CHECK(std::abs(starbench::test::reference_clipped({1.0, -1.0, 2.0, -2.0, 10.0, -10.0, 100.0,
                                                       -100.0, 101.0, -101.0, 102.0, -102.0, 0.0})
                       .noise -
                   2.0 * 1.4826) < 1e-9);
    const std::vector<float> flat(400, 0.25F);
    CHECK(starbench::detail::neighbour_noise(flat, PlaneSize{.width = 20, .height = 20}, {}, {})
              .sigma == 0.0);
}

TEST_CASE("multiscale noise level: noise that grows with the light", "[multiscale_noise]") {
    const Size size{.width = 300, .height = 220};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    std::vector<double> truth(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double dx = static_cast<double>(x) - 200.0;
            const double dy = static_cast<double>(y) - 110.0;
            truth[y * size.width + x] = 0.02 + 0.08 * std::exp(-(dx * dx + dy * dy) / 4000.0);
        }
    }
    const double read = 1e-6;
    const double gain = 1.5e-4;
    const std::vector<double> z = normal_field(size.count(), 6);
    std::vector<float> plane(size.count());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = static_cast<float>(truth[i] + std::sqrt(read + gain * truth[i]) * z[i]);
    }
    std::vector<float> level(size.count());
    const starbench::detail::NoiseLevel function =
        starbench::detail::measure_noise_level(plane, plane_size, {}, level, threads(1));
    CAPTURE(function.offset, function.slope, function.sky, function.points);
    REQUIRE(function.fitted);
    CHECK(function.points >= 10);
    CHECK(std::abs(function.slope / gain - 1.0) < 0.15);
    // The variance at the sky level, the median level of the plane.
    CHECK(
        std::abs((function.offset + function.slope * function.sky) / (read + gain * function.sky) -
                 1.0) < 0.1);
    CHECK(function.factor(function.sky) == 1.0);
    CHECK(function.factor(0.0) == 1.0);
    CHECK(std::abs(function.factor(0.1) /
                       std::sqrt((read + gain * 0.1) / (read + gain * function.sky)) -
                   1.0) < 0.08);
    CHECK(function.factor(std::numeric_limits<double>::quiet_NaN()) == 1.0);
    // The factors against the reference, and with any number of threads.
    starbench::detail::noise_level_factors(function, level, {});
    const std::vector<double> reference =
        starbench::test::reference_noise_level(as_doubles(plane), size);
    double largest = 0.0;
    for (std::size_t i = 0; i < level.size(); ++i) {
        largest = std::max(largest, finite_difference(level[i], reference[i]));
    }
    CHECK(largest < 1e-4);
    std::vector<float> again(size.count());
    const auto many =
        starbench::detail::measure_noise_level(plane, plane_size, {}, again, threads(7));
    CHECK(many.offset == function.offset);
    CHECK(many.slope == function.slope);
}

TEST_CASE("multiscale noise level: flat noise, small planes and special values",
          "[multiscale_noise]") {
    // Noise that does not grow: the slope stays near 0 and every factor near 1.
    const Size size{.width = 260, .height = 220};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    std::vector<float> plane = star_field(size, 0.002, 8).noisy;
    add_holes(plane);
    const std::vector<std::uint8_t> usable = usable_of(plane);
    std::vector<float> level(size.count());
    const auto function =
        starbench::detail::measure_noise_level(plane, plane_size, usable, level, {});
    starbench::detail::noise_level_factors(function, level, {});
    for (std::size_t i = 0; i < level.size(); ++i) {
        if (usable[i] != 0) {
            CHECK(level[i] >= 1.0F);
            CHECK(level[i] < 1.15F);
        } else {
            CHECK(level[i] == 1.0F);
        }
    }
    // Fewer samples than two bins need: nothing fitted.
    const Size small{.width = 100, .height = 80};
    const std::vector<float> few = star_field(small, 0.002, 9).noisy;
    std::vector<float> small_level(small.count());
    const auto unfitted = starbench::detail::measure_noise_level(
        few, PlaneSize{.width = small.width, .height = small.height}, {}, small_level, {});
    CHECK_FALSE(unfitted.fitted);
    CHECK(unfitted.factor(0.5) == 1.0);
}

TEST_CASE("multiscale support estimate: stars at their height, the sky without its noise",
          "[multiscale_sources]") {
    const Size size{.width = 160, .height = 140};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    const double sigma = 0.002;
    const Field field = star_field(size, sigma, 10);
    std::vector<double> noise;
    for (std::size_t j = 0; j < starbench::detail::support_estimate_layers; ++j) {
        noise.push_back(sigma * starbench::detail::starlet_noise_factor(j));
    }
    std::vector<float> estimate(size.count());
    starbench::detail::support_estimate(field.noisy, plane_size, {}, noise, {}, estimate,
                                        threads(1));
    for (const starbench::test::Star& star : field.stars) {
        if (star.peak < 20.0 * sigma) {
            continue;
        }
        CAPTURE(star.peak);
        const auto at = static_cast<std::size_t>(std::lround(star.y)) * size.width +
                        static_cast<std::size_t>(std::lround(star.x));
        CHECK(std::abs(static_cast<double>(estimate[at]) - field.truth[at]) < 0.05 * star.peak);
    }
    std::vector<double> error;
    std::vector<double> before;
    for (std::size_t i = 0; i < size.count(); ++i) {
        error.push_back(static_cast<double>(estimate[i]) - field.truth[i]);
        before.push_back(static_cast<double>(field.noisy[i]) - field.truth[i]);
    }
    CHECK(starbench::test::robust_sigma(error) < 0.5 * starbench::test::robust_sigma(before));
    std::vector<float> again(size.count());
    starbench::detail::support_estimate(field.noisy, plane_size, {}, noise, {}, again, threads(7));
    CHECK(again == estimate);
}

TEST_CASE("multiscale support estimate and compact sources: an empty plane",
          "[multiscale_sources]") {
    // An empty plane gives an empty estimate and an empty model, as the smoothing of an empty
    // plane gives an empty result.
    const std::vector<double> noise(starbench::detail::support_estimate_layers, 0.01);
    for (const PlaneSize empty :
         {PlaneSize{.width = 0, .height = 0}, PlaneSize{.width = 0, .height = 5},
          PlaneSize{.width = 7, .height = 0}}) {
        std::vector<float> estimate;
        CHECK_NOTHROW(starbench::detail::support_estimate({}, empty, {}, noise, {}, estimate, {}));
        const auto model =
            starbench::detail::compact_source_model({}, empty, {}, noise, 0.01, {}, {});
        CHECK(model.model.empty());
        CHECK(model.core.empty());
        CHECK(model.sources == 0);
    }
}

TEST_CASE("multiscale compact sources: a cancellation after the medians", "[multiscale_sources]") {
    // A cancellation requested when the medians of the estimate are done stops the model before
    // its sources are gathered and measured.
    const Size size{.width = 120, .height = 100};
    const Field field = star_field(size, 0.002, 14);
    std::vector<double> noise;
    for (std::size_t j = 0; j < starbench::detail::support_estimate_layers; ++j) {
        noise.push_back(0.002 * starbench::detail::starlet_noise_factor(j));
    }
    std::atomic<bool> cancel{false};
    double last = 0.0;
    ExecutionContext context = threads(1);
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        last = fraction;
        if (fraction >= 0.75) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::detail::compact_source_model(
                        field.noisy, PlaneSize{.width = size.width, .height = size.height}, {},
                        noise, 0.002, {}, context),
                    starbench::ProcessCancelled);
    CHECK(last < 0.8);
}

TEST_CASE("multiscale compact sources: the stars and nothing of the nebula",
          "[multiscale_sources]") {
    const Size size{.width = 160, .height = 140};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    const double sigma = 0.002;
    const Field field = star_field(size, sigma, 11);
    std::vector<double> noise;
    for (std::size_t j = 0; j < starbench::detail::support_estimate_layers; ++j) {
        noise.push_back(sigma * starbench::detail::starlet_noise_factor(j));
    }
    const starbench::detail::CompactSourceModel model = starbench::detail::compact_source_model(
        field.noisy, plane_size, {}, noise, sigma, {}, threads(1));
    CHECK(model.sources >= 9);
    for (const starbench::test::Star& star : field.stars) {
        CAPTURE(star.peak, star.width);
        const std::vector<double> alone =
            starbench::test::star_field(size, 0.0, std::vector<starbench::test::Star>{star});
        const double planted =
            starbench::test::aperture_flux(alone, size, star.x, star.y, 7.0, 0.0);
        const double held = starbench::test::aperture_flux(
            std::vector<double>(model.model.begin(), model.model.end()), size, star.x, star.y, 7.0,
            0.0);
        if (star.peak > 50.0 * sigma) {
            CHECK(held > 0.85 * planted);
            CHECK(held < 1.05 * planted);
        }
        const auto at = static_cast<std::size_t>(std::lround(star.y)) * size.width +
                        static_cast<std::size_t>(std::lround(star.x));
        CHECK(model.core[at] > 0.3F);
    }
    // Away from the stars the model is nearly 0, on the nebula too.
    double far = 0.0;
    std::size_t count = 0;
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            bool clear = true;
            for (const starbench::test::Star& star : field.stars) {
                clear = clear && std::hypot(static_cast<double>(x) - star.x,
                                            static_cast<double>(y) - star.y) > 15.0;
            }
            if (clear) {
                far += model.model[y * size.width + x];
                ++count;
            }
        }
    }
    CHECK(far / static_cast<double>(count) < 0.1 * sigma);
    const auto many = starbench::detail::compact_source_model(field.noisy, plane_size, {}, noise,
                                                              sigma, {}, threads(7));
    CHECK(many.model == model.model);
    CHECK(many.core == model.core);
}

TEST_CASE("multiscale compact sources: against the reference, with special values",
          "[multiscale_sources]") {
    const Size size{.width = 70, .height = 58};
    const PlaneSize plane_size{.width = size.width, .height = size.height};
    std::vector<float> plane = star_field(size, 0.003, 12).noisy;
    add_holes(plane);
    const std::vector<std::uint8_t> usable = usable_of(plane);
    const auto measured = starbench::detail::neighbour_noise(plane, plane_size, usable, threads(1));
    std::vector<double> noise;
    for (std::size_t j = 0; j < starbench::detail::support_estimate_layers; ++j) {
        noise.push_back(measured.layer_noise(j));
    }
    // A factor that varies, as the noise-level function gives it.
    std::vector<float> factor(size.count());
    std::vector<double> factors(size.count());
    for (std::size_t i = 0; i < factor.size(); ++i) {
        factor[i] =
            1.0F + 0.3F * static_cast<float>(i % size.width) / static_cast<float>(size.width);
        factors[i] = factor[i];
    }
    const auto model = starbench::detail::compact_source_model(plane, plane_size, usable, noise,
                                                               measured.sigma, factor, {});
    const auto reference = starbench::test::reference_compact_sources(
        as_doubles(plane), size, noise, measured.sigma, factors);
    CHECK(model.sources == reference.sources);
    double largest = 0.0;
    for (std::size_t i = 0; i < size.count(); ++i) {
        largest = std::max({largest, finite_difference(model.model[i], reference.model[i]),
                            finite_difference(model.core[i], reference.core[i])});
        if (usable[i] == 0) {
            CHECK(model.model[i] == 0.0F);
            CHECK(model.core[i] == 0.0F);
        }
    }
    CHECK(largest < 2e-6);
    // A flat plane of noise alone has (almost) no sources.
    const std::vector<double> z = normal_field(size.count(), 13);
    std::vector<float> flat(size.count());
    for (std::size_t i = 0; i < flat.size(); ++i) {
        flat[i] = static_cast<float>(0.1 + 0.003 * z[i]);
    }
    const auto empty = starbench::detail::compact_source_model(flat, plane_size, {}, noise,
                                                               measured.sigma, {}, {});
    double sum = 0.0;
    for (const float v : empty.model) {
        sum += static_cast<double>(v);
    }
    CHECK(sum / static_cast<double>(size.count()) < 0.0003);
}

namespace {

/// A plane of values on a coarse grid (so that discs hold ties), with NaN and infinities.
std::vector<double> tied_plane(Size size, unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_int_distribution<int> level(0, 40);
    std::vector<double> plane(size.count());
    for (double& v : plane) {
        v = 0.025 * static_cast<double>(level(generator));
    }
    for (std::size_t i = 5; i < plane.size(); i += 53) {
        plane[i] = std::numeric_limits<double>::quiet_NaN();
    }
    for (std::size_t i = 21; i < plane.size(); i += 211) {
        plane[i] = -std::numeric_limits<double>::infinity();
    }
    return plane;
}

std::vector<double> one_disc_scale(const std::vector<double>& plane, Size size, std::size_t radius,
                                   std::size_t scratch, unsigned threads_used) {
    std::vector<double> result(plane.size());
    starbench::detail::median_scale(plane, PlaneSize{.width = size.width, .height = size.height},
                                    radius, result, scratch, threads(threads_used),
                                    starbench::detail::MedianDiscs::one);
    return result;
}

/// Position i of a line of n reflected with its edge sample repeated (period 2 n).
std::size_t reflected(long i, std::size_t n) {
    const long period = 2 * static_cast<long>(n);
    long m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<long>(n) ? static_cast<std::size_t>(period - 1 - m)
                                     : static_cast<std::size_t>(m);
}

std::size_t differing(const std::vector<double>& a, const std::vector<double>& b) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::bit_cast<std::uint64_t>(a[i]) != std::bit_cast<std::uint64_t>(b[i])) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("multiscale one-disc median: every scale against the reference, bit for bit",
          "[multiscale_median]") {
    // The median of the disc dx^2 + dy^2 <= r^2 + r / 2, from the reference that sorts every disc
    // and leaves out what is not finite; borders reflected with the edge sample repeated.
    for (const Size size : {Size{.width = 47, .height = 33}, Size{.width = 70, .height = 41}}) {
        const std::vector<double> plane =
            tied_plane(size, static_cast<unsigned>(size.width * 7 + size.height));
        for (const std::size_t radius : {1U, 2U, 3U, 4U, 5U, 8U, 13U, 16U, 32U}) {
            INFO("size " << size.width << " x " << size.height << ", radius " << radius);
            const std::vector<double> expected = starbench::test::reference_median_scale(
                plane, size, static_cast<long>(radius), true);
            CHECK(differing(one_disc_scale(plane, size, radius, std::size_t{1} << 26U, 1),
                            expected) == 0);
            CHECK(differing(one_disc_scale(plane, size, radius, std::size_t{1} << 16U, 4),
                            expected) == 0);
        }
    }
    // Radius 64, wider than the plane: the reflection folds the disc over it several times.
    const Size small{.width = 29, .height = 17};
    const std::vector<double> plane = tied_plane(small, 5);
    CHECK(differing(one_disc_scale(plane, small, 64, std::size_t{1} << 26U, 2),
                    starbench::test::reference_median_scale(plane, small, 64, true)) == 0);
    // The median of the one disc as it is: the largest doubles, where a mean of two would
    // overflow.
    for (const double extreme :
         {std::numeric_limits<double>::max(), -std::numeric_limits<double>::max()}) {
        for (const Size tiny : {Size{.width = 1, .height = 1}, Size{.width = 3, .height = 2}}) {
            const std::vector<double> flat(tiny.count(), extreme);
            for (const std::size_t radius : {1U, 2U, 5U}) {
                const std::vector<double> found =
                    one_disc_scale(flat, tiny, radius, std::size_t{1} << 26U, 1);
                CHECK(differing(found, flat) == 0);
            }
        }
    }
    // Not the mean of the two discs: the two differ beside a bright sample.
    const Size flat{.width = 21, .height = 21};
    std::vector<double> star(flat.count(), 0.0);
    for (std::size_t y = 8; y <= 12; ++y) {
        for (std::size_t x = 8; x <= 12; ++x) {
            star[y * flat.width + x] = 1.0;
        }
    }
    std::vector<double> two(star.size());
    starbench::detail::median_scale(star, PlaneSize{.width = 21, .height = 21}, 4, two,
                                    std::size_t{1} << 26U, threads(1));
    CHECK(differing(one_disc_scale(star, flat, 4, std::size_t{1} << 26U, 1), two) > 0);
}

TEST_CASE("multiscale one-disc median: large discs and any threads, bit for bit",
          "[multiscale_median]") {
    // Blocks of large discs count runs of ranks; checked at samples against a plain median of
    // the disc, and with eight threads sharing a block against one thread.
    const Size size{.width = 330, .height = 260};
    const std::vector<double> plane = tied_plane(size, 31);
    for (const std::size_t radius : {64U, 100U}) {
        const std::vector<double> found =
            one_disc_scale(plane, size, radius, std::size_t{1} << 26U, 1);
        CHECK(differing(one_disc_scale(plane, size, radius, std::size_t{1} << 20U, 8), found) == 0);
        std::mt19937 generator(static_cast<unsigned>(radius));
        std::vector<std::pair<std::size_t, std::size_t>> places{
            {0, 0}, {size.width - 1, 0}, {0, size.height - 1}, {size.width - 1, size.height - 1}};
        for (int k = 0; k < 12; ++k) {
            places.emplace_back(generator() % size.width, generator() % size.height);
        }
        const auto r = static_cast<long>(radius);
        for (const auto& [x, y] : places) {
            INFO("radius " << radius << " at " << x << ", " << y);
            const double centre = plane[y * size.width + x];
            if (!std::isfinite(centre)) {
                continue;
            }
            std::vector<double> values;
            for (long dy = -r; dy <= r; ++dy) {
                for (long dx = -r; dx <= r; ++dx) {
                    if (2 * (dx * dx + dy * dy) > 2 * r * r + r) {
                        continue;
                    }
                    const double v =
                        plane[reflected(static_cast<long>(y) + dy, size.height) * size.width +
                              reflected(static_cast<long>(x) + dx, size.width)];
                    if (std::isfinite(v)) {
                        values.push_back(v);
                    }
                }
            }
            CHECK(std::bit_cast<std::uint64_t>(found[y * size.width + x]) ==
                  std::bit_cast<std::uint64_t>(starbench::test::median(values)));
        }
    }
}

TEST_CASE("multiscale one-disc median: median-wavelet layers against the reference",
          "[multiscale_median]") {
    const Size size{.width = 61, .height = 47};
    std::vector<float> plane(size.count());
    std::mt19937 generator(9);
    std::normal_distribution<double> noise(0.0, 0.01);
    for (std::size_t i = 0; i < plane.size(); ++i) {
        const double x = static_cast<double>(i % size.width) - 30.0;
        const double y = static_cast<double>(i / size.width) - 23.0;
        plane[i] = static_cast<float>(0.1 + std::exp(-(x * x + y * y) / 8.0) + noise(generator));
    }
    add_holes(plane);
    const std::vector<std::uint8_t> usable = usable_of(plane);
    const auto planes =
        starbench::test::reference_median_wavelet_planes(as_doubles(plane), size, 4, true);
    const starbench::detail::MedianLayers layers = starbench::detail::median_decompose(
        plane, PlaneSize{.width = size.width, .height = size.height},
        starbench::detail::MedianDecomposition::median_wavelet, 4, usable, threads(3),
        starbench::detail::MedianDiscs::one);
    double largest = 0.0;
    for (std::size_t j = 0; j < 4; ++j) {
        for (std::size_t i = 0; i < size.count(); ++i) {
            if (usable.empty() || usable[i] != 0) {
                largest = std::max(largest, finite_difference(layers.details[j][i],
                                                              planes[j][i] - planes[j + 1][i]));
            }
        }
    }
    CAPTURE(largest);
    CHECK(largest <= 1e-6);
}

namespace {

constexpr Size sky_size{.width = 384, .height = 256};
constexpr double channel_noise = 0.001;

/// Independent channel noise, with three coloured stars along the top of the image.
/// The bottom three quarters are sky alone, beyond the reach of the stars and the filters.
Image noisy_sky(double level) {
    Image image(sky_size.width, sky_size.height, 3);
    const double sky = level * channel_noise / std::sqrt(3.0);
    for (unsigned c = 0; c < 3; ++c) {
        const auto truth = starbench::test::star_field(sky_size, sky,
                                                       {{64, 32, c == 0 ? 0.3 : 0.1, 1.5},
                                                        {192, 32, c == 1 ? 0.2 : 0.1, 2.0},
                                                        {320, 32, c == 2 ? 0.4 : 0.2, 1.8}});
        const auto plane = starbench::test::with_noise(truth, channel_noise, 801 + c);
        std::copy(plane.begin(), plane.end(), image.plane(c).begin());
    }
    return image;
}

struct ColourNoise {
    double width;
    double worst;
};

ColourNoise colour_noise(const Image& image) {
    double sum = 0.0;
    double squares = 0.0;
    double worst = 0.0;
    const auto first = image.plane_size() / 4;
    for (std::size_t i = first; i < image.plane_size(); ++i) {
        const double difference =
            (static_cast<double>(image.plane(0)[i]) - image.plane(2)[i]) / channel_noise;
        sum += difference;
        squares += difference * difference;
        worst = std::max(worst, std::abs(difference));
    }
    const double count = static_cast<double>(image.plane_size() - first);
    const double mean = sum / count;
    return {std::sqrt(squares / count - mean * mean), worst};
}

ParameterSet sky_settings(const starbench::Process& process) {
    ParameterSet set = process.default_parameters();
    set.set_from_text("colour", "brightness");
    const auto& id = process.declaration().identifier;
    if (id == "multiscale_detail") {
        set.set_from_text("layers", "wavelet");
        for (std::size_t j = 0; j < 2; ++j) {
            set.set(starbench::multiscale_detail_parameter(j, starbench::multiscale_detail_amount),
                    1.0);
        }
    } else {
        set.set("amount", 1.0);
        if (id == "wavelet_sharpening") {
            set.set("noise_threshold", 0.0);
            set.set("deringing", 0.0);
        }
    }
    return set;
}

} // namespace

TEST_CASE("multiscale brightness guard blends the changes smoothly and keeps the end rules",
          "[brightness_guard]") {
    using starbench::detail::BrightnessGuard;
    using starbench::detail::with_brightness;
    const BrightnessGuard guard(1.0);
    // Fixed channel ratios 2:3:7 and a change of 1. On the ramp the red change goes
    // smoothly from 1 to 1/2. Its greatest slope is 1/2 times 1.5 / (high - low).
    double previous = 1.0;
    for (int k = 1; k <= 8000; ++k) {
        const double i1 = static_cast<double>(k) / 1000.0;
        const double r = i1 * 0.5;
        const double changed = i1 + 1.0;
        const auto rgb = with_brightness(r, i1 * 0.75, i1 * 1.75, i1, changed, guard);
        const double delta = rgb.r - r;
        REQUIRE(std::abs(delta - previous) <= 0.000188);
        previous = delta;
        REQUIRE(std::abs((rgb.r + rgb.g + rgb.b) / 3.0 - changed) < 1e-14);
        if (i1 <= 2.0) {
            REQUIRE(rgb.r == r + (changed - i1));
        } else if (i1 >= 6.0) {
            REQUIRE(rgb.r == r * (changed / i1));
        }
    }
    CHECK(with_brightness(2, 3, 7, 4, 5, guard).r == 2.75);
    CHECK(with_brightness(2, 3, 7, 4, 0, guard).r == -2.0);
    CHECK(with_brightness(2, 3, 7, 4, 5, BrightnessGuard(0)).r == 2.5);
}

TEST_CASE("multiscale detail, unsharp mask and wavelet sharpening guard colour noise near black",
          "[brightness_guard]") {
    for (const double level : {0.0, 1.0, 3.0, 5.0, 10.0}) {
        const Image sky = noisy_sky(level);
        const double sigma = starbench::detail::brightness_noise(sky, threads(1));
        CAPTURE(level, sigma);
        CHECK(sigma == starbench::detail::brightness_noise(sky, threads(4)));
        CHECK(std::abs(sigma * std::sqrt(3.0) / channel_noise - 1.0) < 0.04);
        const ColourNoise before = colour_noise(sky);
        // Keep the stars and every neighbour used in sharpening them. Below them, squares of
        // 4 x 4 samples of two values: most neighbours are equal, as in noise far below the
        // step of the quantisation, but no square of 5 x 5 is constant, so they count. This
        // gives zero measured noise and hence the original ratio rule.
        Image quiet = sky;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = quiet.plane_size() / 4; i < quiet.plane_size(); ++i) {
                const std::size_t x = i % sky_size.width;
                const std::size_t y = i / sky_size.width;
                quiet.plane(c)[i] = (x / 4 + y / 4) % 2 == 0 ? 0.0F : 1e-6F;
            }
        }
        REQUIRE(starbench::detail::brightness_noise(quiet, {}) == 0.0);
        for (const auto* id : {"multiscale_detail", "unsharp_mask", "wavelet_sharpening"}) {
            CAPTURE(id);
            const auto* process = starbench::find_process(id);
            REQUIRE(process != nullptr);
            const ParameterSet set = sky_settings(*process);
            // Unsharp Mask measures the copy it treats in a reduced preview; the others are
            // previewed on the whole image.
            CHECK(starbench::reduced_preview_with(set) ==
                  (process->declaration().identifier == "unsharp_mask"
                       ? starbench::ReducedPreview::scaled
                       : starbench::ReducedPreview::full));
            Image result = sky;
            process->apply(result, set, threads(1));
            const ColourNoise after = colour_noise(result);
            CAPTURE(before.width, after.width, after.worst);
            CHECK(after.width <= 1.10 * before.width);
            CHECK(after.worst <= 6.0 * before.width);
            Image threaded = sky;
            process->apply(threaded, set, threads(4));
            CHECK(starbench::test::identical(result, threaded));

            Image reference = quiet;
            process->apply(reference, set, threads(1));
            for (std::size_t x : {64U, 192U, 320U}) {
                const double gain = static_cast<double>(result.at(x, 32, 0)) / sky.at(x, 32, 0);
                CHECK(gain > 1.1);
                for (std::size_t c = 0; c < 3; ++c) {
                    const float value = result.at(x, 32, c);
                    CHECK(value == reference.at(x, 32, c));
                    CHECK(std::abs(value / static_cast<double>(sky.at(x, 32, c)) - gain) < 1e-6);
                }
            }
        }
    }
}

namespace {

/// The measurement of the brightness noise against its known width, for
/// "multiscale brightness noise meets the known noise of the brightness".
struct KnownBrightnessNoise {
    /// The measurement over the robust width of the noise of I1 at the usable pixels.
    double measured = 0.0;
    /// That width, and the width of the part of the image with the channel noise, over the
    /// channel noise over the root of 3.
    double direct = 0.0;
    double quieter = 0.0;
};

/// Three channels of the same noise width, white or blurred alike, over coloured stars and a
/// nebula, with a block of NaN in one channel; a quarter of the image has twice the noise of the
/// rest: the top quarter of the rows, or with across the right quarter of the columns.
KnownBrightnessNoise known_brightness_noise(double blur, unsigned seed, bool across) {
    const Size size{.width = 400, .height = 300};
    constexpr double noise = 0.002;
    const auto noisier = [&](std::size_t i) {
        return across ? i % size.width >= 300 : i / size.width < 75;
    };
    Image image(size.width, size.height, 3);
    std::vector<double> brightness_noise(size.count(), 0.0);
    for (unsigned c = 0; c < 3; ++c) {
        const Field field = star_field(size, noise * (1.0 + 0.5 * c), 40 + seed + c);
        const std::vector<double> z = blurred_noise(size, 3 * seed + c, blur);
        for (std::size_t i = 0; i < size.count(); ++i) {
            const double width = noisier(i) ? 2.0 * noise : noise;
            image.plane(c)[i] = static_cast<float>(field.truth[i] + width * z[i]);
            brightness_noise[i] += width * z[i] / 3.0;
        }
    }
    for (std::size_t y = 200; y < 240; ++y) {
        for (std::size_t x = 50; x < 110; ++x) {
            image.at(x, y, 1) = std::numeric_limits<float>::quiet_NaN();
        }
    }
    std::vector<double> usable_noise;
    std::vector<double> quieter_noise;
    for (std::size_t i = 0; i < size.count(); ++i) {
        if (std::isfinite(image.plane(1)[i])) {
            usable_noise.push_back(brightness_noise[i]);
            if (!noisier(i)) {
                quieter_noise.push_back(brightness_noise[i]);
            }
        }
    }
    const double direct = starbench::test::robust_sigma(usable_noise);
    const double known = noise / std::sqrt(3.0);
    return KnownBrightnessNoise{.measured = starbench::detail::brightness_noise(image, {}) / direct,
                                .direct = direct / known,
                                .quieter = starbench::test::robust_sigma(quieter_noise) / known};
}

} // namespace

TEST_CASE("multiscale brightness noise meets the known noise of the brightness",
          "[brightness_guard]") {
    // The noise of I1 is the channel noise over the root of 3, and its robust width is taken
    // directly from the noise of I1 alone, at the usable pixels (known_brightness_noise). The
    // image has more pairs than the measurement takes, so that the sampling across the whole
    // image is checked as well: a quarter of the image has twice the noise of the rest, once the
    // top quarter of the rows and once the right quarter of the columns. A measurement that took
    // its pairs from the first rows alone would find about 1.6 times the width of the whole
    // image, and one that took them from the left half alone the width of the quieter part,
    // about a seventh below it.
    for (const bool across : {false, true}) {
        for (const double blur : {0.0, 0.8}) {
            for (const unsigned seed : {11U, 12U, 13U}) {
                CAPTURE(across, blur, seed);
                const KnownBrightnessNoise found = known_brightness_noise(blur, seed, across);
                CAPTURE(found.quieter, found.direct, found.measured);
                CHECK(std::abs(found.quieter - 1.0) < 0.02);
                CHECK(found.direct > 1.08);
                // Over seeds 11 to 40 the measurement lay within 0.970 to 1.016 of the direct
                // width for white noise and within 0.971 to 1.048 for blurred noise, whose fitted
                // blur follows the sampling of the pairs more strongly, with the noisier rows;
                // with the noisier columns within 0.970 to 1.012 and 0.934 to 1.042. The direct
                // width was 1.15 to 1.18 times the noise of the quieter part.
                CHECK(std::abs(found.measured - 1.0) < (blur > 0.0 ? 0.08 : 0.05));
            }
        }
    }
}

TEST_CASE("multiscale brightness noise beside a border of black matches the reference",
          "[brightness_guard]") {
    // The two images of multiscale_reference.h with a border of black. The reference marks the
    // areas without noise from the rule as neighbour_noise.h describes it, and the engine marks
    // the same samples of their brightness. The noise of the small image is that of the
    // checkerboard alone; the large one leaves fewer than a quarter of its pairs, so that the
    // engine measures its whole plane instead of the sample of pairs, which alone would miss the
    // noise by a per cent or more.
    for (const bool large : {false, true}) {
        CAPTURE(large);
        const Size size =
            large ? starbench::test::large_border_size : starbench::test::small_border_size;
        const std::vector<std::vector<float>> planes =
            large ? starbench::test::large_border_image() : starbench::test::small_border_image();
        Image image(size.width, size.height, 3);
        std::vector<float> brightness(size.count());
        std::vector<double> exact(size.count());
        for (std::size_t c = 0; c < 3; ++c) {
            std::copy(planes[c].begin(), planes[c].end(), image.plane(c).begin());
        }
        for (std::size_t i = 0; i < size.count(); ++i) {
            exact[i] = (static_cast<double>(planes[0][i]) + planes[1][i] + planes[2][i]) / 3.0;
            brightness[i] = static_cast<float>(exact[i]);
        }
        const std::vector<std::uint8_t> marks =
            starbench::detail::flat_samples(brightness, PlaneSize{size.width, size.height}, {}, {});
        const std::vector<std::uint8_t> expected = starbench::test::reference_flat_samples(
            std::vector<double>(brightness.begin(), brightness.end()), size);
        REQUIRE(marks.size() == expected.size());
        CHECK(marks == expected);
        CHECK(std::count(expected.begin(), expected.end(), 1) ==
              static_cast<std::ptrdiff_t>((large ? 170 : 8) * size.height));
        const double sigma = starbench::test::reference_brightness_noise(exact, size);
        const double measured = starbench::detail::brightness_noise(image, {});
        CAPTURE(sigma, measured);
        CHECK(sigma > 0.0);
        CHECK(std::abs(measured / sigma - 1.0) < 1e-5);
    }
}
