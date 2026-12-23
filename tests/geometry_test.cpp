// SPDX-License-Identifier: GPL-3.0-or-later

// The geometric processes crop, rotate and resample (starbench/geometry.h): the lossless paths bit
// for bit, the accuracy of the resampling on synthetic images (smooth fields, a zone plate,
// Gaussian stars), the astrometric solution, the pixel size keywords and the pattern of a colour
// filter array after each operation, their independence of the number of threads, and how a
// document applies them to its layers, masks and selection, with undo and replay.

#include "test_support.h"

#include <starbench/colour_filter_array.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/geometry.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GeometryMethod;
using starbench::GeometryPlan;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ParameterSet;
using starbench::PixelPosition;
using starbench::Process;
using starbench::WorldCoordinates;
using starbench::test::identical;

namespace {

const Process& process(const char* identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet rotation(double degrees, const char* canvas = "expand",
                      const char* interpolation = "auto") {
    ParameterSet set = process("rotate").default_parameters();
    set.set("angle", degrees);
    set.set("canvas", std::string(canvas));
    set.set("interpolation", std::string(interpolation));
    return set;
}

ParameterSet operation(const char* name) {
    ParameterSet set = process("rotate").default_parameters();
    set.set("operation", std::string(name));
    return set;
}

ParameterSet scaled(double percent, const char* interpolation = "auto") {
    ParameterSet set = process("resample").default_parameters();
    set.set("size_by", std::string("scale"));
    set.set("scale", percent);
    set.set("interpolation", std::string(interpolation));
    return set;
}

ParameterSet integer_resample(const char* by, std::int64_t factor,
                              const char* statistic = "average") {
    ParameterSet set = process("resample").default_parameters();
    set.set("size_by", std::string(by));
    set.set("factor", factor);
    set.set("statistic", std::string(statistic));
    return set;
}

ParameterSet turned(double cx, double cy, std::int64_t width, std::int64_t height, double angle,
                    double scale = 100.0, const char* interpolation = "auto") {
    ParameterSet set = process("crop").default_parameters();
    set.set("mode", std::string("turned"));
    set.set("centre_x", cx);
    set.set("centre_y", cy);
    set.set("turned_width", width);
    set.set("turned_height", height);
    set.set("angle", angle);
    set.set("scale", scale);
    set.set("interpolation", std::string(interpolation));
    return set;
}

GeometryPlan plan_of(const ParameterSet& set, const Image& image) {
    auto plan = starbench::geometry_plan(set, {image.width(), image.height(), image.channels()});
    REQUIRE(std::holds_alternative<GeometryPlan>(plan));
    return std::get<GeometryPlan>(plan);
}

Image applied(const ParameterSet& set, const Image& image) {
    Image result = image;
    starbench::find_process(set.declaration().identifier)->apply(result, set);
    return result;
}

/// A smooth field: a few broad Gaussians on a gentle gradient, in every channel a little
/// differently.
Image smooth_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double u = static_cast<double>(x) + 0.5;
                const double v = static_cast<double>(y) + 0.5;
                double value = 0.1 + 0.0004 * u + 0.0002 * v * static_cast<double>(c + 1);
                const std::array<std::array<double, 3>, 3> blobs{
                    {{0.3, 0.4, 9.0}, {0.6, 0.55, 12.0}, {0.45, 0.7, 7.0}}};
                for (const auto& blob : blobs) {
                    const double dx = u - blob[0] * static_cast<double>(width);
                    const double dy = v - blob[1] * static_cast<double>(height);
                    value += 0.5 * std::exp(-(dx * dx + dy * dy) / (2.0 * blob[2] * blob[2]));
                }
                image.at(x, y, c) = static_cast<float>(value);
            }
        }
    }
    return image;
}

/// Gaussian stars of sigma 2 pixels on a background of 0.1, at the positions.
Image star_image(std::size_t width, std::size_t height, const std::vector<PixelPosition>& stars) {
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            double value = 0.1;
            for (const PixelPosition& star : stars) {
                const double dx = static_cast<double>(x) + 0.5 - star.x;
                const double dy = static_cast<double>(y) + 0.5 - star.y;
                value += 0.8 * std::exp(-(dx * dx + dy * dy) / 8.0);
            }
            image.at(x, y) = static_cast<float>(value);
        }
    }
    return image;
}

/// The centroid above the background of the samples within radius of a point.
PixelPosition centroid(const Image& image, PixelPosition around, double radius, double background) {
    double sum = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    const auto x0 = static_cast<std::size_t>(std::max(0.0, around.x - radius));
    const auto y0 = static_cast<std::size_t>(std::max(0.0, around.y - radius));
    const auto x1 = std::min(image.width(), static_cast<std::size_t>(around.x + radius) + 1);
    const auto y1 = std::min(image.height(), static_cast<std::size_t>(around.y + radius) + 1);
    for (std::size_t y = y0; y < y1; ++y) {
        for (std::size_t x = x0; x < x1; ++x) {
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            if (std::hypot(px - around.x, py - around.y) > radius) {
                continue;
            }
            const double weight = image.at(x, y) - background;
            sum += weight;
            sx += weight * px;
            sy += weight * py;
        }
    }
    return {sx / sum, sy / sum};
}

double mean(const Image& image) {
    double sum = 0.0;
    for (const float sample : image.samples()) {
        sum += sample;
    }
    return sum / static_cast<double>(image.sample_count());
}

std::uint64_t fnv1a(const Image& image) {
    std::uint64_t hash = 14695981039346656037ULL;
    const auto add = [&](std::uint64_t value) {
        for (int i = 0; i < 8; ++i) {
            hash ^= (value >> (8 * i)) & 0xFFU;
            hash *= 1099511628211ULL;
        }
    };
    add(image.width());
    add(image.height());
    add(image.channels());
    for (const float sample : image.samples()) {
        add(std::bit_cast<std::uint32_t>(sample));
    }
    for (const HeaderKeyword& keyword : image.metadata().keywords) {
        for (const char c : keyword.name) {
            add(static_cast<unsigned char>(c));
        }
        if (const auto* real = std::get_if<double>(&keyword.value)) {
            add(std::bit_cast<std::uint64_t>(*real));
        } else if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
            add(static_cast<std::uint64_t>(*integer));
        }
    }
    return hash;
}

WorldCoordinates distorted_solution() {
    WorldCoordinates wcs;
    wcs.reference = {83.8221, -5.3911};
    wcs.reference_pixel = {211.25, 143.75};
    wcs.matrix = {-2.1e-4, 3.2e-5, 3.1e-5, 2.05e-4};
    starbench::SipPolynomial a(3);
    a.set_coefficient(2, 0, 2.5e-6);
    a.set_coefficient(1, 1, -1.2e-6);
    a.set_coefficient(0, 2, 8.0e-7);
    a.set_coefficient(3, 0, 1.5e-9);
    a.set_coefficient(1, 2, -2.0e-9);
    starbench::SipPolynomial b(3);
    b.set_coefficient(2, 0, -6.0e-7);
    b.set_coefficient(1, 1, 1.9e-6);
    b.set_coefficient(0, 2, -2.2e-6);
    b.set_coefficient(2, 1, 1.0e-9);
    b.set_coefficient(0, 3, 3.0e-9);
    wcs.distortion.a = a;
    wcs.distortion.b = b;
    return wcs;
}

const HeaderKeyword* keyword(const Image& image, std::string_view name) {
    for (const HeaderKeyword& k : image.metadata().keywords) {
        if (k.name == name) {
            return &k;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("quarter turns, half turns and mirror images copy the samples bit for bit",
          "[geometry]") {
    Image original = starbench::test::varied_image(37, 23, 3, 4);
    starbench::test::add_special_values(original, 3);

    // Four quarter turns, by the operation and by the angle, give the image back.
    for (const char* name : {"anticlockwise", "clockwise"}) {
        CAPTURE(name);
        Image image = original;
        for (int i = 0; i < 4; ++i) {
            image = applied(operation(name), image);
            CHECK(image.width() == (i % 2 == 0 ? 23U : 37U));
        }
        CHECK(identical(image, original));
    }
    Image image = original;
    for (int i = 0; i < 4; ++i) {
        image = applied(rotation(90.0, "expand", "lanczos4"), image);
    }
    CHECK(identical(image, original));
    // A quarter turn is the transposition of rows and columns, mirrored.
    image = applied(operation("anticlockwise"), original);
    for (std::size_t y = 0; y < 37; ++y) {
        for (std::size_t x = 0; x < 23; ++x) {
            CHECK(std::bit_cast<std::uint32_t>(image.at(x, y, 1)) ==
                  std::bit_cast<std::uint32_t>(original.at(36 - y, x, 1)));
        }
    }
    // Two half turns, and each mirror image twice.
    for (const char* name : {"half", "mirror_horizontal", "mirror_vertical"}) {
        CAPTURE(name);
        const Image once = applied(operation(name), original);
        CHECK_FALSE(identical(once, original));
        CHECK(identical(applied(operation(name), once), original));
        CHECK(plan_of(operation(name), original).method == GeometryMethod::copy);
    }
    // -180 and 180 degrees are the half turn.
    CHECK(identical(applied(rotation(180.0), original), applied(operation("half"), original)));
    CHECK(identical(applied(rotation(-180.0), original), applied(operation("half"), original)));
    // On a kept canvas of odd W - H, a quarter turn moves half a pixel and still copies.
    const auto kept = plan_of(rotation(90.0, "keep"), original);
    CHECK(kept.method == GeometryMethod::copy);
    CHECK(kept.width == 37);
}

TEST_CASE("integer enlargement then reduction by average or median gives the image back",
          "[geometry]") {
    Image original = starbench::test::varied_image(29, 17, 3, 6);
    for (const std::int64_t factor : {2, 3, 5}) {
        CAPTURE(factor);
        const Image large = applied(integer_resample("integer_enlargement", factor), original);
        CHECK(large.width() == 29 * static_cast<std::size_t>(factor));
        CHECK(large.at(3 * static_cast<std::size_t>(factor) + 1,
                       static_cast<std::size_t>(factor) - 1, 2) == original.at(3, 0, 2));
        for (const char* statistic : {"average", "median", "minimum", "maximum"}) {
            CAPTURE(statistic);
            Image back = applied(integer_resample("integer_reduction", factor, statistic), large);
            back.metadata() = original.metadata();
            CHECK(identical(back, original));
        }
    }
    // A turned crop at angle 0 on pixel edges is a copy too.
    const Image cut = applied(turned(10.5, 8.0, 9, 6, 0.0), original);
    for (std::size_t y = 0; y < 6; ++y) {
        for (std::size_t x = 0; x < 9; ++x) {
            CHECK(std::bit_cast<std::uint32_t>(cut.at(x, y)) ==
                  std::bit_cast<std::uint32_t>(original.at(6 + x, 5 + y)));
        }
    }
}

TEST_CASE("integer reduction combines blocks by the statistic and leaves out the remainder",
          "[geometry]") {
    Image image(5, 4, 1);
    const std::array<float, 20> values{1, 2,  3,  4,  100, 5,  6,  7,  8,  100,
                                       9, 10, 11, 12, 100, 13, 14, 15, 16, 100};
    std::copy(values.begin(), values.end(), image.samples().begin());
    image.at(1, 1) = std::numeric_limits<float>::quiet_NaN();
    const Image average = applied(integer_resample("integer_reduction", 2), image);
    REQUIRE(average.width() == 2);
    REQUIRE(average.height() == 2);
    // The NaN is left out: (1 + 2 + 5) / 3.
    CHECK(average.at(0, 0) == Catch::Approx(8.0 / 3.0));
    CHECK(average.at(1, 0) == 5.5F);
    const Image median = applied(integer_resample("integer_reduction", 2, "median"), image);
    CHECK(median.at(0, 0) == 2.0F);
    CHECK(median.at(1, 1) == 13.5F);
    CHECK(applied(integer_resample("integer_reduction", 2, "minimum"), image).at(1, 1) == 11.0F);
    CHECK(applied(integer_resample("integer_reduction", 2, "maximum"), image).at(1, 1) == 16.0F);
    // A block without a value has none.
    Image empty(2, 2, 1);
    std::fill(empty.samples().begin(), empty.samples().end(),
              std::numeric_limits<float>::quiet_NaN());
    CHECK(std::isnan(applied(integer_resample("integer_reduction", 2), empty).at(0, 0)));
    // An image smaller than one block is refused, with its size.
    const auto problem =
        process("resample")
            .check_for(integer_resample("integer_reduction", 8), starbench::ImageSize{5, 4, 1});
    REQUIRE(problem.has_value());
    CHECK_THAT(*problem, ContainsSubstring("5 x 4 pixels"));
}

TEST_CASE("a rotation by an angle and back keeps a smooth image", "[geometry]") {
    const Image original = smooth_image(160, 120, 1);
    for (const char* interpolation : {"auto", "bicubic", "lanczos4", "bilinear"}) {
        CAPTURE(interpolation);
        const Image there = applied(rotation(17.3, "keep", interpolation), original);
        const Image back = applied(rotation(-17.3, "keep", interpolation), there);
        REQUIRE(back.width() == 160);
        double largest = 0.0;
        for (std::size_t y = 0; y < 120; ++y) {
            for (std::size_t x = 0; x < 160; ++x) {
                // The disc that stays inside the image in both turns.
                if (std::hypot(static_cast<double>(x) + 0.5 - 80.0,
                               static_cast<double>(y) + 0.5 - 60.0) > 50.0) {
                    continue;
                }
                largest = std::max(
                    largest, static_cast<double>(std::abs(back.at(x, y) - original.at(x, y))));
            }
        }
        // Blobs of amplitude 0.5 and sigma 7 to 12 pixels: Lanczos and bicubic stay within
        // 0.3 % of the amplitude, bilinear, which smooths, within 2 %.
        CHECK(largest < (std::string(interpolation) == "bilinear" ? 1e-2 : 1.5e-3));
    }
}

TEST_CASE("resampling keeps the mean and the flux of stars", "[geometry]") {
    std::vector<PixelPosition> stars{{40.3, 33.7}, {101.6, 52.2}, {70.1, 95.9}, {150.8, 120.4}};
    const Image image = star_image(200, 160, stars);
    const double before = mean(image);
    for (const double percent : {25.0, 37.0, 50.0, 61.0, 173.0}) {
        for (const char* interpolation : {"auto", "lanczos3", "bilinear", "mitchell", "bspline"}) {
            CAPTURE(percent, interpolation);
            const Image result = applied(scaled(percent, interpolation), image);
            // The mean of the image: within 0.2 % (the clamp fills a little of a star's ring).
            CHECK(mean(result) == Catch::Approx(before).epsilon(2e-3));
        }
    }
    // Twice as many pixels per side: each star keeps its flux within 1 % (summed above the
    // background, per area of an image pixel).
    const Image larger = applied(scaled(200.0), image);
    for (const PixelPosition& star : stars) {
        double flux = 0.0;
        for (std::size_t y = 0; y < larger.height(); ++y) {
            for (std::size_t x = 0; x < larger.width(); ++x) {
                const double px = (static_cast<double>(x) + 0.5) / 2.0;
                const double py = (static_cast<double>(y) + 0.5) / 2.0;
                if (std::hypot(px - star.x, py - star.y) < 9.0) {
                    flux += (larger.at(x, y) - 0.1) / 4.0;
                }
            }
        }
        // 0.8 x 2 pi sigma^2, sigma 2.
        CHECK(flux == Catch::Approx(0.8 * 2.0 * std::numbers::pi * 4.0).epsilon(1e-2));
    }
}

TEST_CASE("reducing a zone plate does not alias", "[geometry]") {
    // 0.5 + 0.5 cos(k r^2): the local frequency k r / pi rises to 0.5 cycles per pixel, the
    // limit of the grid, at r = 256.
    constexpr std::size_t size = 512;
    const double k = std::numbers::pi * 0.5 / 256.0;
    Image plate(size, size, 1);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const double dx = static_cast<double>(x) + 0.5 - 256.0;
            const double dy = static_cast<double>(y) + 0.5 - 256.0;
            plate.at(x, y) = static_cast<float>(0.5 + 0.5 * std::cos(k * (dx * dx + dy * dy)));
        }
    }
    // Reduced to a quarter, the new limit is 0.125 cycles per image pixel, at r = 64. Beyond
    // r = 100 (1.56 times the limit) the plate must come out flat: what is left there is
    // energy above the new limit folded back (aliasing).
    const auto deviation = [&](const Image& small, double from, double to) {
        double sum = 0.0;
        std::size_t count = 0;
        for (std::size_t y = 0; y < small.height(); ++y) {
            for (std::size_t x = 0; x < small.width(); ++x) {
                const double r = std::hypot((static_cast<double>(x) + 0.5) * 4.0 - 256.0,
                                            (static_cast<double>(y) + 0.5) * 4.0 - 256.0);
                if (r >= from && r <= to) {
                    const double d = small.at(x, y) - 0.5;
                    sum += d * d;
                    ++count;
                }
            }
        }
        return std::sqrt(sum / static_cast<double>(count));
    };
    // What each kernel, widened to the footprint of four pixels, leaves of the rings, computed
    // outside the program with NumPy (the plate times the matrices of its weights along rows and
    // columns, without the clamp): 1.1 % of the amplitude of 0.5 for the bilinear filter, 1 % for
    // the bicubic one, less for the others and least for the B-spline. Automatic is Mitchell-
    // Netravali here.
    struct Kernel {
        const char* interpolation;
        double left;
    };
    for (const auto& [interpolation, left] :
         {Kernel{"auto", 0.002847}, Kernel{"lanczos3", 0.002146}, Kernel{"lanczos4", 0.001798},
          Kernel{"bicubic", 0.004831}, Kernel{"mitchell", 0.002847}, Kernel{"bspline", 0.000385},
          Kernel{"bilinear", 0.005737}}) {
        CAPTURE(interpolation);
        const Image small = applied(scaled(25.0, interpolation), plate);
        REQUIRE(small.width() == 128);
        const double aliased = deviation(small, 100.0, 250.0);
        CAPTURE(aliased);
        // Without filtering it would be about 0.35 (the RMS of the plate itself). Within 5 %: the
        // clamp of the kernels with negative lobes changes a little.
        CHECK(aliased == Catch::Approx(left).epsilon(0.05));
        // The rings below the new limit pass: their contrast stays.
        CHECK(deviation(small, 0.0, 30.0) > 0.25);
    }
    // Nearest neighbour picks samples and aliases, as its help says.
    CHECK(deviation(applied(scaled(25.0, "nearest"), plate), 100.0, 250.0) > 0.2);
}

TEST_CASE("stars land where the map puts them", "[geometry]") {
    std::vector<PixelPosition> stars;
    std::mt19937 generator(11);
    std::uniform_real_distribution<double> across(60.0, 240.0);
    std::uniform_real_distribution<double> down(50.0, 170.0);
    for (int i = 0; i < 12; ++i) {
        stars.push_back({across(generator), down(generator)});
    }
    const Image image = star_image(300, 220, stars);
    const std::vector<ParameterSet> sets{
        rotation(23.5),
        rotation(-71.2, "keep", "lanczos4"),
        scaled(61.0),
        scaled(143.0, "bicubic"),
        turned(150.3, 108.7, 200, 150, 11.0, 80.0),
        turned(149.0, 111.0, 180, 140, -33.0, 125.0, "mitchell"),
    };
    for (const ParameterSet& set : sets) {
        CAPTURE(set.declaration().identifier,
                set.to_text(set.declaration().parameters[0].identifier));
        const GeometryPlan plan = plan_of(set, image);
        const Image result = applied(set, image);
        const double scale = 1.0 / std::max(plan.reduction_x, plan.reduction_y);
        double largest = 0.0;
        std::size_t measured = 0;
        for (const PixelPosition& star : stars) {
            const PixelPosition expected = plan.to_result(star);
            // Stars that the result shows whole, away from its edges.
            const double margin = 9.0 * scale;
            if (expected.x < margin || expected.y < margin ||
                expected.x > static_cast<double>(result.width()) - margin ||
                expected.y > static_cast<double>(result.height()) - margin) {
                continue;
            }
            ++measured;
            const PixelPosition found = centroid(result, expected, 7.0 * scale, 0.1);
            largest = std::max(largest, std::hypot(found.x - expected.x, found.y - expected.y));
        }
        CHECK(measured >= 6);
        // In pixels of the result.
        CHECK(largest < 0.03);
    }
}

TEST_CASE("the astrometric solution maps the same sky to the moved pixels", "[geometry]") {
    Image image(400, 300, 1);
    const WorldCoordinates wcs = distorted_solution();
    starbench::write_world_coordinates(image.metadata(), wcs);
    image.metadata().keywords.push_back({"XPIXSZ", 3.76, "um"});
    image.metadata().keywords.push_back({"YPIXSZ", 3.76, "um"});
    image.metadata().keywords.push_back({"XBINNING", std::int64_t{1}, ""});
    std::vector<PixelPosition> pixels;
    for (double y = 10.0; y < 300.0; y += 47.0) {
        for (double x = 10.0; x < 400.0; x += 53.0) {
            pixels.push_back({x, y});
        }
    }
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{-13});
    margins.set("margin_top", std::int64_t{21});
    ParameterSet fractions = process("crop").default_parameters();
    fractions.set("mode", std::string("fractions"));
    fractions.set("relative_left", 0.1);
    fractions.set("relative_width", 0.75);
    ParameterSet mirrored = turned(190.25, 160.5, 300, 200, 37.0, 70.0);
    mirrored.set("flip_horizontal", true);
    const std::vector<ParameterSet> sets{
        margins,
        fractions,
        mirrored,
        turned(200.0, 150.0, 400, 300, 90.0),
        rotation(23.5),
        rotation(-90.0, "keep"),
        operation("mirror_vertical"),
        scaled(61.0),
        integer_resample("integer_reduction", 3),
        integer_resample("integer_enlargement", 2),
    };
    for (const ParameterSet& set : sets) {
        CAPTURE(set.declaration().identifier,
                set.to_text(set.declaration().parameters[0].identifier));
        const GeometryPlan plan = plan_of(set, image);
        const Image result = applied(set, image);
        const auto reading = starbench::read_world_coordinates(result.metadata());
        REQUIRE(reading.solution.has_value());
        double largest = 0.0;
        for (const PixelPosition& pixel : pixels) {
            const auto found = reading.solution->sky_to_pixel(wcs.pixel_to_sky(pixel));
            REQUIRE(found.has_value());
            const PixelPosition expected = plan.to_result(pixel);
            largest = std::max(largest, std::hypot(found->x - expected.x, found->y - expected.y));
        }
        CHECK(largest < 1e-6);
        // The distortion stays a polynomial of its order.
        CHECK(reading.solution->distortion.a.order() == 3);
        // The pixel size follows the pixels of the result.
        const double size = std::get<double>(keyword(result, "XPIXSZ")->value);
        CHECK(size == Catch::Approx(3.76 * std::max(plan.reduction_x, plan.reduction_y)));
    }
    // Integer reduction multiplies the binning; nothing else touches it.
    const Image binned = applied(integer_resample("integer_reduction", 3), image);
    CHECK(std::get<std::int64_t>(keyword(binned, "XBINNING")->value) == 3);
    CHECK(std::get<std::int64_t>(keyword(applied(scaled(50.0), image), "XBINNING")->value) == 1);
    // Width and height that change the proportions: the pixel sizes differ, PIXSCALE goes.
    image.metadata().keywords.push_back({"PIXSCALE", 1.2, "arcsec"});
    ParameterSet stretched = process("resample").default_parameters();
    stretched.set("size_by", std::string("width_and_height"));
    stretched.set("width", std::int64_t{200});
    stretched.set("height", std::int64_t{100});
    const Image squeezed = applied(stretched, image);
    CHECK(std::get<double>(keyword(squeezed, "XPIXSZ")->value) == Catch::Approx(7.52));
    CHECK(std::get<double>(keyword(squeezed, "YPIXSZ")->value) == Catch::Approx(11.28));
    CHECK(keyword(squeezed, "PIXSCALE") == nullptr);
    CHECK(std::get<double>(keyword(applied(scaled(50.0), image), "PIXSCALE")->value) ==
          Catch::Approx(2.4));
}

TEST_CASE("the zero points and their pixel scale follow the pixels without a solution",
          "[geometry][flux_calibration]") {
    // One star on a background of 0.1, whose magnitude is Z - 2.5 log10(sum of its samples).
    Image image = star_image(120, 90, {{60.0, 45.0}});
    image.metadata().keywords.push_back({"PHOTZP", 24.0, ""});
    image.metadata().keywords.push_back({"PHOTZPER", 0.01, ""});
    image.metadata().keywords.push_back({"FLUXPSCL", 3.0, ""});
    const auto number = [](const Image& of, const char* name) {
        const HeaderKeyword* found = keyword(of, name);
        REQUIRE(found != nullptr);
        return std::get<double>(found->value);
    };
    const auto magnitude = [&](const Image& of) {
        double sum = 0.0;
        for (const float value : of.plane(0)) {
            sum += static_cast<double>(value) - 0.1;
        }
        return number(of, "PHOTZP") - 2.5 * std::log10(sum);
    };
    const double before = magnitude(image);
    struct Case {
        ParameterSet set;
        double factor;
    };
    const std::vector<Case> cases{
        {scaled(50.0), 2.0},
        {scaled(200.0), 0.5},
        {integer_resample("integer_reduction", 3), 3.0},
        {integer_resample("integer_enlargement", 2), 0.5},
        {turned(60.0, 45.0, 60, 44, 20.0, 50.0), 2.0},
    };
    for (const Case& each : cases) {
        CAPTURE(each.set.declaration().identifier, each.factor);
        const Image result = applied(each.set, image);
        CHECK(number(result, "PHOTZP") == Catch::Approx(24.0 - 5.0 * std::log10(each.factor)));
        CHECK(number(result, "FLUXPSCL") == Catch::Approx(3.0 * each.factor));
        CHECK(number(result, "PHOTZPER") == 0.01);
        CHECK(std::abs(magnitude(result) - before) < 0.01);
    }
    // A turn, a mirror image and a crop keep the size of the pixels, and so both numbers.
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{5});
    for (const ParameterSet& set : {rotation(23.5), rotation(90.0), operation("mirror_vertical"),
                                    margins, turned(60.0, 45.0, 60, 44, 20.0)}) {
        CAPTURE(set.declaration().identifier);
        const Image result = applied(set, image);
        CHECK(number(result, "PHOTZP") == 24.0);
        CHECK(number(result, "FLUXPSCL") == 3.0);
    }
    // Pixels that are not square: the zero point follows their area.
    ParameterSet stretched = process("resample").default_parameters();
    stretched.set("size_by", std::string("width_and_height"));
    stretched.set("width", std::int64_t{60});
    stretched.set("height", std::int64_t{30});
    const Image squeezed = applied(stretched, image);
    CHECK(number(squeezed, "PHOTZP") == Catch::Approx(24.0 - 2.5 * std::log10(6.0)));
    CHECK(number(squeezed, "FLUXPSCL") == Catch::Approx(3.0 * std::sqrt(6.0)));
}

TEST_CASE("the zero points of a colour image resampled twice read as before",
          "[geometry][flux_calibration]") {
    Image image(400, 300, 3);
    const WorldCoordinates wcs = distorted_solution();
    starbench::write_world_coordinates(image.metadata(), wcs);
    starbench::FluxScale scale;
    for (std::size_t c = 0; c < 3; ++c) {
        starbench::FluxChannelScale channel;
        channel.zero_point = 22.0 + static_cast<double>(c);
        channel.zero_point_error = 0.02;
        channel.pivot_wavelength = 550.0;
        channel.passband = "test";
        scale.channels.push_back(channel);
    }
    scale.catalogue = "test";
    scale.pixel_scale = wcs.pixel_scale();
    // A header in which the pixel scale of the zero points is not that of the solution, as
    // resampled files of earlier versions have it, goes on being read rightly.
    const double recorded = GENERATE(1.0, 0.5);
    scale.pixel_scale *= recorded;
    starbench::write_flux_scale(image.metadata(), scale);
    const Image half = applied(scaled(50.0), image);
    const Image twice = applied(scaled(150.0), half);
    const auto read = starbench::read_flux_scale(twice.metadata(), 3);
    REQUIRE(read);
    const double present = wcs.pixel_scale() / 0.75;
    CHECK(read->pixel_scale == Catch::Approx(present));
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c, recorded);
        const double expected = 22.0 + static_cast<double>(c) +
                                5.0 * std::log10(wcs.pixel_scale() * recorded / present);
        CHECK(read->channels[c].zero_point == Catch::Approx(expected).margin(1e-9).epsilon(0.0));
        // The keyword alone, relative to the scale written beside it.
        const std::string name = starbench::flux_keyword(0, c, 3);
        CHECK(std::get<double>(keyword(twice, name.c_str())->value) ==
              Catch::Approx(22.0 + static_cast<double>(c) + 5.0 * std::log10(0.75)));
    }
}

TEST_CASE("PIXSCALE stays where only the rounding to whole pixels makes the sides differ",
          "[geometry]") {
    Image image(1000, 667, 1);
    image.metadata().keywords.push_back({"PIXSCALE", 1.2, ""});
    image.metadata().keywords.push_back({"SCALE", 1.2, ""});
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    const auto resampled = [&](const char* by, std::int64_t width, std::int64_t height) {
        ParameterSet set = process("resample").default_parameters();
        set.set("size_by", std::string(by));
        set.set("scale", 33.0);
        set.set("width", width);
        set.set("height", height);
        Image result = image;
        messages.clear();
        process("resample").apply(result, set, context);
        return result;
    };
    // 33 % gives 330 x 220 pixels, for 220.11 rows.
    for (const Image& result :
         {resampled("scale", 1, 1), resampled("width", 330, 1), resampled("height", 1, 220),
          resampled("width_and_height", 330, 220)}) {
        CHECK(result.width() == 330);
        CHECK(result.height() == 220);
        CHECK(messages.empty());
        for (const char* name : {"PIXSCALE", "SCALE"}) {
            REQUIRE(keyword(result, name) != nullptr);
            CHECK(std::get<double>(keyword(result, name)->value) ==
                  Catch::Approx(1.2 * std::sqrt(1000.0 / 330.0 * 667.0 / 220.0)).epsilon(1e-12));
        }
    }
    // Two rows more are no rounding.
    const Image stretched = resampled("width_and_height", 330, 222);
    CHECK(keyword(stretched, "PIXSCALE") == nullptr);
    CHECK(keyword(stretched, "SCALE") == nullptr);
    CHECK(messages.size() == 2);
}

TEST_CASE("world coordinates that cannot be read are removed, with a message", "[geometry]") {
    Image image(40, 30, 1);
    image.metadata().keywords = {{"CTYPE1", std::string("RA---SIN"), ""},
                                 {"CTYPE2", std::string("DEC--SIN"), ""},
                                 {"CRPIX1", 20.5, ""},
                                 {"CRPIX2", 15.5, ""},
                                 {"OBJECT", std::string("M 1"), ""}};
    std::vector<std::string> messages;
    ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    Image turned_image = image;
    process("rotate").apply(turned_image, rotation(10.0), context);
    REQUIRE(turned_image.metadata().keywords.size() == 1);
    CHECK(turned_image.metadata().keywords[0].name == "OBJECT");
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], ContainsSubstring("SIN"));
    // A crop moves the reference pixel at the keyword level, whatever the projection.
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{5});
    const Image wider = applied(margins, image);
    CHECK(std::get<double>(keyword(wider, "CRPIX1")->value) == 25.5);
    CHECK(keyword(wider, "CTYPE1") != nullptr);
}

TEST_CASE("the pattern of a colour filter array moves with crops, turns and mirror images",
          "[geometry]") {
    Image raw = starbench::test::varied_image(10, 8, 1, 2);
    raw.metadata().keywords = {{"BAYERPAT", std::string("RGGB"), "pattern"},
                               {"XBAYROFF", std::int64_t{0}, ""},
                               {"YBAYROFF", std::int64_t{0}, ""}};
    const auto pattern = [](const Image& image) {
        const auto reading =
            starbench::read_cfa_pattern(image.metadata(), image.channels(), image.height());
        REQUIRE(reading.pattern.has_value());
        return reading.pattern->text();
    };
    ParameterSet crop = process("crop").default_parameters();
    crop.set("left", std::int64_t{1});
    const Image shifted = applied(crop, raw);
    CHECK(pattern(shifted) == "GRBG");
    CHECK(keyword(shifted, "XBAYROFF") == nullptr);
    // Even offsets keep the pattern and the header as it was.
    crop.set("left", std::int64_t{2});
    crop.set("top", std::int64_t{2});
    CHECK(applied(crop, raw).metadata() == raw.metadata());
    // Mirror images and turns follow the colour of each pixel.
    CHECK(pattern(applied(operation("mirror_horizontal"), raw)) == "GRBG");
    CHECK(pattern(applied(operation("mirror_vertical"), raw)) == "GBRG");
    CHECK(pattern(applied(operation("half"), raw)) == "BGGR");
    CHECK(pattern(applied(operation("clockwise"), raw)) == "GRBG");
    CHECK(pattern(applied(operation("anticlockwise"), raw)) == "GBRG");
    // Every pixel keeps its colour: the colour at a pixel of the result is that of its source.
    const Image turned_raw = applied(operation("clockwise"), raw);
    const GeometryPlan plan = plan_of(operation("clockwise"), raw);
    const auto before = *starbench::read_cfa_pattern(raw.metadata(), 1, raw.height()).pattern;
    const auto after =
        *starbench::read_cfa_pattern(turned_raw.metadata(), 1, turned_raw.height()).pattern;
    for (std::size_t y = 0; y < turned_raw.height(); ++y) {
        for (std::size_t x = 0; x < turned_raw.width(); ++x) {
            const PixelPosition source =
                plan.to_source({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
            const auto sx = static_cast<std::size_t>(source.x);
            const auto sy = static_cast<std::size_t>(source.y);
            CHECK(after.colours[starbench::CfaPattern::place(x, y)] ==
                  before.colours[starbench::CfaPattern::place(sx, sy)]);
        }
    }
    // Interpolation and binning would mix the colours: refused, the image left as it was.
    for (const ParameterSet& set :
         {rotation(12.0), scaled(50.0), integer_resample("integer_reduction", 2),
          integer_resample("integer_enlargement", 2)}) {
        Image image = raw;
        CHECK_THROWS_WITH(starbench::find_process(set.declaration().identifier)->apply(image, set),
                          ContainsSubstring("colour filter array"));
        CHECK(identical(image, raw));
    }
    // A pattern that is not a 2 x 2 Bayer pattern cannot move.
    raw.metadata().keywords = {{"BAYERPAT", std::string("GGRGGB"), ""}};
    Image image = raw;
    CHECK_THROWS_WITH(process("rotate").apply(image, operation("half")),
                      ContainsSubstring("not a Bayer pattern"));
}

TEST_CASE("crop modes give the rectangles they describe", "[geometry]") {
    const Image original = starbench::test::varied_image(21, 13, 2, 9);
    // Margins: positive adds the fill, negative cuts.
    ParameterSet margins = process("crop").default_parameters();
    margins.set("mode", std::string("margins"));
    margins.set("margin_left", std::int64_t{3});
    margins.set("margin_top", std::int64_t{-2});
    margins.set("margin_right", std::int64_t{-4});
    margins.set("fill", std::string("value"));
    margins.set("fill_red", 0.25);
    margins.set("fill_green", 0.75);
    Image image = applied(margins, original);
    REQUIRE(image.width() == 20);
    REQUIRE(image.height() == 11);
    CHECK(image.at(0, 0, 0) == 0.25F);
    CHECK(image.at(2, 10, 1) == 0.75F);
    CHECK(std::bit_cast<std::uint32_t>(image.at(3, 0, 1)) ==
          std::bit_cast<std::uint32_t>(original.at(0, 2, 1)));
    margins.set("fill", std::string("none"));
    CHECK(std::isnan(applied(margins, original).at(1, 1, 0)));
    // Canvas: the image anchored at the centre, the odd pixel to the right and bottom.
    ParameterSet canvas = process("crop").default_parameters();
    canvas.set("mode", std::string("canvas"));
    canvas.set("canvas_width", std::int64_t{24});
    canvas.set("canvas_height", std::int64_t{10});
    GeometryPlan plan = plan_of(canvas, original);
    CHECK(plan.to_source.offset.x == -1.0);
    CHECK(plan.to_source.offset.y == 1.0);
    canvas.set("anchor", std::string("bottom_right"));
    plan = plan_of(canvas, original);
    CHECK(plan.to_source.offset.x == -3.0);
    CHECK(plan.to_source.offset.y == 3.0);
    // Fractions: edges rounded to the nearest pixel edge.
    ParameterSet fractions = process("crop").default_parameters();
    fractions.set("mode", std::string("fractions"));
    fractions.set("relative_left", 0.1);
    fractions.set("relative_top", 0.5);
    fractions.set("relative_width", 0.5);
    fractions.set("relative_height", 0.5);
    plan = plan_of(fractions, original);
    CHECK(plan.width == 11);
    CHECK(plan.height == 6);
    CHECK(plan.to_source.offset.x == 2.0);
    CHECK(plan.to_source.offset.y == 7.0);
    fractions.set("relative_width", 0.95);
    CHECK(process("crop").check(fractions).has_value());
    // A turned rectangle needs its centre on the image; margins must leave part of it.
    CHECK(process("crop").check_for(turned(-1.0, 3.0, 5, 5, 0.0), {21, 13, 2}).has_value());
    margins.set("margin_left", std::int64_t{5});
    margins.set("margin_right", std::int64_t{-21});
    CHECK_THAT(*process("crop").check_for(margins, {21, 13, 2}), ContainsSubstring("all of it"));
    // The outline of a turned rectangle is the rectangle on the image.
    plan = plan_of(turned(10.0, 6.0, 8, 4, 90.0), original);
    const auto outline = plan.outline();
    CHECK(outline[0].x == Catch::Approx(8.0));
    CHECK(outline[0].y == Catch::Approx(10.0));
    CHECK(outline[2].x == Catch::Approx(12.0));
    CHECK(outline[2].y == Catch::Approx(2.0));
}

TEST_CASE("the automatic interpolation follows the reduction", "[geometry]") {
    const Image image(400, 300, 1);
    CHECK(plan_of(rotation(10.0), image).kernel == starbench::ResamplingKernel::lanczos3);
    CHECK(plan_of(scaled(150.0), image).kernel == starbench::ResamplingKernel::lanczos3);
    CHECK(plan_of(scaled(60.0), image).kernel == starbench::ResamplingKernel::lanczos3);
    CHECK(plan_of(scaled(50.0), image).kernel == starbench::ResamplingKernel::mitchell);
    CHECK(plan_of(scaled(20.0), image).kernel == starbench::ResamplingKernel::mitchell);
    CHECK(plan_of(scaled(20.0, "bicubic"), image).kernel == starbench::ResamplingKernel::bicubic);
    CHECK(plan_of(scaled(100.0), image).method == GeometryMethod::copy);
}

TEST_CASE("geometric results do not depend on the number of threads", "[geometry]") {
    Image original = smooth_image(301, 203, 3);
    starbench::test::add_special_values(original, 8);
    const std::vector<ParameterSet> sets{
        rotation(17.3, "expand", "lanczos4"),
        rotation(-5.0, "keep", "bspline"),
        scaled(37.0, "mitchell"),
        scaled(160.0, "bicubic"),
        integer_resample("integer_reduction", 3, "median"),
        turned(150.0, 100.0, 180, 120, 33.0, 70.0, "bilinear"),
    };
    for (const ParameterSet& set : sets) {
        CAPTURE(set.declaration().identifier);
        const Process& geometry = process(set.declaration().identifier.c_str());
        Image single = original;
        ExecutionContext one;
        one.thread_limit = 1;
        geometry.apply(single, set, one);
        for (const unsigned threads : {2U, 5U, 0U}) {
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            geometry.apply(multi, set, context);
            CHECK(identical(single, multi));
        }
    }
}

TEST_CASE("special samples count as unknown and do not spread", "[geometry]") {
    Image image = smooth_image(60, 40, 1);
    image.at(30, 20) = std::numeric_limits<float>::quiet_NaN();
    image.at(10, 10) = std::numeric_limits<float>::infinity();
    const Image result = applied(scaled(150.0, "lanczos3"), image);
    std::size_t nan = 0;
    for (const float sample : result.samples()) {
        nan += std::isnan(sample) ? 1U : 0U;
        CHECK_FALSE(std::isinf(sample));
    }
    // Only the result pixels whose source point lies in the two pixels: 1.5 x 1.5 each.
    CHECK(nan >= 2);
    CHECK(nan <= 8);
}

TEST_CASE("old crop parameter sets give the results they gave", "[geometry][crop]") {
    // Hashes of the results of the first version of crop (samples, size and keywords) for
    // these sets on this image, computed with that version.
    Image image = starbench::test::varied_image(613, 409, 3, 7);
    starbench::test::add_special_values(image, 2);
    image.metadata().keywords.push_back({"CRPIX1", 300.5, ""});
    image.metadata().keywords.push_back({"CRPIX2", std::int64_t{200}, ""});
    struct Case {
        std::int64_t left, top, width, height;
        std::uint64_t hash;
    };
    const std::vector<Case> cases{
        {0, 0, 0, 0, 0x8B38CB22448DA556ULL},    {13, 7, 500, 300, 0x624AEB8347BA5B0CULL},
        {1, 1, 0, 0, 0x6C8B1E56CF4EF74EULL},    {612, 408, 1, 1, 0xED4F875DC4A5E054ULL},
        {100, 0, 0, 50, 0x49F39EF624CB6491ULL},
    };
    for (const Case& c : cases) {
        CAPTURE(c.left, c.top, c.width, c.height);
        ParameterSet set = process("crop").default_parameters();
        set.set("left", c.left);
        set.set("top", c.top);
        set.set("width", c.width);
        set.set("height", c.height);
        CHECK(fnv1a(applied(set, image)) == c.hash);
    }
}

TEST_CASE("a document turns its layers, masks and selection, and undoes and replays it",
          "[geometry][document]") {
    Image base = smooth_image(48, 32, 3);
    starbench::Document document(base);
    const starbench::LayerId layer = document.active_layer();
    Image mask(48, 32, 1);
    std::fill(mask.samples().begin(), mask.samples().end(), 0.75F);
    document.set_layer_mask(layer, mask);
    Image selection(48, 32, 1);
    std::fill(selection.samples().begin(), selection.samples().end(), 1.0F);
    document.set_selection(selection);
    const std::size_t steps = document.history().size();
    const Image before = *document.layer(layer).pixels();

    // A fill of grey for the pixels; masks and the selection get 0 where the image is new.
    ParameterSet set = rotation(30.0, "expand", "lanczos3");
    set.set("fill", std::string("value"));
    set.set("fill_red", 0.5);
    set.set("fill_green", 0.5);
    set.set("fill_blue", 0.5);
    document.apply(process("rotate"), set);
    const GeometryPlan plan = plan_of(set, base);
    REQUIRE(document.width() == plan.width);
    REQUIRE(document.height() == plan.height);
    REQUIRE(document.history().size() == steps + 1);
    CHECK(document.history().back().replayable);
    const auto& pixels = *document.layer(layer).pixels();
    const auto& turned_mask = *document.layer(layer).mask();
    CHECK(pixels.at(0, 0, 1) == 0.5F);
    REQUIRE(turned_mask.channels() == 1);
    CHECK(turned_mask.at(0, 0) == 0.0F);
    CHECK(turned_mask.at(plan.width / 2, plan.height / 2) == 0.75F);
    for (const float sample : turned_mask.samples()) {
        CHECK((sample >= 0.0F && sample <= 1.0F));
    }
    REQUIRE(document.selection().has_value());
    CHECK(document.selection()->image()->at(0, 0) == 0.0F);
    const Image after = pixels;

    // Undo gives the image back bit for bit; redo the turned one.
    document.undo();
    CHECK(document.width() == 48);
    CHECK(identical(*document.layer(layer).pixels(), before));
    document.redo();
    CHECK(identical(*document.layer(layer).pixels(), after));

    // The history replays on another document to the same pixels.
    starbench::Document other(base);
    other.replay(starbench::process_sequence(document.history().subspan(steps)));
    CHECK(identical(*other.layer(other.active_layer()).pixels(), after));
}
