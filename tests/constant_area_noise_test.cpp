// SPDX-License-Identifier: GPL-3.0-or-later

// Areas without noise (multiscale/neighbour_noise.h): a border of one value, a ring, the corners
// of a rotated frame and clipped star cores take no part in the noise measurement; quantised
// noise does; and end to end, Faint Stars, Unsharp Mask, Wavelet Sharpening and Multiscale Detail
// beside a border of zeros behave as without it.

#include "multiscale/neighbour_noise.h"
#include "multiscale/noise_level.h"
#include "multiscale/opponent_colour.h"
#include "multiscale_reference.h"
#include "process/float_result.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/multiscale_detail.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::detail::PlaneSize;
using starbench::test::Size;

ExecutionContext threads(unsigned count) {
    ExecutionContext context;
    context.thread_limit = count;
    return context;
}

constexpr Size field{.width = 400, .height = 300};
constexpr PlaneSize plane_size{.width = field.width, .height = field.height};
constexpr double sky = 0.1;
constexpr double noise = 0.002;

/// A shape of the constant area: whether pixel (x, y) lies in it, for a share of the image.
using Shape = std::function<std::vector<std::uint8_t>(double share)>;

std::vector<std::uint8_t> mask_of(const std::function<bool(double x, double y)>& inside) {
    std::vector<std::uint8_t> mask(field.count());
    for (std::size_t y = 0; y < field.height; ++y) {
        for (std::size_t x = 0; x < field.width; ++x) {
            mask[y * field.width + x] =
                inside(static_cast<double>(x), static_cast<double>(y)) ? 1 : 0;
        }
    }
    return mask;
}

double share_of(const std::vector<std::uint8_t>& mask) {
    return static_cast<double>(std::count(mask.begin(), mask.end(), std::uint8_t{1})) /
           static_cast<double>(mask.size());
}

/// The smallest scale in [0, 4] of the shape whose mask covers at least the share (bisection).
std::vector<std::uint8_t>
scaled(double share, const std::function<std::vector<std::uint8_t>(double scale)>& shape) {
    double low = 0.0;
    double high = 4.0;
    for (int step = 0; step < 40; ++step) {
        const double middle = 0.5 * (low + high);
        (share_of(shape(middle)) < share ? low : high) = middle;
    }
    return shape(high);
}

std::vector<std::uint8_t> strip(double share) {
    const double width = share * static_cast<double>(field.width);
    return mask_of([&](double x, double) { return x < width; });
}

std::vector<std::uint8_t> ring(double share) {
    return scaled(share, [](double scale) {
        const double t = scale * 40.0;
        return mask_of([&](double x, double y) {
            return x < t || y < t || x >= static_cast<double>(field.width) - t ||
                   y >= static_cast<double>(field.height) - t;
        });
    });
}

/// Outside a rectangle turned by 23 degrees about the centre: a triangle in each corner and,
/// for larger shares, the sides.
std::vector<std::uint8_t> rotated(double share) {
    const double angle = 23.0 * std::numbers::pi / 180.0;
    const double cx = 0.5 * static_cast<double>(field.width - 1);
    const double cy = 0.5 * static_cast<double>(field.height - 1);
    return scaled(share, [&](double scale) {
        const double half_width = (2.0 - scale) * 0.5 * static_cast<double>(field.width);
        const double half_height = (2.0 - scale) * 0.5 * static_cast<double>(field.height);
        return mask_of([&](double x, double y) {
            const double u = (x - cx) * std::cos(angle) + (y - cy) * std::sin(angle);
            const double v = -(x - cx) * std::sin(angle) + (y - cy) * std::cos(angle);
            return std::abs(u) > half_width || std::abs(v) > half_height;
        });
    });
}

/// Discs of radius 2.5 to 7 at places of a fixed sequence, until they cover the share.
std::vector<std::uint8_t> cores(double share) {
    std::vector<std::uint8_t> mask(field.count(), 0);
    std::uint64_t state = 12345;
    const auto uniform = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11U) / 9007199254740992.0;
    };
    while (share_of(mask) < share) {
        const double radius = 2.5 + 4.5 * uniform();
        const double cx = uniform() * static_cast<double>(field.width);
        const double cy = uniform() * static_cast<double>(field.height);
        const auto x0 = static_cast<std::size_t>(std::max(0.0, cx - radius));
        const auto y0 = static_cast<std::size_t>(std::max(0.0, cy - radius));
        for (std::size_t y = y0; y < field.height && static_cast<double>(y) <= cy + radius; ++y) {
            for (std::size_t x = x0; x < field.width && static_cast<double>(x) <= cx + radius;
                 ++x) {
                const double dx = static_cast<double>(x) - cx;
                const double dy = static_cast<double>(y) - cy;
                if (dx * dx + dy * dy <= radius * radius) {
                    mask[y * field.width + x] = 1;
                }
            }
        }
    }
    return mask;
}

/// A noisy plane of the field with the area set to value, and the mask of the rest.
struct Plane {
    std::vector<float> samples;
    std::vector<std::uint8_t> rest;
};

Plane plane_with(const std::vector<std::uint8_t>& area, float value, unsigned seed,
                 double blur = 0.0) {
    std::vector<double> z(field.count(), 0.0);
    const std::vector<float> white = starbench::test::with_noise(z, 1.0, seed);
    std::copy(white.begin(), white.end(), z.begin());
    if (blur > 0.0) {
        z = starbench::test::separable_convolution(z, field,
                                                   starbench::test::gaussian_weights(blur), {});
        double squares = 0.0;
        for (const double v : z) {
            squares += v * v;
        }
        const double scale = std::sqrt(static_cast<double>(z.size()) / squares);
        for (double& v : z) {
            v *= scale;
        }
    }
    Plane plane{std::vector<float>(field.count()), std::vector<std::uint8_t>(field.count())};
    for (std::size_t i = 0; i < field.count(); ++i) {
        plane.samples[i] = area[i] != 0 ? value : static_cast<float>(sky + noise * z[i]);
        plane.rest[i] = area[i] != 0 ? 0 : 1;
    }
    return plane;
}

const std::array<double, 5> shares{0.1, 0.3, 0.5, 0.8, 0.95};

const std::vector<std::pair<const char*, Shape>>& shapes() {
    static const std::vector<std::pair<const char*, Shape>> list{
        {"strip", strip}, {"ring", ring}, {"rotated", rotated}, {"cores", cores}};
    return list;
}

TEST_CASE("constant areas: the noise of a plane is that of the rest, whatever the area's shape",
          "[constant_area]") {
    for (const auto& [name, shape] : shapes()) {
        for (const double share : shares) {
            const std::vector<std::uint8_t> area = shape(share);
            for (const float value : {0.0F, 0.37F, static_cast<float>(sky)}) {
                for (const double blur : {0.0, 0.7}) {
                    const Plane plane = plane_with(area, value, 901, blur);
                    const auto measured =
                        starbench::detail::neighbour_noise(plane.samples, plane_size, {}, {});
                    const auto rest = starbench::detail::neighbour_noise(plane.samples, plane_size,
                                                                         plane.rest, {});
                    CAPTURE(name, share, share_of(area), value, blur, measured.sigma, rest.sigma);
                    CHECK(std::abs(measured.sigma / rest.sigma - 1.0) < 0.05);
                    CHECK(std::abs(rest.sigma / noise - 1.0) < (share < 0.9 ? 0.06 : 0.1));
                }
            }
        }
    }
}

/// An RGB image of independent channel noise around sky with the area set to a value per
/// channel, and its brightness plane.
Image rgb_with(const std::vector<std::uint8_t>& area, const std::array<float, 3>& values) {
    Image image(field.width, field.height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const Plane plane = plane_with(area, values.at(c), 911 + static_cast<unsigned>(c));
        std::copy(plane.samples.begin(), plane.samples.end(), image.plane(c).begin());
    }
    return image;
}

std::vector<float> brightness_of(const Image& image) {
    std::vector<float> plane(image.plane_size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = starbench::detail::float_result(
            starbench::detail::to_opponent(image.plane(0)[i], image.plane(1)[i], image.plane(2)[i])
                .i1);
    }
    return plane;
}

TEST_CASE("constant areas: the sky noise of the brightness of a colour image is that of the rest",
          "[constant_area]") {
    // The brightness takes at most 32768 pairs per lag, so at 95 per cent about 1600 fall on the
    // rest: the sampling alone moves the result by a few per cent there.
    for (const auto& [name, shape] : shapes()) {
        for (const double share : shares) {
            const std::vector<std::uint8_t> area = shape(share);
            for (const auto& values : {std::array{0.0F, 0.0F, 0.0F}, std::array{0.2F, 0.05F, 0.4F},
                                       std::array{0.1F, 0.1F, 0.1F}}) {
                const Image image = rgb_with(area, values);
                const double measured = starbench::detail::brightness_noise(image, threads(1));
                std::vector<std::uint8_t> rest(area.size());
                for (std::size_t i = 0; i < area.size(); ++i) {
                    rest[i] = area[i] != 0 ? 0 : 1;
                }
                const double alone =
                    starbench::detail::neighbour_noise(brightness_of(image), plane_size, rest, {})
                        .sigma;
                CAPTURE(name, share, values[1], measured, alone);
                CHECK(std::abs(measured / alone - 1.0) < (share < 0.9 ? 0.05 : 0.08));
                CHECK(measured == starbench::detail::brightness_noise(image, threads(4)));
            }
        }
    }
}

TEST_CASE("constant areas: the brightness of an image flat almost everywhere is measured whole",
          "[constant_area]") {
    // A noisy square in a corner of an image of zeros: the sampled pairs that fall on it are too
    // few, and the brightness is measured on the whole plane instead.
    constexpr std::size_t side = 4096;
    for (const std::size_t patch : {16U, 32U, 64U}) {
        Image image(side, side, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto z = starbench::test::with_noise(std::vector<double>(patch * patch, 0.0),
                                                       noise, 41 + static_cast<unsigned>(c));
            std::fill(image.plane(c).begin(), image.plane(c).end(), 0.0F);
            for (std::size_t y = 0; y < patch; ++y) {
                std::copy_n(z.begin() + static_cast<std::ptrdiff_t>(y * patch), patch,
                            image.plane(c).begin() + static_cast<std::ptrdiff_t>(y * side));
            }
        }
        std::vector<float> square(patch * patch);
        for (std::size_t y = 0; y < patch; ++y) {
            for (std::size_t x = 0; x < patch; ++x) {
                square[y * patch + x] = starbench::detail::float_result(
                    starbench::detail::to_opponent(image.at(x, y, 0), image.at(x, y, 1),
                                                   image.at(x, y, 2))
                        .i1);
            }
        }
        const double alone =
            starbench::detail::neighbour_noise(square, PlaneSize{patch, patch}, {}, {}).sigma;
        const double measured = starbench::detail::brightness_noise(image, threads(4));
        CAPTURE(patch, measured, alone);
        CHECK(std::abs(measured / alone - 1.0) < 0.05);
        CHECK(measured == starbench::detail::brightness_noise(image, threads(1)));
    }
}

TEST_CASE("constant areas: the brightness and a plane mark the same samples, to the bit",
          "[constant_area]") {
    // The mark of each sample decided from the samples about it, as brightness_noise decides it,
    // is the whole-plane mark, at any number of threads. Small enough for the brightness to take
    // every pair: then both measurements are the same too.
    constexpr Size small{.width = 120, .height = 110};
    constexpr PlaneSize small_size{.width = small.width, .height = small.height};
    std::uint64_t state = 99;
    const auto uniform = [&state]() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11U) / 9007199254740992.0;
    };
    for (int round = 0; round < 12; ++round) {
        Image image(small.width, small.height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto z = starbench::test::with_noise(std::vector<double>(small.count(), sky),
                                                       noise, 300 + static_cast<unsigned>(round));
            std::copy(z.begin(), z.end(), image.plane(c).begin());
        }
        // Rectangles of one value, some at the borders, some only 4 to 6 wide, a few discs,
        // single NaN and infinite samples, and runs that touch each other.
        for (int k = 0; k < 10; ++k) {
            const auto x0 = static_cast<std::size_t>(uniform() * small.width);
            const auto y0 = static_cast<std::size_t>(uniform() * small.height);
            const auto w = static_cast<std::size_t>(2 + uniform() * (k < 5 ? 6 : 40));
            const auto h = static_cast<std::size_t>(2 + uniform() * (k < 5 ? 6 : 40));
            const float value = k % 3 == 0 ? 0.0F : static_cast<float>(uniform());
            const bool disc = k % 4 == 1;
            for (std::size_t y = y0; y < std::min(small.height, y0 + h); ++y) {
                for (std::size_t x = x0; x < std::min(small.width, x0 + w); ++x) {
                    const double dx =
                        (static_cast<double>(x - x0) + 0.5) / static_cast<double>(w) - 0.5;
                    const double dy =
                        (static_cast<double>(y - y0) + 0.5) / static_cast<double>(h) - 0.5;
                    if (!disc || dx * dx + dy * dy <= 0.25) {
                        for (std::size_t c = 0; c < 3; ++c) {
                            image.at(x, y, c) = value;
                        }
                    }
                }
            }
        }
        image.at(5, 5, 1) = std::numeric_limits<float>::quiet_NaN();
        image.at(60, 30, 0) = std::numeric_limits<float>::infinity();
        const std::vector<float> plane = brightness_of(image);
        std::vector<std::uint8_t> usable(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            usable[i] = std::isfinite(plane[i]) ? 1 : 0;
        }
        const auto measured = starbench::detail::neighbour_noise(plane, small_size, usable, {});
        CAPTURE(round, measured.sigma);
        CHECK(starbench::detail::brightness_noise(image, {}) == measured.sigma);
        const auto flat = starbench::detail::flat_samples(plane, small_size, usable, threads(1));
        REQUIRE_FALSE(flat.empty());
        for (const unsigned count : {2U, 3U, 5U, 8U}) {
            CHECK(flat ==
                  starbench::detail::flat_samples(plane, small_size, usable, threads(count)));
        }
        std::size_t differ = 0;
        for (std::size_t y = 0; y < small.height; ++y) {
            for (std::size_t x = 0; x < small.width; ++x) {
                const bool local = starbench::detail::flat_sample(plane, small_size, usable, x, y);
                differ += local != (flat[y * small.width + x] != 0) ? 1U : 0U;
            }
        }
        CHECK(differ == 0);
    }
    // Large areas of every shape, and with blur.
    for (const auto& [name, shape] : shapes()) {
        const Plane plane = plane_with(shape(0.3), 0.0F, 907, 0.7);
        const auto flat =
            starbench::detail::flat_samples(plane.samples, plane_size, {}, threads(3));
        REQUIRE(flat.size() == field.count());
        std::size_t differ = 0;
        for (std::size_t i = 0; i < field.count(); ++i) {
            const bool local = starbench::detail::flat_sample(plane.samples, plane_size, {},
                                                              i % field.width, i / field.width);
            differ += local != (flat[i] != 0) ? 1U : 0U;
        }
        CAPTURE(name);
        CHECK(differ == 0);
    }
}

/// The three measurements of quantised noise as they were before the rule (bits of the build
/// without it, which this build gives too): sigma of neighbour_noise of the first channel,
/// brightness_noise of three such channels and the offset and slope of measure_noise_level.
struct Quantised {
    double offset; // of the sky from a whole step, in steps
    double steps;
    double levels; // the noise, in steps
    std::array<double, 4> before;
};

const std::array<Quantised, 10>& quantised_cases() {
    static const std::array<Quantised, 10> cases{{
        {0.5,
         255.0,
         0.3,
         {0x1.0d6e852608a6ap-8, 0x1.673e06dd60de3p-10, -0x1.19f825d69ec87p-12,
          0x1.68c502b8f7d23p-9}},
        {0.5, 255.0, 1.0, {0x1.0d6e852608a6ap-8, 0x1.673e06dd60de3p-9, 0x1.3fca51fe305f2p-13, 0.0}},
        {0.5, 255.0, 3.0, {0x1.9425c7b90cfap-7, 0x1.c10d8894b915cp-8, 0x1.d7d6b774ce991p-12, 0.0}},
        {0.5,
         65535.0,
         0.3,
         {0x1.0c6117ad43b5bp-16, 0x1.657d5489cb31p-18, -0x1.278ea9ee02d7bp-20,
          0x1.717a8be90aa04p-17}},
        {0.5,
         65535.0,
         1.0,
         {0x1.0c6117ad43b5bp-16, 0x1.65c06ccfb681ep-17, 0x1.5172171d8ad33p-21, 0.0}},
        {0.5,
         65535.0,
         3.0,
         {0x1.9291a383e5908p-15, 0x1.bf414e151ef6ap-16, 0x1.25cf75b3dc056p-20, 0.0}},
        {0.0, 255.0, 1.0, {0x1.0d6e852608a6ap-8, 0x1.673e06dd60de3p-9, 0x1.40197779d5cadp-13, 0.0}},
        {0.0, 255.0, 3.0, {0x1.9425c7b90cfap-7, 0x1.c10d8894b915cp-8, 0x1.32030a3cefedep-11, 0.0}},
        {0.0,
         65535.0,
         1.0,
         {0x1.0c6117ad43b5bp-16, 0x1.65c06ccfb681ep-17, 0x1.2ce594113ce15p-21, 0.0}},
        {0.0,
         65535.0,
         3.0,
         {0x1.9291a383e5908p-15, 0x1.bf414e151ef6ap-16, 0x1.d5291f8841fd9p-20, 0.0}},
    }};
    return cases;
}

TEST_CASE("constant areas: quantised noise and noise without such areas are measured as before",
          "[constant_area]") {
    // No block of 25 equal samples arises by chance here, so no sample is left out and each of the
    // three measurements gives what it gave before the rule. Skies halfway between two steps and on
    // a whole step; noise of a third of a step on a whole step is a limit (below).
    for (const Quantised& c : quantised_cases()) {
        // A sky of 0.1 lies halfway between two steps of 8 and of 16 bits.
        const double level = c.offset == 0.5 ? sky : std::floor(sky * c.steps) / c.steps;
        Image image(field.width, field.height, 3);
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const auto z = starbench::test::with_noise(std::vector<double>(field.count(), 0.0),
                                                       c.levels / c.steps,
                                                       51 + static_cast<unsigned>(channel));
            for (std::size_t i = 0; i < field.count(); ++i) {
                image.plane(channel)[i] =
                    static_cast<float>(std::round((level + z[i]) * c.steps) / c.steps);
            }
        }
        const auto plane = image.plane(0);
        CAPTURE(c.offset, c.steps, c.levels);
        CHECK(starbench::detail::flat_samples(plane, plane_size, {}, {}).empty());
        std::vector<float> levels(field.count());
        const auto function =
            starbench::detail::measure_noise_level(plane, plane_size, {}, levels, threads(1));
        const std::array<double, 4> now{
            starbench::detail::neighbour_noise(plane, plane_size, {}, {}).sigma,
            starbench::detail::brightness_noise(image, {}), function.offset, function.slope};
        CHECK(function.fitted);
        for (std::size_t k = 0; k < now.size(); ++k) {
            CAPTURE(k, now.at(k), c.before.at(k));
            // The same bits here; a little room for the mathematical functions of other systems.
            CHECK(std::abs(now.at(k) - c.before.at(k)) <= 1e-12 * std::abs(c.before.at(k)));
        }
    }
    const Plane noisy = plane_with(std::vector<std::uint8_t>(field.count(), 0), 0.0F, 5);
    CHECK(starbench::detail::flat_samples(noisy.samples, plane_size, {}, {}).empty());
    // A plane of one value, one value but a single sample, and a few blocks: nothing or too little
    // is left, and the result is 0 as without the rule.
    std::vector<float> constant(field.count(), 0.25F);
    CHECK(starbench::detail::neighbour_noise(constant, plane_size, {}, {}).sigma == 0.0);
    constant[field.count() / 2 + 7] = 0.5F;
    CHECK(starbench::detail::neighbour_noise(constant, plane_size, {}, {}).sigma == 0.0);
    Image grey(64, 48, 3);
    for (float& sample : grey.samples()) {
        sample = 0.125F;
    }
    CHECK(starbench::detail::brightness_noise(grey, {}) == 0.0);
    // Narrower than a block: a strip of 4 columns stays in, and so do runs of 4.
    std::vector<float> narrow = noisy.samples;
    for (std::size_t y = 0; y < field.height; ++y) {
        for (std::size_t x = 100; x < 104; ++x) {
            narrow[y * field.width + x] = 0.0F;
        }
    }
    CHECK(starbench::detail::flat_samples(narrow, plane_size, {}, {}).empty());
    for (std::size_t x = 104; x < 105; ++x) {
        for (std::size_t y = 0; y < 5; ++y) {
            narrow[y * field.width + x] = 0.0F;
        }
    }
    const auto flat = starbench::detail::flat_samples(narrow, plane_size, {}, {});
    REQUIRE_FALSE(flat.empty());
    // The block of columns 100 to 104 in rows 0 to 4, grown two rows down the strip.
    CHECK(std::count(flat.begin(), flat.end(), std::uint8_t{1}) == 25 + 2 * 4);
}

TEST_CASE("constant areas: the limits of the rule, as they are", "[constant_area]") {
    // Each case is a limit of the rule, fixed here as it is and not a promise: areas a block of
    // 5 x 5 cannot reach take part in the measurement, and where most differences are 0 the
    // noise measured is 0.
    using starbench::detail::flat_samples;
    using starbench::detail::neighbour_noise;
    const Plane noisy = plane_with(std::vector<std::uint8_t>(field.count(), 0), 0.0F, 23);
    const double alone = neighbour_noise(noisy.samples, plane_size, {}, {}).sigma;
    REQUIRE(std::abs(alone / noise - 1.0) < 0.03);
    const auto with = [&](const std::function<float(std::size_t x, std::size_t y, float v)>& set) {
        std::vector<float> plane = noisy.samples;
        for (std::size_t y = 0; y < field.height; ++y) {
            for (std::size_t x = 0; x < field.width; ++x) {
                plane[y * field.width + x] = set(x, y, plane[y * field.width + x]);
            }
        }
        return plane;
    };
    // A limit: strips of zeros 4 columns wide in every 8 columns, half the image, are no area
    // without noise, and their zero differences take the noise measured to 0.
    const auto strips =
        with([](std::size_t x, std::size_t, float v) { return x % 8 < 4 ? 0.0F : v; });
    CHECK(flat_samples(strips, plane_size, {}, {}).empty());
    CHECK(neighbour_noise(strips, plane_size, {}, {}).sigma == 0.0);
    // A limit: the thin tip of a triangle of zeros. A block covers the rows from the first that
    // holds 5 samples of the area (row 17), two steps reach two rows more, and the 32 samples of
    // rows 1 to 14 take part.
    const auto inside = [](std::size_t x, std::size_t y) {
        return static_cast<double>(x) < 0.25 * static_cast<double>(y);
    };
    const auto triangle =
        with([&](std::size_t x, std::size_t y, float v) { return inside(x, y) ? 0.0F : v; });
    const auto tip = flat_samples(triangle, plane_size, {}, {});
    REQUIRE(tip.size() == field.count());
    std::size_t left = 0;
    std::size_t last = 0;
    for (std::size_t y = 0; y < field.height; ++y) {
        for (std::size_t x = 0; x < field.width; ++x) {
            if (inside(x, y) && tip[y * field.width + x] == 0) {
                ++left;
                last = y;
            }
        }
    }
    CHECK(left == 32);
    CHECK(last == 14);
    // A limit: zeros over three fifths of the image with an unusable sample in every fifth row
    // and column hold no complete block, and the noise measured is 0. Without the holes, or with
    // the whole area unusable, the noise is that of the rest.
    const auto zeros = [&](std::size_t holes) {
        std::vector<float> plane = noisy.samples;
        std::vector<std::uint8_t> usable(field.count(), 1);
        for (std::size_t y = 0; y < field.height; ++y) {
            for (std::size_t x = 0; x < field.width * 3 / 5; ++x) {
                const bool hole = holes == 2 || (holes == 1 && (x % 5 == 4 || y % 5 == 4));
                plane[y * field.width + x] = hole ? std::numeric_limits<float>::quiet_NaN() : 0.0F;
                usable[y * field.width + x] = hole ? 0 : 1;
            }
        }
        return neighbour_noise(plane, plane_size, usable, {}).sigma;
    };
    CHECK(zeros(1) == 0.0);
    CHECK(std::abs(zeros(0) / alone - 1.0) < 0.03);
    CHECK(std::abs(zeros(2) / alone - 1.0) < 0.03);
    // A limit: squares of 0.1 and 0.101 of side 4 over three fifths of the image hold no block,
    // and the noise measured is 0; of side 5 they are areas without noise.
    for (const std::size_t side : {4U, 5U}) {
        const auto squares = with([&](std::size_t x, std::size_t y, float v) {
            return x >= 240 ? v : ((x / side + y / side) % 2 != 0 ? 0.101F : 0.1F);
        });
        const double sigma = neighbour_noise(squares, plane_size, {}, {}).sigma;
        CAPTURE(side, sigma);
        CHECK(flat_samples(squares, plane_size, {}, {}).empty() == (side == 4));
        CHECK((side == 4 ? sigma == 0.0 : std::abs(sigma / alone - 1.0) < 0.03));
    }
    // A limit: a sky on a whole step of 8 bits. Below about half a step of noise more than half
    // the differences are 0 and the noise measured is 0; a little more noise gives the full
    // estimate at once. Where the jump falls depends on the field: between 0.5 and 0.52 here.
    for (const double levels : {0.3, 0.5, 0.52, 0.6}) {
        const auto z = starbench::test::with_noise(std::vector<double>(field.count(), 0.0),
                                                   levels / 255.0, 51);
        std::vector<float> plane(field.count());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            plane[i] = static_cast<float>(std::round((25.0 / 255.0 + z[i]) * 255.0) / 255.0);
        }
        const double steps = neighbour_noise(plane, plane_size, {}, {}).sigma * 255.0;
        CAPTURE(levels, steps);
        CHECK((levels <= 0.5 ? steps == 0.0 : std::abs(steps - 1.048) < 0.002));
    }
}

TEST_CASE("constant areas: small planes, cancellation and wrong sizes", "[constant_area]") {
    // Narrower than a block: nothing is marked, progress still runs to 1, and a cancellation
    // is seen.
    const std::vector<float> small(12, 0.0F);
    const PlaneSize size{.width = 4, .height = 3};
    std::vector<double> fractions;
    ExecutionContext context;
    context.progress = [&](double f) { fractions.push_back(f); };
    CHECK(starbench::detail::flat_samples(small, size, {}, context).empty());
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    std::atomic<bool> stop{true};
    context.cancel = &stop;
    CHECK_THROWS_AS(starbench::detail::flat_samples(small, size, {}, context),
                    starbench::ProcessCancelled);
    // Spans that do not hold the plane are refused.
    const std::vector<std::uint8_t> usable(11, 1);
    CHECK_THROWS_AS(starbench::detail::flat_samples(small, size, usable, {}),
                    std::invalid_argument);
    CHECK_THROWS_AS(starbench::detail::flat_samples(std::span(small).first(11), size, {}, {}),
                    std::invalid_argument);
    CHECK_THROWS_AS(starbench::detail::flat_sample(small, size, {}, 4, 0), std::invalid_argument);
}

TEST_CASE("constant areas: the noise level leaves a constant area at the level of the sky out",
          "[constant_area]") {
    // A strip at the sky's own level made the bins of the sky look quiet and the factor of the
    // noisy part large; without its samples the factor stays 1 on the sky.
    for (const double share : {0.4, 0.8}) {
        const Plane plane = plane_with(strip(share), static_cast<float>(sky), 17);
        std::vector<float> level(field.count());
        const auto function = starbench::detail::measure_noise_level(plane.samples, plane_size,
                                                                     plane.rest, level, threads(1));
        const auto measured = starbench::detail::measure_noise_level(plane.samples, plane_size, {},
                                                                     level, threads(1));
        CAPTURE(share, function.offset, measured.offset, function.slope, measured.slope);
        CHECK(measured.fitted == function.fitted);
        CHECK(measured.offset == function.offset);
        CHECK(measured.slope == function.slope);
        const std::size_t inside = 10 * field.width + 5;
        CHECK(std::isnan(level[inside]));
    }
}

// End to end. Each image has a border of zeros on its left side; the sky beyond is compared with
// the same image without the border.

Image grey_sky(double share, unsigned seed) {
    Image image(512, 512, 1);
    const auto z =
        starbench::test::with_noise(std::vector<double>(image.plane_size(), sky), noise, seed);
    std::copy(z.begin(), z.end(), image.plane(0).begin());
    const auto border = static_cast<std::size_t>(share * 512.0);
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < border; ++x) {
            image.at(x, y, 0) = 0.0F;
        }
    }
    return image;
}

TEST_CASE("constant areas: Faint Stars lifts no noise beside a border of zeros",
          "[constant_area][faint_stars]") {
    // What the same sky without a border gets (a false peak of noise now and then at the default
    // threshold) and nothing more: beyond the border only samples that change without it change,
    // and the border keeps its zeros.
    const auto* process = starbench::find_process("faint_stars");
    REQUIRE(process != nullptr);
    const auto changes = [&](double share, unsigned seed) {
        const Image input = grey_sky(share, seed);
        Image result = input;
        process->apply(result, process->default_parameters());
        std::vector<std::uint8_t> changed(input.sample_count());
        for (std::size_t i = 0; i < input.sample_count(); ++i) {
            changed[i] = input.samples()[i] != result.samples()[i] ? 1 : 0;
        }
        return changed;
    };
    for (const unsigned seed : {61U, 62U, 63U, 64U}) {
        const auto without = changes(0.0, seed);
        for (const double share : {0.1, 0.3, 0.4, 0.6}) {
            const auto changed = changes(share, seed);
            const auto border = static_cast<std::size_t>(share * 512.0);
            std::size_t extra = 0;
            std::size_t inside = 0;
            for (std::size_t i = 0; i < changed.size(); ++i) {
                if (i % 512 >= border) {
                    extra += changed[i] > without[i] ? 1U : 0U;
                } else {
                    inside += changed[i];
                }
            }
            const auto before = static_cast<std::size_t>(
                std::count(without.begin(), without.end(), std::uint8_t{1}));
            CAPTURE(seed, share, extra, inside, before);
            CHECK(extra == 0);
            CHECK(inside == 0);
        }
    }
}

TEST_CASE("constant areas: Faint Stars lifts the stars beside a constant area at the sky level",
          "[constant_area][faint_stars]") {
    const auto* process = starbench::find_process("faint_stars");
    REQUIRE(process != nullptr);
    for (const double share : {0.0, 0.6, 0.8}) {
        constexpr Size size{.width = 512, .height = 512};
        const auto border = static_cast<std::size_t>(share * 512.0);
        std::vector<starbench::test::Star> stars;
        for (std::size_t y = 24; y + 24 < size.height; y += 32) {
            for (std::size_t x = border + 24; x + 24 < size.width; x += 32) {
                stars.push_back({static_cast<double>(x), static_cast<double>(y), 8.0 * noise, 1.5});
            }
        }
        const auto noisy =
            starbench::test::with_noise(starbench::test::star_field(size, sky, stars), noise, 3);
        Image input(size.width, size.height, 1);
        std::copy(noisy.begin(), noisy.end(), input.plane(0).begin());
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < border; ++x) {
                input.at(x, y, 0) = static_cast<float>(sky);
            }
        }
        Image result = input;
        process->apply(result, process->default_parameters());
        double gains = 0.0;
        for (const auto& star : stars) {
            const auto x = static_cast<std::size_t>(star.x);
            const auto y = static_cast<std::size_t>(star.y);
            gains += (result.at(x, y, 0) - sky) / (input.at(x, y, 0) - sky);
        }
        const double gain = gains / static_cast<double>(stars.size());
        CAPTURE(share, stars.size(), gain);
        CHECK(gain > 1.9);
    }
}

/// Independent channel noise of 0.001 about 0, the left share of the image 0 in every channel.
Image colour_sky(double share) {
    Image image(600, 400, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto z = starbench::test::with_noise(std::vector<double>(image.plane_size(), 0.0),
                                                   0.001, 71 + static_cast<unsigned>(c));
        std::copy(z.begin(), z.end(), image.plane(c).begin());
    }
    const auto border = static_cast<std::size_t>(share * 600.0);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 400; ++y) {
            for (std::size_t x = 0; x < border; ++x) {
                image.at(x, y, c) = 0.0F;
            }
        }
    }
    return image;
}

/// The spread of R - B beyond the border and 20 pixels from it and the edges.
double colour_spread(const Image& image, double share) {
    const auto first = static_cast<std::size_t>(share * 600.0) + 20;
    double sum = 0.0;
    double squares = 0.0;
    double count = 0.0;
    for (std::size_t y = 20; y + 20 < 400; ++y) {
        for (std::size_t x = first; x + 20 < 600; ++x) {
            const double d = static_cast<double>(image.at(x, y, 0)) - image.at(x, y, 2);
            sum += d;
            squares += d * d;
            count += 1.0;
        }
    }
    return std::sqrt(squares / count - (sum / count) * (sum / count));
}

TEST_CASE("constant areas: brightness-only sharpening keeps the colour noise beside a border",
          "[constant_area][brightness_guard]") {
    for (const char* id : {"unsharp_mask", "wavelet_sharpening", "multiscale_detail"}) {
        const auto* process = starbench::find_process(id);
        REQUIRE(process != nullptr);
        ParameterSet settings = process->default_parameters();
        settings.set_from_text("colour", "brightness");
        if (std::string(id) == "multiscale_detail") {
            settings.set_from_text("layers", "wavelet");
            for (std::size_t j = 0; j < 2; ++j) {
                settings.set(
                    starbench::multiscale_detail_parameter(j, starbench::multiscale_detail_amount),
                    1.0);
            }
        } else {
            settings.set("amount", 1.0);
            if (std::string(id) == "unsharp_mask") {
                settings.set("radius", 1.5);
            } else {
                settings.set("noise_threshold", 0.0);
                settings.set("deringing", 0.0);
            }
        }
        for (const double share : {0.0, 0.4, 0.6}) {
            const Image input = colour_sky(share);
            Image result = input;
            process->apply(result, settings);
            const double ratio = colour_spread(result, share) / colour_spread(input, share);
            CAPTURE(id, share, ratio);
            CHECK(ratio < 1.1);
        }
    }
}

TEST_CASE("constant areas: the thresholds of Multiscale Detail hold beside a border",
          "[constant_area]") {
    // With the thresholds at 3 noise widths the first two layers of pure noise are left out, so
    // the brightness keeps its spread; a measured noise of 0 would let them through.
    const auto* process = starbench::find_process("multiscale_detail");
    REQUIRE(process != nullptr);
    ParameterSet settings = process->default_parameters();
    settings.set_from_text("colour", "brightness");
    settings.set_from_text("layers", "wavelet");
    for (std::size_t j = 0; j < 2; ++j) {
        settings.set(starbench::multiscale_detail_parameter(j, starbench::multiscale_detail_amount),
                     1.0);
        settings.set(
            starbench::multiscale_detail_parameter(j, starbench::multiscale_detail_threshold), 3.0);
    }
    for (const double share : {0.0, 0.4, 0.6}) {
        const Image input = colour_sky(share);
        Image result = input;
        process->apply(result, settings);
        const auto first = static_cast<std::size_t>(share * 600.0) + 20;
        double before = 0.0;
        double after = 0.0;
        for (std::size_t y = 20; y + 20 < 400; ++y) {
            for (std::size_t x = first; x + 20 < 600; ++x) {
                double a = 0.0;
                double b = 0.0;
                for (std::size_t c = 0; c < 3; ++c) {
                    a += input.at(x, y, c) / 3.0;
                    b += result.at(x, y, c) / 3.0;
                }
                before += a * a;
                after += b * b;
            }
        }
        const double ratio = std::sqrt(after / before);
        CAPTURE(share, ratio);
        CHECK(ratio < 1.05);
    }
}

// Not run by default: the tables of the report (sigma over the rest's, quantised noise) and the
// time of each measurement on 24 megapixels.
TEST_CASE("constant areas: tables and times", "[.constant_area_table]") {
    for (const auto& [name, shape] : shapes()) {
        for (const double share : shares) {
            const auto area = shape(share);
            const Plane plane = plane_with(area, 0.0F, 901);
            const double measured =
                starbench::detail::neighbour_noise(plane.samples, plane_size, {}, {}).sigma;
            const double rest =
                starbench::detail::neighbour_noise(plane.samples, plane_size, plane.rest, {}).sigma;
            std::puts((std::string(name) + " " + std::to_string(share) + " measured/rest " +
                       std::to_string(measured / rest))
                          .c_str());
        }
    }
    for (const double offset : {0.5, 0.0}) {
        for (const double steps : {255.0, 65535.0}) {
            for (const double levels : {0.3, 1.0, 3.0}) {
                const double level = (std::floor(sky * steps) + offset) / steps;
                const auto z = starbench::test::with_noise(std::vector<double>(field.count(), 0.0),
                                                           levels / steps, 51);
                std::vector<float> plane(field.count());
                for (std::size_t i = 0; i < plane.size(); ++i) {
                    plane[i] = static_cast<float>(std::round((level + z[i]) * steps) / steps);
                }
                const double sigma =
                    starbench::detail::neighbour_noise(plane, plane_size, {}, {}).sigma;
                const auto flat = starbench::detail::flat_samples(plane, plane_size, {}, {});
                std::puts(("quantised steps " + std::to_string(steps) + " offset " +
                           std::to_string(offset) + " levels " + std::to_string(levels) +
                           " sigma/step " + std::to_string(sigma * steps) + " flat " +
                           std::to_string(flat.empty() ? 0.0 : share_of(flat)))
                              .c_str());
            }
        }
    }
    constexpr PlaneSize large{.width = 6000, .height = 4000};
    for (const double share : {0.0, 0.4}) {
        Image image(large.width, large.height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto z = starbench::test::with_noise(std::vector<double>(image.plane_size(), sky),
                                                       noise, 7 + static_cast<unsigned>(c));
            std::copy(z.begin(), z.end(), image.plane(c).begin());
            for (std::size_t y = 0; y < large.height; ++y) {
                for (std::size_t x = 0; x < static_cast<std::size_t>(share * 6000.0); ++x) {
                    image.at(x, y, c) = 0.0F;
                }
            }
        }
        const auto plane = image.plane(0);
        const auto time = [](const std::function<void()>& run) {
            double best = 1e9;
            for (int k = 0; k < 3; ++k) {
                const auto start = std::chrono::steady_clock::now();
                run();
                best = std::min(
                    best, std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
                              .count());
            }
            return best;
        };
        double sink = 0.0;
        const double neighbour = time([&] {
            sink += starbench::detail::neighbour_noise(plane, large, {}, threads(6)).sigma;
        });
        const double brightness =
            time([&] { sink += starbench::detail::brightness_noise(image, threads(6)); });
        std::vector<float> level(image.plane_size());
        const double levels = time([&] {
            sink +=
                starbench::detail::measure_noise_level(plane, large, {}, level, threads(6)).offset;
        });
        std::puts(("24 Mpx share " + std::to_string(share) + ": neighbour_noise " +
                   std::to_string(neighbour) + " s, brightness_noise " +
                   std::to_string(brightness) + " s, measure_noise_level " +
                   std::to_string(levels) + " s (" + std::to_string(sink) + ")")
                      .c_str());
        // All zeros but a noisy corner of 64 x 64: the brightness is measured whole. (With the
        // zeros of the share the corner is zero too.)
        if (share > 0.0) {
            continue;
        }
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < large.height; ++y) {
                for (std::size_t x = y < 64 ? 64 : 0; x < large.width; ++x) {
                    image.at(x, y, c) = 0.0F;
                }
            }
        }
        const double whole =
            time([&] { sink += starbench::detail::brightness_noise(image, threads(6)); });
        std::puts(("24 Mpx flat but a corner: brightness_noise " + std::to_string(whole) + " s (" +
                   std::to_string(sink) + ")")
                      .c_str());
    }
}

} // namespace
