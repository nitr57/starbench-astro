// SPDX-License-Identifier: GPL-3.0-or-later

// gaussian_blur, against the direct two-dimensional convolution in double precision of
// multiscale_reference.h with independently computed Gaussian weights, and beyond radius 100
// (where it goes through the Fourier transform) against the same sums taken row by row and
// column by column in long double.

#include "multiscale/plane_filters.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::Size;

namespace {

const Process& blur() {
    const Process* process = starbench::find_process("gaussian_blur");
    REQUIRE(process != nullptr);
    return *process;
}

/// An image with uniform random samples in 0..1.
Image random_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    for (float& sample : image.samples()) {
        sample = distribution(generator);
    }
    return image;
}

std::vector<double> as_double(std::span<const float> plane) { return {plane.begin(), plane.end()}; }

ParameterSet with_radius(double radius) {
    ParameterSet set = blur().default_parameters();
    set.set("radius", radius);
    return set;
}

} // namespace

TEST_CASE("gaussian_blur declares its parameter", "[gaussian_blur]") {
    const auto& declaration = blur().declaration();
    CHECK(declaration.label == "Gaussian Blur");
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.parameters.size() == 1);
    CHECK(declaration.parameters[0].identifier == "radius");
    CHECK(blur().default_parameters().real("radius") == 2.0);
    ParameterSet set = blur().default_parameters();
    CHECK_THROWS_AS(set.set("radius", 0.2), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("radius", 5001.0), starbench::ParameterError);
    CHECK_NOTHROW(set.set("radius", 5000.0));
    CHECK_NOTHROW(set.set("radius", 101.0));
}

TEST_CASE("gaussian_blur matches the direct convolution", "[gaussian_blur]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        double radius;
    };
    // Small images and radii far beyond the image: the mirror rule reflects again and again.
    for (const Case c : {Case{40, 30, 0.3}, Case{40, 30, 1.0}, Case{40, 30, 2.5}, Case{37, 23, 7.0},
                         Case{1, 1, 2.0}, Case{3, 2, 5.0}, Case{9, 7, 20.0}, Case{1, 17, 1.5}}) {
        CAPTURE(c.width, c.height, c.radius);
        const Image original = random_image(c.width, c.height, 2, 4);
        Image image = original;
        blur().apply(image, with_radius(c.radius));
        const std::vector<double> weights = starbench::test::gaussian_weights(c.radius);
        for (std::size_t channel = 0; channel < 2; ++channel) {
            const std::vector<double> expected = starbench::test::direct_convolution(
                as_double(original.plane(channel)), {c.width, c.height}, weights, 1, {});
            for (std::size_t i = 0; i < expected.size(); ++i) {
                CHECK(std::abs(image.plane(channel)[i] - expected[i]) <= 1e-6);
            }
        }
    }
}

TEST_CASE("gaussian_blur keeps the sum and the level", "[gaussian_blur]") {
    // A constant image stays constant, within float rounding.
    Image constant(30, 20, 1);
    for (float& sample : constant.samples()) {
        sample = 0.37F;
    }
    Image image = constant;
    blur().apply(image, with_radius(3.0));
    for (const float sample : image.plane(0)) {
        CHECK(std::abs(sample - 0.37F) <= 1e-6F);
    }

    // A star far from the borders keeps its flux and spreads: its peak drops.
    const Size size{80, 70};
    const auto field = starbench::test::as_floats(starbench::test::star_field(
        size, 0.0, {starbench::test::Star{.x = 40.0, .y = 35.0, .peak = 1.0, .width = 1.5}}));
    Image star(size.width, size.height, 1);
    std::copy(field.begin(), field.end(), star.plane(0).begin());
    Image blurred = star;
    blur().apply(blurred, with_radius(2.0));
    double before = 0.0;
    double after = 0.0;
    for (std::size_t i = 0; i < size.count(); ++i) {
        before += star.plane(0)[i];
        after += blurred.plane(0)[i];
    }
    CHECK_THAT(after, WithinRel(before, 1e-5));
    // Gaussians add in quadrature: sigma 2.5 instead of 1.5, a peak of 1.5^2 / 2.5^2.
    CHECK_THAT(static_cast<double>(blurred.plane(0)[35 * size.width + 40]),
               WithinRel(1.5 * 1.5 / (2.5 * 2.5), 0.01));
}

TEST_CASE("gaussian_blur leaves special values out", "[gaussian_blur]") {
    Image special = starbench::test::varied_image(31, 23, 3, 6);
    starbench::test::add_special_values(special, 6);
    // Huge finite values are left out so that the comparison with the reference is meaningful.
    for (float& sample : special.samples()) {
        if (std::isfinite(sample) && std::abs(sample) > 100.0F) {
            sample = 0.5F;
        }
    }
    Image result = special;
    blur().apply(result, with_radius(1.5));
    const std::vector<double> weights = starbench::test::gaussian_weights(1.5);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = special.plane(c);
        std::vector<std::uint8_t> usable(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            usable[i] = std::isfinite(plane[i]) ? 1 : 0;
        }
        std::vector<double> values = as_double(plane);
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = usable[i] != 0 ? values[i] : 0.0;
        }
        const std::vector<double> expected = starbench::test::direct_convolution(
            values, {special.width(), special.height()}, weights, 1, usable);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const float out = result.plane(c)[i];
            if (usable[i] == 0) {
                // Special samples keep their values, bit for bit.
                CHECK(std::bit_cast<std::uint32_t>(out) == std::bit_cast<std::uint32_t>(plane[i]));
            } else {
                // The others are the weighted mean of the finite samples around them.
                CHECK(std::abs(out - expected[i]) <= 1e-6);
            }
        }
    }

    // A channel without any finite value stays as it is.
    Image empty(20, 10, 1);
    for (float& sample : empty.samples()) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    Image image = empty;
    blur().apply(image, blur().default_parameters());
    CHECK(starbench::test::identical(image, empty));
}

namespace {

/// One pass of smooth_plane's direct sums over the lines of a plane of n x lines values, value i
/// of line l at i * step + l * line_step: w_0 v_0, then w_k (v_-k + v_k) for k = 1, 2, ..., added
/// up in this order in double precision.
std::vector<double> summed_lines(const std::vector<float>& values, std::size_t n, std::size_t lines,
                                 std::size_t step, std::size_t line_step,
                                 const starbench::detail::SymmetricKernel& kernel) {
    std::vector<double> sums(values.size());
    for (std::size_t l = 0; l < lines; ++l) {
        for (std::size_t i = 0; i < n; ++i) {
            const auto at = [&](std::ptrdiff_t offset) {
                const std::size_t j =
                    starbench::detail::mirror_index(static_cast<std::ptrdiff_t>(i) + offset, n);
                return static_cast<double>(values[j * step + l * line_step]);
            };
            double sum = 0.0;
            sum += kernel.weights[0] * at(0);
            for (std::size_t k = 1; k < kernel.weights.size(); ++k) {
                const auto distance = static_cast<std::ptrdiff_t>(k * kernel.spacing);
                sum += kernel.weights[k] * (at(-distance) + at(distance));
            }
            sums[i * step + l * line_step] = sum;
        }
    }
    return sums;
}

/// The normalised convolution with both sums added up at every sample.
std::vector<float> normalised_convolution(std::span<const float> plane, std::size_t width,
                                          std::size_t height,
                                          std::span<const std::uint8_t> usable,
                                          const starbench::detail::SymmetricKernel& kernel) {
    const auto to_float = [](const std::vector<double>& from) {
        std::vector<float> result(from.size());
        std::transform(from.begin(), from.end(), result.begin(),
                       [](double value) { return static_cast<float>(value); });
        return result;
    };
    std::vector<float> values(plane.size());
    std::vector<float> certainties(plane.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        values[i] = usable[i] != 0 ? plane[i] : 0.0F;
        certainties[i] = usable[i] != 0 ? 1.0F : 0.0F;
    }
    const auto both = [&](const std::vector<float>& from) {
        return summed_lines(to_float(summed_lines(from, width, height, 1, width, kernel)), height,
                            width, width, 1, kernel);
    };
    const std::vector<double> sums = both(values);
    const std::vector<double> weights = both(certainties);
    std::vector<float> result(plane.size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        result[i] = weights[i] > 0.0 ? static_cast<float>(sums[i] / weights[i]) : 0.0F;
    }
    return result;
}

} // namespace

TEST_CASE("smooth_plane gives the same bits as both sums added up at every sample",
          "[gaussian_blur]") {
    using starbench::detail::SymmetricKernel;
    // Gaussians, the kernel of the starlet transform at two spacings, and one with a negative
    // weight, whose sums of weights can be 0 or below.
    const std::vector<SymmetricKernel> kernels = {
        starbench::detail::gaussian_kernel(0.7), starbench::detail::gaussian_kernel(5.0),
        SymmetricKernel{.weights = {0.375, 0.25, 0.0625}, .spacing = 1},
        SymmetricKernel{.weights = {0.375, 0.25, 0.0625}, .spacing = 8},
        SymmetricKernel{.weights = {0.8, 0.3, -0.1, -0.1}, .spacing = 2}};
    // The last one is smaller than the reach of the widest kernel.
    for (const auto& [width, height] : {std::pair<std::size_t, std::size_t>{211, 163}, {130, 7}}) {
        Image image = random_image(width, height, 1, 11);
        // Among them very small and very large samples, whose sums stay finite.
        for (std::size_t i = 0; i < image.plane_size(); i += 97) {
            image.plane(0)[i] = i % 2 == 0 ? 1e-41F : -3e37F;
        }
        for (const char* shape : {"none", "border", "slanted", "holes", "corner", "row", "all"}) {
            std::vector<std::uint8_t> usable(width * height, 1);
            const std::string name = shape;
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    const bool missing =
                        (name == "border" && x < 3) ||
                        (name == "slanted" && (x * 20 < y || y * 30 + x < 60)) ||
                        (name == "holes" && ((x == 100 && y == 3) || (x == 121 && y == 5) ||
                                             (x == 64 && y == 90))) ||
                        (name == "corner" && x + 1 == width && y + 1 == height) ||
                        (name == "row" && y == height / 2) || name == "all";
                    usable[y * width + x] = missing ? 0 : 1;
                }
            }
            for (std::size_t k = 0; k < kernels.size(); ++k) {
                CAPTURE(width, height, name, k);
                std::vector<float> result(width * height);
                std::vector<float> denominators;
                starbench::detail::smooth_plane(image.plane(0), result, {width, height}, kernels[k],
                                                usable, denominators, {});
                const std::vector<float> expected =
                    normalised_convolution(image.plane(0), width, height, usable, kernels[k]);
                std::size_t different = 0;
                for (std::size_t i = 0; i < result.size(); ++i) {
                    if (std::bit_cast<std::uint32_t>(result[i]) !=
                        std::bit_cast<std::uint32_t>(expected[i])) {
                        ++different;
                    }
                }
                CHECK(different == 0);
            }
        }
    }
}

TEST_CASE("gaussian_blur cancelled midway leaves the image untouched", "[gaussian_blur]") {
    const Image original = random_image(300, 200, 3, 8);
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.5) {
            cancel = true;
        }
    };
    Image image = original;
    CHECK_THROWS_AS(blur().apply(image, with_radius(5.0), context), starbench::ProcessCancelled);
    CHECK(starbench::test::identical(image, original));
}

TEST_CASE("gaussian_blur beyond radius 100 matches the direct sums", "[gaussian_blur]") {
    struct Case {
        std::size_t width;
        std::size_t height;
        double radius;
    };
    // The Fourier path, on images far smaller than the reach (the mirror rule reflects again and
    // again) and on one larger than it. Samples from 0 to 1: the row pass and the result are
    // rounded to float (6e-8 each), and the transform adds below 1e-9.
    for (const Case c :
         {Case{37, 23, 101.0}, Case{9, 7, 150.0}, Case{1, 1, 300.0}, Case{3, 2, 1000.0},
          Case{1, 17, 120.0}, Case{64, 5, 5000.0}, Case{1100, 3, 130.0}}) {
        CAPTURE(c.width, c.height, c.radius);
        const Image original = random_image(c.width, c.height, 2, 14);
        Image image = original;
        blur().apply(image, with_radius(c.radius));
        const std::vector<double> weights = starbench::test::gaussian_weights(c.radius);
        for (std::size_t channel = 0; channel < 2; ++channel) {
            const std::vector<double> expected = starbench::test::separable_convolution(
                as_double(original.plane(channel)), {c.width, c.height}, weights, {});
            for (std::size_t i = 0; i < expected.size(); ++i) {
                CHECK(std::abs(image.plane(channel)[i] - expected[i]) <= 1.3e-7);
            }
        }
    }

    // A constant stays constant, also at the largest radius.
    Image constant(300, 200, 1);
    for (float& sample : constant.samples()) {
        sample = 0.37F;
    }
    for (const double radius : {130.0, 5000.0}) {
        Image image = constant;
        blur().apply(image, with_radius(radius));
        for (const float sample : image.plane(0)) {
            CHECK(std::abs(sample - 0.37F) <= 1e-6F);
        }
    }
}

TEST_CASE("gaussian_blur changes its method exactly above radius 100", "[gaussian_blur]") {
    // At radius 100 the kernel has 401 weights (a reach of 400) and is summed directly; at the
    // next double above it has 402 and goes through the wide sums. Both against the long-double
    // sums of an independent Gaussian, on an image longer than the reach in both directions and on
    // one shorter (the folded sums), with samples from 0 to 1.
    const double above = std::nextafter(100.0, 200.0);
    REQUIRE(starbench::test::gaussian_weights(100.0).size() == 401);
    REQUIRE(starbench::test::gaussian_weights(above).size() == 402);
    REQUIRE(starbench::detail::gaussian_kernel(100.0).weights.size() == 401);
    REQUIRE(starbench::detail::gaussian_kernel(above).weights.size() == 402);
    REQUIRE(starbench::detail::smooths_directly(starbench::detail::gaussian_kernel(100.0)));
    REQUIRE_FALSE(starbench::detail::smooths_directly(starbench::detail::gaussian_kernel(above)));
    for (const auto& [width, height] : {std::pair<std::size_t, std::size_t>{900, 820},
                                       std::pair<std::size_t, std::size_t>{150, 90}}) {
        const Image original = random_image(width, height, 1, 41);
        for (const double radius : {100.0, above}) {
            CAPTURE(width, height, radius);
            Image image = original;
            blur().apply(image, with_radius(radius));
            const std::vector<double> expected = starbench::test::separable_convolution(
                as_double(original.plane(0)), {width, height},
                starbench::test::gaussian_weights(radius), {});
            double largest = 0.0;
            for (std::size_t i = 0; i < expected.size(); ++i) {
                largest = std::max(largest, std::abs(image.plane(0)[i] - expected[i]));
            }
            CHECK(largest <= 1.3e-7);
        }
    }
}

TEST_CASE("gaussian_blur beyond radius 100 keeps a faint neighbourhood from a bright sample",
          "[gaussian_blur]") {
    // One sample of 2^60 and, half a transform away, samples of 1 to 2: those beyond the bright
    // sample's reach are blurred as if it were not there, within the rounding of the result.
    Image original(3300, 1, 1);
    std::mt19937 generator(5);
    std::uniform_real_distribution<float> distribution(1.0F, 2.0F);
    for (float& sample : original.samples()) {
        sample = distribution(generator);
    }
    original.plane(0)[100] = std::ldexp(1.0F, 60);
    Image image = original;
    blur().apply(image, with_radius(101.0));
    const std::vector<double> expected = starbench::test::separable_convolution(
        as_double(original.plane(0)), {3300, 1}, starbench::test::gaussian_weights(101.0), {});
    for (std::size_t x = 100 + 405; x < 3300; ++x) {
        CAPTURE(x);
        CHECK(std::abs(image.plane(0)[x] - expected[x]) <= 2.4e-7);
    }
}

TEST_CASE("gaussian_blur beyond radius 100 leaves special values out", "[gaussian_blur]") {
    Image special = starbench::test::varied_image(131, 97, 3, 16);
    starbench::test::add_special_values(special, 16);
    for (float& sample : special.samples()) {
        if (std::isfinite(sample) && std::abs(sample) > 100.0F) {
            sample = 0.5F;
        }
    }
    Image result = special;
    blur().apply(result, with_radius(140.0));
    const std::vector<double> weights = starbench::test::gaussian_weights(140.0);
    for (std::size_t c = 0; c < 3; ++c) {
        const auto plane = special.plane(c);
        std::vector<std::uint8_t> usable(plane.size());
        std::vector<double> values = as_double(plane);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            usable[i] = std::isfinite(plane[i]) ? 1 : 0;
            values[i] = usable[i] != 0 ? values[i] : 0.0;
        }
        const std::vector<double> expected = starbench::test::separable_convolution(
            values, {special.width(), special.height()}, weights, usable);
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const float out = result.plane(c)[i];
            if (usable[i] == 0) {
                CHECK(std::bit_cast<std::uint32_t>(out) == std::bit_cast<std::uint32_t>(plane[i]));
            } else {
                CHECK(std::abs(out - expected[i]) <= 1e-6);
            }
        }
    }

    // A single finite sample among samples without a value keeps its value.
    Image lonely(90, 70, 1);
    for (float& sample : lonely.samples()) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    lonely.plane(0)[30 * 90 + 40] = 0.7F;
    Image image = lonely;
    blur().apply(image, with_radius(2000.0));
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        if (i == 30 * 90 + 40) {
            CHECK(std::abs(image.plane(0)[i] - 0.7F) <= 1e-6F);
        } else {
            CHECK(std::isnan(image.plane(0)[i]));
        }
    }
}

TEST_CASE("gaussian_blur beyond radius 100 does not depend on the threads and can be cancelled",
          "[gaussian_blur]") {
    Image original = random_image(257, 131, 2, 18);
    original.plane(1)[77] = std::numeric_limits<float>::quiet_NaN();
    Image single = original;
    ExecutionContext one;
    one.thread_limit = 1;
    blur().apply(single, with_radius(400.0), one);
    Image many = original;
    blur().apply(many, with_radius(400.0));
    CHECK(starbench::test::identical(single, many));

    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.5) {
            cancel = true;
        }
    };
    Image image = original;
    CHECK_THROWS_AS(blur().apply(image, with_radius(400.0), context), starbench::ProcessCancelled);
    CHECK(starbench::test::identical(image, original));
}
