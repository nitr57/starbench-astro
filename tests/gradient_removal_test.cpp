// SPDX-License-Identifier: GPL-3.0-or-later

// gradient_removal. The test images are synthetic skies built in the test: a known background
// surface (a gradient), plus Gaussian noise, stars (Gaussian profiles) and a faint extended
// "galaxy". The background the process removes, input minus output, is compared with the known
// surface; stars and the galaxy must come through, and the background level must be kept. The
// background kept beside the result, as an image of its own or as a correction layer in a
// document, is compared bit for bit with the corrected image.

#include "processes/background_cells.h"
#include "test_support.h"

#include <starbench/background_model_check.h>
#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/layer.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/project_file.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LayerId;
using starbench::ParameterSet;
using starbench::Process;

namespace {

const Process& removal() {
    const Process* process = starbench::find_process("gradient_removal");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet settings(std::int64_t degree = 2, const char* correction = "subtract",
                      std::int64_t samples_across = 24, double tolerance = 2.5,
                      bool keep_level = true) {
    ParameterSet set = removal().default_parameters();
    set.set("degree", degree);
    set.set("correction", std::string(correction));
    set.set("samples_across", samples_across);
    set.set("tolerance", tolerance);
    set.set("keep_level", keep_level);
    return set;
}

/// A background surface: its value at pixel x, y of a channel.
using Surface = std::function<double(double x, double y, std::size_t channel)>;

/// What is on top of the background: stars and a galaxy, in every channel alike.
struct Objects {
    std::vector<double> light; // per pixel
    std::size_t galaxy_x = 0;
    std::size_t galaxy_y = 0;
    double galaxy_peak = 0.0;
    std::vector<std::size_t> star_pixels; // the brightest pixel of every star
    std::vector<double> star_peaks;
};

/// Stars with Gaussian profiles (width 1.5 pixels, peaks 0.02 to 0.8) at random positions, about
/// one per 2500 pixels, and a galaxy with a Gaussian profile of width galaxy_width and peak
/// galaxy_peak in the middle, elongated.
Objects objects(std::size_t width, std::size_t height, unsigned seed, double galaxy_peak = 0.05,
                double galaxy_width = 0.07) {
    Objects result;
    result.light.assign(width * height, 0.0);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<double> position(0.0, 1.0);
    std::uniform_real_distribution<double> brightness(std::log(0.02), std::log(0.8));
    const std::size_t stars = width * height / 2500;
    const double sigma = 1.5;
    for (std::size_t s = 0; s < stars; ++s) {
        const auto cx = static_cast<std::size_t>(position(generator) * static_cast<double>(width));
        const auto cy = static_cast<std::size_t>(position(generator) * static_cast<double>(height));
        const double peak = std::exp(brightness(generator));
        result.star_pixels.push_back(cy * width + cx);
        result.star_peaks.push_back(peak);
        const std::size_t r = 8;
        for (std::size_t y = cy > r ? cy - r : 0; y < std::min(height, cy + r + 1); ++y) {
            for (std::size_t x = cx > r ? cx - r : 0; x < std::min(width, cx + r + 1); ++x) {
                const double dx = static_cast<double>(x) - static_cast<double>(cx);
                const double dy = static_cast<double>(y) - static_cast<double>(cy);
                result.light[y * width + x] +=
                    peak * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
            }
        }
    }
    result.galaxy_x = width / 2;
    result.galaxy_y = height / 2;
    result.galaxy_peak = galaxy_peak;
    const double gw = galaxy_width * static_cast<double>(width);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double dx = (static_cast<double>(x) - static_cast<double>(result.galaxy_x)) / gw;
            const double dy =
                (static_cast<double>(y) - static_cast<double>(result.galaxy_y)) / (0.6 * gw);
            result.light[y * width + x] += galaxy_peak * std::exp(-0.5 * (dx * dx + dy * dy));
        }
    }
    return result;
}

/// background + objects + noise (subtract), or (flat + objects) * background + noise (divide,
/// with background the vignetting), rounded to float.
Image sky(std::size_t width, std::size_t height, std::size_t channels, const Surface& background,
          const Objects& on_top, double noise, unsigned seed, bool multiplied = false,
          double flat = 0.0) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    // A width of 0 is not allowed by the distribution: unit noise, scaled.
    std::normal_distribution<double> distribution(0.0, 1.0);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double b =
                    background(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5, c);
                const double light = on_top.light[y * width + x];
                const double value = multiplied ? (flat + light) * b : b + light;
                image.at(x, y, c) = static_cast<float>(value + noise * distribution(generator));
            }
        }
    }
    return image;
}

/// No objects at all.
Objects nothing(std::size_t pixels) {
    Objects result;
    result.light.assign(pixels, 0.0);
    return result;
}

/// The centre of pixel i along an axis.
double middle(std::size_t i) { return static_cast<double>(i) + 0.5; }

/// u and v on the scale -1 .. 1 across the image.
double u_of(double x, std::size_t width) { return 2.0 * x / static_cast<double>(width) - 1.0; }

/// The largest minus the smallest of (input - output) - background over all pixels of a
/// channel: how far the removed surface is from the true one, apart from a constant.
double peak_to_peak_error(const Image& input, const Image& output, const Surface& background,
                          std::size_t channel) {
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -lowest;
    for (std::size_t y = 0; y < input.height(); ++y) {
        for (std::size_t x = 0; x < input.width(); ++x) {
            const double removed = static_cast<double>(input.at(x, y, channel)) -
                                   static_cast<double>(output.at(x, y, channel));
            const double error = removed - background(static_cast<double>(x) + 0.5,
                                                      static_cast<double>(y) + 0.5, channel);
            lowest = std::min(lowest, error);
            highest = std::max(highest, error);
        }
    }
    return highest - lowest;
}

double median(std::vector<double> values) {
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

/// The message of the ProcessError the process throws, and checks that the image stays.
std::string refusal(const Image& original, const ParameterSet& set) {
    Image image = original;
    std::string message;
    try {
        removal().apply(image, set);
    } catch (const starbench::ProcessError& error) {
        message = error.what();
    }
    CHECK(starbench::test::identical(image, original));
    return message;
}

/// A light-pollution gradient that differs per channel: a slope, a curve towards one edge and a
/// twist, between about 0.07 and 0.16.
double gradient(double x, double y, std::size_t channel, std::size_t width, std::size_t height) {
    const double u = u_of(x, width);
    const double v = u_of(y, height);
    const double c = static_cast<double>(channel);
    return 0.1 + (0.02 + 0.005 * c) * u + 0.015 * v * v - 0.008 * u * v + 0.004 * c * v;
}

} // namespace

TEST_CASE("gradient_removal declares its parameters and refuses senseless combinations",
          "[gradient_removal]") {
    const auto& declaration = removal().declaration();
    CHECK(declaration.label == "Gradient Removal");
    CHECK(declaration.keeps_size);
    REQUIRE(declaration.parameters.size() == 10);
    const char* names[] = {"model",      "sampling", "excluded_cells", "degree",    "stiffness",
                           "correction", "result",   "samples_across", "tolerance", "keep_level"};
    const bool advanced[] = {false, false, true, false, false, false, false, true, true, true};
    // The model each parameter belongs to, or "" for both.
    const char* used_with[] = {"", "", "", "polynomial", "flexible", "", "", "polynomial", "", ""};
    for (std::size_t i = 0; i < declaration.parameters.size(); ++i) {
        CAPTURE(i);
        const auto& parameter = declaration.parameters[i];
        CHECK(parameter.identifier == names[i]);
        CHECK(parameter.advanced == advanced[i]);
        if (std::string(used_with[i]).empty()) {
            CHECK_FALSE(parameter.used_when.has_value());
        } else {
            REQUIRE(parameter.used_when.has_value());
            CHECK(parameter.used_when->parameter == "model");
            CHECK(parameter.used_when->options == std::vector<std::string>{used_with[i]});
        }
    }
    const ParameterSet defaults = removal().default_parameters();
    CHECK(defaults.choice("model") == "polynomial");
    CHECK(defaults.choice("sampling") == "automatic");
    CHECK(defaults.text("excluded_cells").empty());
    CHECK(defaults.integer("degree") == 2);
    CHECK(defaults.real("stiffness") == 20.0);
    CHECK(defaults.choice("correction") == "subtract");
    CHECK(defaults.integer("samples_across") == 24);
    CHECK(defaults.real("tolerance") == 2.5);
    CHECK(defaults.boolean("keep_level"));
    CHECK(defaults.choice("result") == "corrected");
    CHECK_FALSE(removal().check(defaults).has_value());
    const auto* stiffness_parameter = declaration.find_parameter("stiffness");
    REQUIRE(stiffness_parameter);
    const auto& stiffness = std::get<starbench::RealParameter>(stiffness_parameter->kind);
    CHECK(stiffness.scale == starbench::ControlScale::logarithmic);
    CHECK(stiffness.minimum == 2.0);
    CHECK(stiffness.maximum == 100.0);
    CHECK(stiffness.unit == "%");

    // The grid of the polynomial does not limit the flexible surface.
    ParameterSet flexible_few = settings(6, "subtract", 13);
    flexible_few.set("model", std::string("flexible"));
    CHECK_FALSE(removal().check(flexible_few).has_value());
    flexible_few.set("correction", std::string("divide"));
    flexible_few.set("keep_level", false);
    CHECK(removal().check(flexible_few).has_value());

    ParameterSet set = removal().default_parameters();
    CHECK_THROWS_AS(set.set("degree", std::int64_t{0}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("degree", std::int64_t{7}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("samples_across", std::int64_t{3}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("samples_across", std::int64_t{101}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("tolerance", 1.9), starbench::ParameterError);

    // Too few samples for the degree.
    CHECK_FALSE(removal().check(settings(1, "subtract", 4)).has_value());
    CHECK_FALSE(removal().check(settings(6, "subtract", 14)).has_value());
    const auto few = removal().check(settings(6, "subtract", 13));
    REQUIRE(few.has_value());
    CHECK_THAT(*few, ContainsSubstring("With Degree 6, Samples across must be at least 14"));
    CHECK(removal().check(settings(2, "subtract", 5)).has_value());
    // Divide without keeping the level would give a background of 1.
    const auto divide = removal().check(settings(2, "divide", 24, 2.5, false));
    REQUIRE(divide.has_value());
    CHECK_THAT(*divide, ContainsSubstring("Divide always keeps the background level"));
    CHECK_FALSE(removal().check(settings(2, "subtract", 24, 2.5, false)).has_value());
    // The extremes together.
    CHECK_FALSE(removal().check(settings(6, "divide", 100, 10.0)).has_value());
    CHECK_FALSE(removal().check(settings(1, "subtract", 4, 2.0, false)).has_value());
}

TEST_CASE("gradient_removal removes a plane exactly", "[gradient_removal]") {
    // Without noise and objects, a plane is fitted exactly: the median of a plane over a cell is
    // its value at the cell centre, and the level kept is its value at the image centre.
    const std::size_t width = 240;
    const std::size_t height = 150;
    const Surface plane = [&](double x, double y, std::size_t c) {
        return 0.2 + 0.05 * u_of(x, width) -
               (0.03 + 0.01 * static_cast<double>(c)) * u_of(y, height);
    };
    const Image original = sky(width, height, 3, plane, nothing(width * height), 0.0, 1);
    for (const std::int64_t degree : {1, 2, 3}) {
        CAPTURE(degree);
        Image image = original;
        removal().apply(image, settings(degree));
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            bool flat = true;
            for (const float value : image.plane(c)) {
                // The input is rounded to float: 0.25 has a spacing of 3e-8.
                flat = flat && std::abs(static_cast<double>(value) - 0.2) <= 1e-6;
            }
            CHECK(flat);
        }
    }
    // Divided: the result is flat at the same level.
    Image divided = original;
    removal().apply(divided, settings(1, "divide"));
    for (std::size_t c = 0; c < 3; ++c) {
        bool flat = true;
        for (const float value : divided.plane(c)) {
            flat = flat && std::abs(static_cast<double>(value) - 0.2) <= 1e-6;
        }
        CHECK(flat);
    }
}

TEST_CASE("gradient_removal removes a gradient under stars, a galaxy and noise",
          "[gradient_removal]") {
    const std::size_t width = 600;
    const std::size_t height = 400;
    const double noise = 0.002;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Objects on_top = objects(width, height, 3);
    const Image original = sky(width, height, 3, background, on_top, noise, 4);

    Image image = original;
    removal().apply(image, settings());
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        // The gradient spans about 0.06 (30 noise widths); what is left of it is within 4e-4,
        // a fifth of the noise width, everywhere in the image, corners included.
        CHECK(peak_to_peak_error(original, image, background, c) < 4e-4);

        // The level kept is the typical brightness of the sky: the median of the true
        // background over the pixels of sky (not the galaxy nor stars), to within half a noise
        // width. (The process takes the median over the grid cells it uses, which leave out a
        // different part around the galaxy than the pixels sampled here.)
        std::vector<double> true_background;
        std::vector<double> result_background;
        for (std::size_t y = 0; y < height; y += 3) {
            for (std::size_t x = 0; x < width; x += 3) {
                if (on_top.light[y * width + x] < 1e-4) {
                    true_background.push_back(background(middle(x), middle(y), c));
                    result_background.push_back(image.at(x, y, c));
                }
            }
        }
        const double kept = median(result_background);
        CHECK_THAT(kept, WithinAbs(median(true_background), 0.5 * noise));

        // Stars are not background: every star keeps its own light above the sky, to within the
        // noise of its brightest pixel (5 noise widths).
        double worst_star = 0.0;
        for (std::size_t s = 0; s < on_top.star_pixels.size(); ++s) {
            const std::size_t i = on_top.star_pixels[s];
            const double above = static_cast<double>(image.plane(c)[i]) - kept;
            worst_star = std::max(worst_star, std::abs(above - on_top.light[i]));
        }
        CHECK(worst_star < 5.0 * noise);

        // The galaxy too: the mean over 9 x 9 pixels at its centre is still its light above the
        // sky, to within the noise of that mean and the fit.
        double above_sum = 0.0;
        double light_sum = 0.0;
        for (std::size_t y = on_top.galaxy_y - 4; y <= on_top.galaxy_y + 4; ++y) {
            for (std::size_t x = on_top.galaxy_x - 4; x <= on_top.galaxy_x + 4; ++x) {
                above_sum += static_cast<double>(image.at(x, y, c)) - kept;
                light_sum += on_top.light[y * width + x];
            }
        }
        CHECK(light_sum / 81.0 > 0.045);
        CHECK_THAT(above_sum / 81.0, WithinAbs(light_sum / 81.0, 1e-3));
    }

    // Without keeping the level, the background ends up around 0, and the result is the one with
    // the level kept, minus the level.
    Image zero = original;
    removal().apply(zero, settings(2, "subtract", 24, 2.5, false));
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(peak_to_peak_error(original, zero, background, c) < 4e-4);
        std::vector<double> differences;
        for (std::size_t i = 0; i < zero.plane_size(); i += 7) {
            differences.push_back(static_cast<double>(image.plane(c)[i]) - zero.plane(c)[i]);
        }
        const auto [low, high] = std::minmax_element(differences.begin(), differences.end());
        CHECK(*high - *low < 1e-7); // a constant, up to float rounding
        std::vector<double> sky_values;
        for (std::size_t i = 0; i < zero.plane_size(); i += 5) {
            if (on_top.light[i] < 1e-4) {
                sky_values.push_back(zero.plane(c)[i]);
            }
        }
        CHECK_THAT(median(sky_values), WithinAbs(0.0, 3e-4));
    }
}

TEST_CASE("gradient_removal follows the degree, grid and tolerance", "[gradient_removal]") {
    const std::size_t width = 600;
    const std::size_t height = 400;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Objects on_top = objects(width, height, 6);
    const Image original = sky(width, height, 1, background, on_top, 0.002, 7);

    // A plane cannot follow the curve and the twist: degree 1 leaves much more behind.
    Image plane = original;
    removal().apply(plane, settings(1));
    const double plane_error = peak_to_peak_error(original, plane, background, 0);
    CHECK(plane_error > 0.01);

    // Every degree from 2 up removes the quadratic gradient; higher degrees follow the noise of
    // the cell levels a little more.
    for (const std::int64_t degree : {2, 3, 4, 5, 6}) {
        CAPTURE(degree);
        Image image = original;
        removal().apply(image, settings(degree, "subtract", 2 * (degree + 1) + 10));
        CHECK(peak_to_peak_error(original, image, background, 0) < 1.5e-3);
    }

    // Grids from the coarsest the degree allows to the finest: the gradient goes. Coarse grids
    // have few cells free of the galaxy, so they fit less closely.
    for (const std::int64_t across : {6, 8, 12, 48, 100}) {
        for (const double tolerance : {2.0, 2.5}) {
            CAPTURE(across, tolerance);
            Image image = original;
            removal().apply(image, settings(2, "subtract", across, tolerance));
            CHECK(peak_to_peak_error(original, image, background, 0) < 1.5e-3);
        }
    }

    // The largest tolerance keeps the cells on the galaxy, which pulls the surface up there:
    // part of the galaxy is taken for background. The default leaves it alone.
    Image strict = original;
    removal().apply(strict, settings(2, "subtract", 12, 2.5));
    Image loose = original;
    removal().apply(loose, settings(2, "subtract", 12, 10.0));
    const double strict_error = peak_to_peak_error(original, strict, background, 0);
    const double loose_error = peak_to_peak_error(original, loose, background, 0);
    CHECK(strict_error < 5e-4);
    CHECK(loose_error > 4.0 * strict_error);
    CHECK(loose_error < 0.05);
}

TEST_CASE("gradient_removal divides out vignetting", "[gradient_removal]") {
    const std::size_t width = 450;
    const std::size_t height = 300;
    // Vignetting: 1 in the middle, 0.7 in the corners.
    const Surface vignetting = [&](double x, double y, std::size_t) {
        const double u = u_of(x, width);
        const double v = u_of(y, height);
        return 1.0 - 0.15 * (u * u + v * v);
    };
    const double flat = 0.08;
    const Objects on_top = objects(width, height, 9, 0.03);
    const Image original = sky(width, height, 3, vignetting, on_top, 0.001, 10, true, flat);
    Image image = original;
    removal().apply(image, settings(2, "divide"));

    // The result is (flat + objects) * level / flat: the background flat at the level, the
    // objects in proportion. ratio = output / (flat + objects) must be the same everywhere.
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -lowest;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double input = original.at(x, y, c);
                const double true_vignetting = vignetting(middle(x), middle(y), c);
                // output / input = level / fitted surface; times the true surface it is the
                // level divided by the fit's relative error.
                const double ratio =
                    static_cast<double>(image.at(x, y, c)) / input * true_vignetting;
                lowest = std::min(lowest, ratio);
                highest = std::max(highest, ratio);
            }
        }
        // The fit is within half a percent of the vignetting everywhere.
        CHECK((highest - lowest) / highest < 5e-3);
    }
}

TEST_CASE("gradient_removal refuses what it cannot fit and leaves the image",
          "[gradient_removal]") {
    // One pixel, and a few: too few cells.
    Image pixel(1, 1, 3);
    pixel.at(0, 0, 0) = 0.1F;
    CHECK(refusal(pixel, settings()) ==
          "Gradient Removal: only 1 of the 1 grid cells of the red channel look like sky "
          "background, too few to fit a surface of degree 2, which needs at least 12. Lower the "
          "degree, raise Samples across or Tolerance, or crop away borders without data. Very "
          "small images cannot be corrected.");
    Image mono(3, 2, 1);
    CHECK_THAT(refusal(mono, settings()),
               ContainsSubstring("only 6 of the 6 grid cells of the image look like sky"));

    // A background that crosses 0 cannot be divided by.
    const std::size_t width = 200;
    const std::size_t height = 100;
    const Objects none = nothing(width * height);
    const Image crossing = sky(
        width, height, 1, [&](double x, double, std::size_t) { return 0.1 + 0.2 * u_of(x, width); },
        none, 0.0, 1);
    CHECK_THAT(refusal(crossing, settings(1, "divide")),
               ContainsSubstring("the fitted background of the image reaches 0 or below"));
    const Image negative = sky(
        width, height, 3,
        [&](double x, double, std::size_t c) {
            return c == 1 ? -0.1 + 0.01 * u_of(x, width) : 0.1;
        },
        none, 0.0, 1);
    CHECK_THAT(refusal(negative, settings(1, "divide")),
               ContainsSubstring("the background level of the green channel is -0.") &&
                   ContainsSubstring("at or below 0"));
    // Subtracting works for both: the result is flat, at the level of the cell centres'
    // median, which the uneven cell widths (200 pixels in 24 cells) put slightly off -0.1.
    Image image = negative;
    removal().apply(image, settings(1));
    CHECK_THAT(image.at(0, 0, 1), WithinAbs(image.at(199, 99, 1), 1e-7));
    CHECK_THAT(image.at(0, 0, 1), WithinAbs(-0.1, 1e-4));
}

TEST_CASE("gradient_removal handles NaN, infinities, empty borders and constant images",
          "[gradient_removal]") {
    const std::size_t width = 300;
    const std::size_t height = 200;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Objects on_top = objects(width, height, 12);
    Image original = sky(width, height, 3, background, on_top, 0.002, 13);
    // A border without data on the left, as stacking leaves it, and NaN and infinities spread
    // over the image; the third channel has no finite value at all.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < 40; ++x) {
                original.at(x, y, c) = nan;
            }
        }
        for (std::size_t i = 0; i < original.plane_size(); i += 97) {
            original.plane(c)[i] = i % 2 == 0 ? inf : -inf;
        }
    }
    for (std::size_t i = 0; i < original.plane_size(); ++i) {
        original.plane(2)[i] = i % 3 == 0 ? inf : nan;
    }
    Image image = original;
    removal().apply(image, settings());
    for (std::size_t c = 0; c < 2; ++c) {
        CAPTURE(c);
        double lowest = std::numeric_limits<double>::infinity();
        double highest = -lowest;
        bool special_kept = true;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const float in = original.at(x, y, c);
                const float out = image.at(x, y, c);
                if (!std::isfinite(in)) {
                    special_kept = special_kept && (std::isnan(in) ? std::isnan(out) : out == in);
                    continue;
                }
                const double error =
                    static_cast<double>(in) - out -
                    background(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5, c);
                lowest = std::min(lowest, error);
                highest = std::max(highest, error);
            }
        }
        CHECK(special_kept);
        CHECK(highest - lowest < 6e-4);
    }
    bool third_kept = true;
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        third_kept = third_kept && std::bit_cast<std::uint32_t>(image.plane(2)[i]) ==
                                       std::bit_cast<std::uint32_t>(original.plane(2)[i]);
    }
    CHECK(third_kept);

    // A constant image stays as it is, with either correction.
    for (const char* correction : {"subtract", "divide"}) {
        CAPTURE(correction);
        Image constant(97, 61, 3);
        for (float& sample : constant.samples()) {
            sample = 0.3F;
        }
        const Image before = constant;
        removal().apply(constant, settings(3, correction));
        CHECK(starbench::test::identical(constant, before));
    }
}

TEST_CASE("gradient_removal treats each channel like a mono image", "[gradient_removal]") {
    const std::size_t width = 211;
    const std::size_t height = 137;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Image rgb = sky(width, height, 3, background, objects(width, height, 14), 0.003, 15);
    for (const char* correction : {"subtract", "divide"}) {
        CAPTURE(correction);
        Image result = rgb;
        removal().apply(result, settings(3, correction, 20));
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            Image mono(width, height, 1);
            std::copy(rgb.plane(c).begin(), rgb.plane(c).end(), mono.samples().begin());
            removal().apply(mono, settings(3, correction, 20));
            CHECK(
                std::equal(mono.samples().begin(), mono.samples().end(), result.plane(c).begin()));
        }
    }
}

TEST_CASE("gradient_removal does not depend on the number of threads", "[gradient_removal]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    const std::size_t width = 613;
    const std::size_t height = 409;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    Image original = sky(width, height, 4, background, objects(width, height, 16), 0.002, 17);
    starbench::test::add_special_values(original, 16);
    for (const char* correction : {"subtract", "divide"}) {
        CAPTURE(correction);
        const ParameterSet set = settings(4, correction, 40, 2.0);
        Image single = original;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        removal().apply(single, set, one_thread);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            removal().apply(multi, set, context);
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("gradient_removal stops when cancelled and leaves the image as it was",
          "[gradient_removal]") {
    const std::size_t width = 512;
    const std::size_t height = 512;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Image original = sky(width, height, 3, background, objects(width, height, 18), 0.002, 19);
    std::size_t total = 0;
    {
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double) { ++total; };
        Image image = original;
        removal().apply(image, settings(), context);
    }
    REQUIRE(total > 3);
    // Cancelled at the first report (while measuring the cells) and at the second to last
    // (while correcting).
    for (const std::size_t at : {std::size_t{1}, total - 1}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        context.progress = [&](double) {
            if (++reports == at) {
                cancel = true;
            }
        };
        Image image = original;
        CHECK_THROWS_AS(removal().apply(image, settings(), context), starbench::ProcessCancelled);
        CHECK(reports == at);
        CHECK(starbench::test::identical(image, original));
    }
}

namespace {

/// FNV-1a over the bytes of the samples (little-endian), plane after plane.
std::uint64_t fingerprint(const Image& image) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const float sample : image.samples()) {
        const auto bits = std::bit_cast<std::uint32_t>(sample);
        for (unsigned byte = 0; byte < 4; ++byte) {
            hash ^= (bits >> (8U * byte)) & 0xFFU;
            hash *= 0x100000001b3ULL;
        }
    }
    return hash;
}

/// A sky made with additions, multiplications and divisions only (the same on every platform):
/// a gradient, a broad blob, stars with rational profiles and noise from a linear congruential
/// generator.
Image arithmetic_sky(std::size_t width, std::size_t height, std::size_t channels,
                     std::uint32_t seed) {
    Image image(width, height, channels);
    std::uint32_t state = seed;
    const auto uniform = [&] {
        state = state * 1664525U + 1013904223U;
        return static_cast<double>(state >> 8U) / 16777216.0;
    };
    std::vector<double> stars;
    for (std::size_t s = 0; s < width * height / 400; ++s) {
        const double x = uniform() * static_cast<double>(width);
        const double y = uniform() * static_cast<double>(height);
        const double peak = 0.01 + 0.5 * uniform() * uniform();
        stars.insert(stars.end(), {x, y, peak});
    }
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double u = u_of(middle(x), width);
                const double v = u_of(middle(y), height);
                const auto k = static_cast<double>(c);
                double value = 0.1 + (0.02 + 0.004 * k) * u - 0.01 * v + 0.012 * u * u * v +
                               0.008 * v * v + 0.003 * k * u * v;
                const double du = u - 0.3;
                const double dv = v + 0.2;
                value += 0.01 / (1.0 + 20.0 * (du * du + dv * dv));
                for (std::size_t s = 0; s < stars.size(); s += 3) {
                    const double dx = middle(x) - stars[s];
                    const double dy = middle(y) - stars[s + 1];
                    const double q = 1.0 + (dx * dx + dy * dy) / 2.25;
                    if (q < 40.0) {
                        value += stars[s + 2] / (q * q * q);
                    }
                }
                const double noise = uniform() + uniform() + uniform() + uniform() - 2.0;
                image.at(x, y, c) = static_cast<float>(value + 0.003 * noise);
            }
        }
    }
    return image;
}

/// A nebula that fills most of the frame, made with additions, multiplications and divisions only
/// (the same on every platform): light of about 25 noise widths that varies gently, with three
/// patches of dark sky (soft edges, off the middle) that leave about a third of the frame free.
double arithmetic_nebula(double u, double v, double aspect) {
    const double patches[3][3] = {{-0.55, -0.45, 0.32}, {0.5, 0.35, 0.3}, {0.05, 0.7, 0.22}};
    double free = 0.0;
    for (const auto& patch : patches) {
        const double du = u - patch[0];
        const double dv = (v - patch[1]) * aspect;
        const double r2 = (du * du + dv * dv) / (patch[2] * patch[2]);
        free = std::max(free, 1.0 / (1.0 + r2 * r2 * r2 * r2));
    }
    return 0.05 * (1.0 - free) * (1.0 + 0.2 * u * v);
}

/// A sky with that nebula in the channels marked in nebula, on a gradient with noise of about
/// 0.002 from a linear congruential generator; channels marked in empty have no finite sample.
Image arithmetic_filled(std::size_t width, std::size_t height, const std::vector<int>& nebula,
                        const std::vector<int>& empty, std::uint32_t seed) {
    Image image(width, height, nebula.size());
    std::uint32_t state = seed;
    const auto uniform = [&] {
        state = state * 1664525U + 1013904223U;
        return static_cast<double>(state >> 8U) / 16777216.0;
    };
    const double aspect = static_cast<double>(height) / static_cast<double>(width);
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double u = u_of(middle(x), width);
                const double v = u_of(middle(y), height);
                double value = 0.1 + 0.02 * u + 0.015 * v * v - 0.008 * u * v;
                if (nebula[c] != 0) {
                    value += arithmetic_nebula(u, v, aspect);
                }
                const double noise = uniform() + uniform() + uniform() + uniform() - 2.0;
                image.at(x, y, c) = empty[c] != 0 ? std::numeric_limits<float>::quiet_NaN()
                                                  : static_cast<float>(value + 0.0035 * noise);
            }
        }
    }
    return image;
}

} // namespace

TEST_CASE("gradient_removal keeps the results of its polynomial", "[gradient_removal]") {
    Image mono = arithmetic_sky(160, 110, 1, 21);
    Image colour = arithmetic_sky(97, 143, 3, 22);
    colour.at(3, 4, 0) = std::numeric_limits<float>::quiet_NaN();
    colour.at(50, 60, 1) = std::numeric_limits<float>::infinity();
    for (std::size_t y = 0; y < colour.height(); ++y) {
        colour.at(0, y, 2) = std::numeric_limits<float>::quiet_NaN();
    }
    const std::vector<ParameterSet> sets = {
        settings(),
        settings(1, "subtract", 8, 2.0),
        settings(4, "divide", 30, 3.0),
        settings(6, "subtract", 100, 10.0, false),
        settings(3, "divide", 14, 2.5),
        settings(2, "subtract", 50, 2.2, false),
    };
    // The fingerprints of the results since the correction is rounded to a float sample before
    // it is subtracted or divided by (as the correction layer holds it); before, the input less
    // the surface plus the level was rounded once, which differs by at most a unit in the last
    // place of the result and half a unit of the correction.
    const std::vector<std::uint64_t> expected = {
        0xd016370c58524c4fULL, 0x13c6d2b830da5b0eULL, 0xa3a72ca8b905a16cULL, 0x6f76e2efafc9b111ULL,
        0xcd481a374c61a886ULL, 0x78353568fce12797ULL, 0xdf56536baf1f1b78ULL, 0x8a8397d9da062c63ULL,
        0x4e6d2795b961118aULL, 0xb68d0680ad36ec84ULL, 0xf9dd544a1895b89dULL, 0x213fc492041642f8ULL,
    };
    std::size_t index = 0;
    for (const Image* image : {&mono, &colour}) {
        for (const ParameterSet& set : sets) {
            CAPTURE(index);
            Image result = *image;
            removal().apply(result, set);
            CHECK(fingerprint(result) == expected[index]);
            ++index;
        }
    }
}

// --- The background kept beside the result -------------------------------------------------------

namespace {

/// Whether two images have the same samples, bit for bit (metadata is not compared).
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return starbench::test::identical(x, y);
}

/// The settings of the comparisons below: both models, both corrections, with and without the
/// level kept.
std::vector<ParameterSet> layer_settings() {
    std::vector<ParameterSet> sets = {settings(), settings(3, "divide", 14, 2.5),
                                      settings(2, "subtract", 24, 2.5, false)};
    for (std::size_t i = 0; i < 3; ++i) {
        ParameterSet flexible = sets[i];
        flexible.set("model", std::string("flexible"));
        sets.push_back(flexible);
    }
    return sets;
}

/// A mono and a colour sky, the colour one with NaN and an infinity.
std::vector<Image> layer_skies() {
    Image colour = arithmetic_sky(97, 143, 3, 22);
    colour.at(3, 4, 0) = std::numeric_limits<float>::quiet_NaN();
    colour.at(50, 60, 1) = std::numeric_limits<float>::infinity();
    for (std::size_t y = 0; y < colour.height(); ++y) {
        colour.at(0, y, 2) = std::numeric_limits<float>::quiet_NaN();
    }
    return {arithmetic_sky(160, 110, 1, 21), colour};
}

/// Weights of the document's size that rise from left to right, 0 and 1 at the sides.
Image soft_weights(std::size_t width, std::size_t height) {
    Image weights(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double t = static_cast<double>(x) / static_cast<double>(width - 1);
            weights.at(x, y) = static_cast<float>(std::clamp(1.5 * t - 0.25, 0.0, 1.0));
        }
    }
    return weights;
}

} // namespace

TEST_CASE("gradient_removal names its background and the parameters that give it",
          "[gradient_removal]") {
    const auto fitted = removal().fitted_model(settings());
    REQUIRE(fitted.has_value());
    CHECK(fitted->name == "Background");
    CHECK_FALSE(fitted->divides);
    CHECK(fitted->model.choice("result") == "background");
    CHECK(fitted->correction.choice("result") == "correction");
    CHECK(fitted->model.integer("degree") == 2);
    const auto divided = removal().fitted_model(settings(3, "divide"));
    REQUIRE(divided.has_value());
    CHECK(divided->divides);
    for (const char* result : {"background", "correction"}) {
        ParameterSet set = settings();
        set.set("result", std::string(result));
        CHECK_FALSE(removal().fitted_model(set).has_value());
    }
    // Other processes fit no model.
    const Process* stretch = starbench::find_process("midtone_stretch");
    REQUIRE(stretch != nullptr);
    CHECK_FALSE(stretch->fitted_model(stretch->default_parameters()).has_value());
}

TEST_CASE("gradient_removal: the correction layer blended onto the image is the corrected image",
          "[gradient_removal][document]") {
    for (const Image& sky : layer_skies()) {
        for (const ParameterSet& set : layer_settings()) {
            CAPTURE(sky.channels(), set.choice("model"), set.choice("correction"),
                    set.boolean("keep_level"));
            Image corrected = sky;
            removal().apply(corrected, set);
            ParameterSet correction_set = set;
            correction_set.set("result", std::string("correction"));
            Image correction = sky;
            removal().apply(correction, correction_set);

            starbench::Document document(sky);
            const LayerId target = document.active_layer();
            CHECK_FALSE(document.apply_keeping_model(removal(), set, starbench::ModelKept::layer)
                            .has_value());
            REQUIRE(document.layer_count() == 2);
            const starbench::Layer& layer = document.layer_at(1);
            CHECK(layer.name() == "Background");
            CHECK(layer.blend_mode() == (set.choice("correction") == "divide"
                                             ? starbench::BlendMode::divide
                                             : starbench::BlendMode::subtract));
            CHECK_FALSE(layer.clipped());
            CHECK(layer.mask() == nullptr);
            CHECK(same_samples(*layer.pixels(), correction));
            // The target is as it was and stays active.
            CHECK(same_samples(*document.layer(target).pixels(), sky));
            CHECK(document.active_layer() == target);
            CHECK(same_samples(*document.render(), corrected));
            // Merged down, the target holds the corrected image.
            (void)document.merge_down(layer.id());
            CHECK(same_samples(*document.layer(target).pixels(), corrected));
        }
    }
}

TEST_CASE("gradient_removal keeps its background as an image of its own in the same run",
          "[gradient_removal][document]") {
    for (const Image& sky : layer_skies()) {
        for (const ParameterSet& set : layer_settings()) {
            CAPTURE(sky.channels(), set.choice("model"), set.choice("correction"));
            Image corrected = sky;
            removal().apply(corrected, set);
            Image background = sky;
            removal().apply(background, removal().fitted_model(set)->model);

            Image image = sky;
            const Image model = removal().apply_keeping_model(image, set);
            CHECK(starbench::test::identical(image, corrected));
            CHECK(starbench::test::identical(model, background));

            starbench::Document document(sky);
            const auto kept =
                document.apply_keeping_model(removal(), set, starbench::ModelKept::separate_image);
            REQUIRE(kept.has_value());
            CHECK(same_samples(*kept, background));
            CHECK(same_samples(*document.render(), corrected));
            REQUIRE(document.history().size() == 1);
            CHECK(document.history()[0].process->kept_model ==
                  starbench::ModelKept::separate_image);
        }
    }
}

TEST_CASE("gradient_removal as a layer follows the selection and the layers around the target",
          "[gradient_removal][document]") {
    const Image sky = arithmetic_sky(97, 143, 3, 22);
    const Image other = arithmetic_sky(97, 143, 3, 23);
    for (const ParameterSet& set : layer_settings()) {
        CAPTURE(set.choice("model"), set.choice("correction"), set.boolean("keep_level"));
        // Documents alike: the target between other layers, with a layer clipped to it, and a
        // selection (inverted for kind 2).
        const auto make = [&](int kind) {
            starbench::Document document(other);
            const LayerId target = document.add_pixel_layer(sky, "Target", 1);
            document.set_layer_opacity(target, 0.6);
            document.set_layer_blend_mode(target, starbench::BlendMode::screen);
            document.set_layer_mask(target, soft_weights(97, 143));
            const LayerId glow = document.add_pixel_layer(other, "Glow", 2);
            document.set_layer_blend_mode(glow, starbench::BlendMode::multiply);
            document.set_layer_clipped(glow, true);
            const LayerId top = document.add_pixel_layer(other, "Top", 3);
            document.set_layer_opacity(top, 0.3);
            document.set_active_layer(target);
            Image weights = soft_weights(97, 143);
            for (float& weight : weights.samples()) {
                weight = 1.0F - weight * weight;
            }
            document.set_selection(weights);
            if (kind == 2) {
                document.invert_selection();
            }
            return document;
        };
        for (const int kind : {1, 2}) {
            CAPTURE(kind);
            starbench::Document in_place = make(kind);
            in_place.apply(removal(), set);
            starbench::Document layered = make(kind);
            const std::size_t steps = layered.history().size();
            const LayerId target = layered.active_layer();
            (void)layered.apply_keeping_model(removal(), set, starbench::ModelKept::layer);
            REQUIRE(layered.history().size() == steps + 1);
            const starbench::HistoryStep& step = layered.history().back();
            CHECK(step.kind == starbench::StepKind::process);
            CHECK(step.process->kept_model == starbench::ModelKept::layer);
            CHECK_THAT(step.description,
                       ContainsSubstring("as the layer 'Background' (") &&
                           ContainsSubstring(", clipped, masked by the selection)"));
            const std::size_t position = layered.position_of(target);
            const starbench::Layer& layer = layered.layer_at(position + 1);
            CHECK(layer.clipped());
            CHECK(layer.mask() != nullptr);
            CHECK(layered.layer_at(position + 2).name() == "Glow");
            CHECK(layered.active_layer() == target);
            const auto expected = in_place.render();
            const auto composite = layered.render();
            if (kind == 1) {
                // The selection's samples are the mask: bit for bit.
                CHECK(same_samples(*composite, *expected));
            } else {
                // An inverted selection's weights are rounded to floats in the mask.
                double largest = 0.0;
                for (std::size_t i = 0; i < composite->sample_count(); ++i) {
                    largest =
                        std::max(largest, std::abs(static_cast<double>(composite->samples()[i]) -
                                                   static_cast<double>(expected->samples()[i])));
                }
                CHECK(largest <= 1e-7);
            }

            // Undo takes the step back at once, redo brings it again.
            const Image before = *layered.render();
            layered.undo();
            CHECK(layered.layer_count() == in_place.layer_count());
            CHECK(layered.history_position() == steps);
            layered.redo();
            CHECK(layered.layer_count() == in_place.layer_count() + 1);
            CHECK(same_samples(*layered.render(), before));

            // Replayed on a document alike, the step lays the layer again.
            starbench::Document replayed = make(kind);
            replayed.replay(
                starbench::process_sequence(std::span(layered.history()).subspan(steps, 1)));
            CHECK(replayed.layer_count() == layered.layer_count());
            CHECK(same_samples(*replayed.render(), *layered.render()));
        }
    }
}

TEST_CASE("gradient_removal keeps its background only where it can",
          "[gradient_removal][document]") {
    const Image sky = arithmetic_sky(97, 143, 1, 22);
    starbench::Document document(sky);
    ParameterSet model_only = settings();
    model_only.set("result", std::string("background"));
    CHECK_THROWS_MATCHES(
        document.apply_keeping_model(removal(), model_only, starbench::ModelKept::layer),
        starbench::DocumentError,
        Catch::Matchers::MessageMatches(
            ContainsSubstring("Gradient Removal keeps no model with these settings")));
    const LayerId image = document.active_layer();
    document.set_layer_mask(image, soft_weights(97, 143));
    document.set_active_layer(image, true);
    const std::size_t steps = document.history().size();
    for (const auto kept : {starbench::ModelKept::layer, starbench::ModelKept::separate_image}) {
        CHECK_THROWS_MATCHES(document.apply_keeping_model(removal(), settings(), kept),
                             starbench::DocumentError,
                             Catch::Matchers::MessageMatches(ContainsSubstring("not with a mask")));
    }
    CHECK(document.history().size() == steps);
    CHECK(document.layer_count() == 1);
    // A second layer gets a name of its own.
    document.set_active_layer(image, false);
    (void)document.apply_keeping_model(removal(), settings(), starbench::ModelKept::layer);
    (void)document.apply_keeping_model(removal(), settings(), starbench::ModelKept::layer);
    REQUIRE(document.layer_count() == 3);
    CHECK(document.layer_at(1).name() == "Background 2");
    CHECK(document.layer_at(2).name() == "Background");
}

namespace {

/// A nebula that fills most of a frame: light of about 20 to 30 noise widths (0.002) that varies
/// gently, with three dark patches of sky (soft edges) that leave about a third of the frame free,
/// off the middle so that no polynomial is symmetric to them.
double filling_nebula(double x, double y, std::size_t width, std::size_t height) {
    const double u = u_of(x, width);
    const double v = u_of(y, height);
    const double patches[3][3] = {{-0.55, -0.45, 0.32}, {0.5, 0.35, 0.3}, {0.05, 0.7, 0.22}};
    double free = 0.0;
    for (const auto& patch : patches) {
        const double du = u - patch[0];
        const double dv = (v - patch[1]) * static_cast<double>(height) / static_cast<double>(width);
        const double r = std::sqrt(du * du + dv * dv) / patch[2];
        free = std::max(free, 1.0 / (1.0 + std::pow(r, 8.0)));
    }
    return 0.05 * (1.0 - free) * (1.0 + 0.2 * std::cos(2.5 * u + 1.0) * std::cos(2.0 * v));
}

/// What a run of gradient_removal gives: the image, the cautions and the findings.
struct Checked {
    Image image;
    std::vector<std::string> cautions;
    std::shared_ptr<const starbench::GradientRemovalFindings> findings;
};

Checked checked(const Image& original, const ParameterSet& set) {
    Checked result{.image = original, .cautions = {}, .findings = nullptr};
    ExecutionContext context;
    context.cautions = [&](std::string_view caution) { result.cautions.emplace_back(caution); };
    context.findings = [&](const std::any& found) {
        result.findings =
            std::any_cast<std::shared_ptr<const starbench::GradientRemovalFindings>>(found);
    };
    removal().apply(result.image, set, context);
    return result;
}

} // namespace

TEST_CASE("gradient_removal warns when its polynomial holds a nebula that fills the frame",
          "[gradient_removal]") {
    const std::size_t width = 600;
    const std::size_t height = 400;
    const double noise = 0.002;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    const Objects stars = objects(width, height, 3, 0.0);
    Objects nebula = stars;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            nebula.light[y * width + x] += filling_nebula(middle(x), middle(y), width, height);
        }
    }
    const Image filled = sky(width, height, 1, background, nebula, noise, 4);

    for (const std::int64_t degree : {1, 2, 3}) {
        CAPTURE(degree);
        const Checked run = checked(filled, settings(degree));
        REQUIRE(run.findings != nullptr);
        REQUIRE(run.findings->channels.size() == 1);
        const starbench::GradientModelCheck& check = run.findings->channels.front();
        CHECK(check.channel == "the image");
        // The noise width of a cell includes the gradient across it, here about a noise width.
        CHECK(check.noise >= noise);
        CHECK(check.noise < 1.3 * noise);
        CHECK(check.range >= 3.0 * check.noise);
        CHECK(check.depth >= 0.4 * check.noise);
        CHECK(check.warned);
        // One caution, the same sentence as in the findings, with the figures that triggered it
        // and what to try.
        REQUIRE(run.cautions.size() == 1);
        REQUIRE(run.findings->warnings == run.cautions);
        const std::string& caution = run.cautions.front();
        CHECK_THAT(caution, ContainsSubstring("the background model of the image may hold light "
                                              "of an object"));
        CHECK_THAT(caution, ContainsSubstring("noise widths ("));
        CHECK_THAT(caution, ContainsSubstring("Gradient Removal by Reference"));
        CHECK_THAT(caution, ContainsSubstring("a higher degree or the flexible surface"));
        CHECK((caution.find("a lower degree") != std::string::npos) == (degree > 1));
    }

    // The highest degree warns too, and has no higher one to suggest.
    const Checked highest = checked(filled, settings(6, "subtract", 30));
    REQUIRE(highest.findings != nullptr);
    REQUIRE(highest.findings->channels.front().warned);
    REQUIRE(highest.cautions.size() == 1);
    CHECK_THAT(highest.cautions.front(), ContainsSubstring("a lower degree"));
    CHECK_THAT(highest.cautions.front(), !ContainsSubstring("a higher degree"));
    CHECK_THAT(highest.cautions.front(),
               ContainsSubstring("does not follow, the flexible surface"));
}

TEST_CASE("gradient_removal checks each channel on its own and changes no pixel",
          "[gradient_removal]") {
    // The nebula in red only, a smooth sky in green, no finite sample in blue: two checks, the
    // red one warns, the green one does not, blue is left out.
    const Image colour = arithmetic_filled(600, 400, {1, 0, 0}, {0, 0, 1}, 32);
    const Checked three = checked(colour, settings());
    REQUIRE(three.findings != nullptr);
    REQUIRE(three.findings->channels.size() == 2);
    CHECK(three.findings->channels[0].channel == "the red channel");
    CHECK(three.findings->channels[0].warned);
    CHECK(three.findings->channels[1].channel == "the green channel");
    CHECK_FALSE(three.findings->channels[1].warned);
    REQUIRE(three.cautions.size() == 1);
    CHECK_THAT(three.cautions.front(),
               ContainsSubstring("the background model of the red channel may hold light"));
    CHECK(three.findings->warnings == three.cautions);

    // The corrected pixels are those of the process before it had the check: the fingerprints
    // below were taken with the source of that version, on the same frames. The mono frame
    // warns at every degree, so the check ran.
    const Image mono = arithmetic_filled(600, 400, {1}, {0}, 31);
    const std::vector<std::uint64_t> expected = {
        0xe2dded5810ceb154ULL, 0x33fe5e1955114adeULL, 0xd6319c1856fad50fULL,
        0x72ed02e2316739a6ULL, 0x95d3b3a689325636ULL, 0xfd6562029bad8cbeULL,
    };
    std::size_t index = 0;
    for (const Image* image : {&mono, &colour}) {
        for (const std::int64_t degree : {1, 2, 3}) {
            CAPTURE(index);
            const Checked run = checked(*image, settings(degree));
            REQUIRE(run.findings != nullptr);
            CHECK_FALSE(run.cautions.empty());
            CHECK(fingerprint(run.image) == expected[index]);
            ++index;
        }
    }
}

TEST_CASE("gradient_removal warns also when it keeps its correction as a layer",
          "[gradient_removal][document]") {
    const Image filled = arithmetic_filled(600, 400, {1}, {0}, 31);
    for (const auto kept : {starbench::ModelKept::layer, starbench::ModelKept::separate_image}) {
        CAPTURE(static_cast<int>(kept));
        starbench::Document document(filled);
        std::vector<std::string> cautions;
        std::shared_ptr<const starbench::GradientRemovalFindings> findings;
        ExecutionContext context;
        context.cautions = [&](std::string_view caution) { cautions.emplace_back(caution); };
        context.findings = [&](const std::any& found) {
            findings =
                std::any_cast<std::shared_ptr<const starbench::GradientRemovalFindings>>(found);
        };
        (void)document.apply_keeping_model(removal(), settings(), kept, context);
        REQUIRE(findings != nullptr);
        REQUIRE(findings->channels.size() == 1);
        CHECK(findings->channels.front().warned);
        REQUIRE(cautions.size() == 1);
        CHECK_THAT(cautions.front(), ContainsSubstring("may hold light of an object"));
    }
}

TEST_CASE("gradient_removal: the rule of the check", "[gradient_removal]") {
    using starbench::GradientModelCheck;
    const auto check = [](double noise, double range, double depth, double measuring) {
        return starbench::gradient_model_warns(GradientModelCheck{.channel = {},
                                                                  .noise = noise,
                                                                  .range = range,
                                                                  .depth = depth,
                                                                  .measuring = measuring,
                                                                  .warned = false});
    };
    // Cells of nine samples: measuring scatters a level by 1.2533 / 3 noise widths, so the range
    // must reach 4.18 and the depth 2.09 noise widths.
    const double nine = 1.2533 / 3.0;
    CHECK_FALSE(check(1.0, 4.0, 3.0, nine)); // range below 10 measuring scatters
    CHECK_FALSE(check(1.0, 5.0, 1.0, nine)); // depth below 5 measuring scatters
    CHECK(check(1.0, 4.2, 2.1, nine));
    // Large cells: 3 and 0.4 noise widths decide.
    CHECK(check(1.0, 3.0, 0.4, 0.01));
    CHECK_FALSE(check(1.0, 2.99, 3.0, 0.01));
    CHECK_FALSE(check(1.0, 30.0, 0.39, 0.01));
    // Without a noise width nothing warns.
    CHECK_FALSE(check(0.0, 1.0, 1.0, 0.0));
    CHECK_FALSE(check(std::numeric_limits<double>::quiet_NaN(), 30.0, 3.0, 0.0));
    CHECK_FALSE(check(std::numeric_limits<double>::infinity(), 30.0, 3.0, 0.0));
}

TEST_CASE("gradient_removal measures depth, noise and measuring scatter as it says",
          "[gradient_removal]") {
    // The depth: the median of the used residuals (2) less the value at rank
    // floor(0.05 (21 - 1)) = 1 of all, the second lowest (-4), in any order.
    std::vector<double> all = {3, -1, 7,   0,   2,   -4,  5,   1,   9,   -9, 4,
                               6, 8,  2.5, 1.5, 0.5, 3.5, 4.5, 5.5, 6.5, 7.5};
    std::vector<double> used = {3, 1, 2};
    CHECK(starbench::detail::model_depth(all, used) == 6.0);

    // The noise width of a cell is that of the samples its clipping kept, the level that of the
    // last round as before: 0 to 20 and ten bright samples that ten rounds take away one by one
    // leave 21 samples with a MAD of 5.
    std::vector<double> values;
    for (int i = 0; i <= 20; ++i) {
        values.push_back(i);
    }
    for (const double bright : {27.0, 29.0, 29.5, 30.0, 32.0, 34.0, 34.5, 38.0, 42.0, 45.0}) {
        values.push_back(bright);
    }
    std::vector<double> copy = values;
    std::vector<double> scratch;
    const starbench::detail::CellMeasure measure =
        starbench::detail::clipped_cell_measure(values, scratch, 36, 2.0);
    CHECK(measure.samples == 21);
    CHECK_THAT(measure.noise, WithinRel(1.4826 * 5.0, 1e-12));
    CHECK(measure.level == starbench::detail::clipped_cell_level(copy, scratch, 36, 2.0));

    // Cells of 3 x 3 pixels with offsets -4 .. 4 of 1/1024 around 0.25 (exact in floats): each
    // keeps its nine samples, with a MAD of 2/1024; the measuring scatter is 1.2533 noise widths
    // over 3.
    Image pattern(72, 48, 1);
    for (std::size_t y = 0; y < pattern.height(); ++y) {
        for (std::size_t x = 0; x < pattern.width(); ++x) {
            const double offset = static_cast<double>((x % 3) + 3 * (y % 3)) - 4.0;
            pattern.at(x, y) = static_cast<float>(0.25 + offset / 1024.0);
        }
    }
    const Checked run = checked(pattern, settings(2, "subtract", 24, 2.5));
    REQUIRE(run.findings != nullptr);
    const starbench::GradientModelCheck& found = run.findings->channels.front();
    CHECK_THAT(found.noise, WithinRel(1.4826 * 2.0 / 1024.0, 1e-12));
    CHECK_THAT(found.measuring, WithinRel(1.2533 * found.noise / 3.0, 1e-12));
    CHECK_FALSE(found.warned);
}

TEST_CASE("gradient_removal does not warn about a model of smooth sky", "[gradient_removal]") {
    const std::size_t width = 600;
    const std::size_t height = 400;
    const double noise = 0.002;
    const Surface background = [&](double x, double y, std::size_t c) {
        return gradient(x, y, c, width, height);
    };
    // Stars and a galaxy, and stars alone, on a gradient of about 30 noise widths that a
    // polynomial of degree 2 follows.
    for (const double galaxy : {0.05, 0.0}) {
        CAPTURE(galaxy);
        const Image original =
            sky(width, height, 3, background, objects(width, height, 3, galaxy), noise, 4);
        for (const std::int64_t degree : {2, 3, 4}) {
            CAPTURE(degree);
            const Checked run = checked(original, settings(degree));
            REQUIRE(run.findings != nullptr);
            REQUIRE(run.findings->channels.size() == 3);
            for (const starbench::GradientModelCheck& check : run.findings->channels) {
                CAPTURE(check.channel, check.depth / check.noise);
                CHECK(check.range >= 3.0 * check.noise);
                CHECK(check.depth < 0.4 * check.noise);
                CHECK_FALSE(check.warned);
            }
            CHECK(run.cautions.empty());
            CHECK(run.findings->warnings.empty());
        }
        // A plane cannot follow the curve of the gradient (7 noise widths): that gives the same
        // sign, and the warning says what to try then.
        const Checked plane = checked(original, settings(1));
        REQUIRE_FALSE(plane.cautions.empty());
        CHECK_THAT(plane.cautions.front(), ContainsSubstring("if it shows a gradient that it does "
                                                             "not follow, a higher degree"));
    }

    // A frame without noise, a model shown instead of the corrected image and the flexible
    // surface are not checked or do not warn.
    const Image clean = sky(
        width, height, 1, [](double, double, std::size_t) { return 0.1; }, nothing(width * height),
        0.0, 4);
    const Checked noiseless = checked(clean, settings());
    REQUIRE(noiseless.findings != nullptr);
    CHECK(noiseless.findings->channels.front().noise == 0.0);
    CHECK_FALSE(noiseless.findings->channels.front().warned);
    CHECK(noiseless.cautions.empty());

    Objects nebula = objects(width, height, 3, 0.0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            nebula.light[y * width + x] += filling_nebula(middle(x), middle(y), width, height);
        }
    }
    const Image filled = sky(width, height, 1, background, nebula, noise, 4);
    ParameterSet shown = settings();
    shown.set("result", std::string("background"));
    ParameterSet flexible = settings();
    flexible.set("model", std::string("flexible"));
    for (const ParameterSet& set : {shown, flexible}) {
        const Checked run = checked(filled, set);
        REQUIRE(run.findings != nullptr);
        CHECK(run.findings->channels.empty());
        REQUIRE(run.findings->samples.size() == 1);
        CHECK(run.findings->samples.front().cells.size() ==
              (run.findings->x_edges.size() - 1) * (run.findings->y_edges.size() - 1));
        CHECK(run.cautions.empty());
    }
}

TEST_CASE("gradient_removal measures the selection and corrects the whole layer",
          "[gradient_removal]") {
    Image sky(256, 256, 1);
    Image object(256, 256, 1);
    for (std::size_t y = 0; y < 256; ++y) {
        for (std::size_t x = 0; x < 256; ++x) {
            const bool inside = x >= 64 && x < 192 && y >= 64 && y < 192;
            const auto i = y * 256 + x;
            object.samples()[i] = inside ? 1.0F : 0.0F;
            sky.samples()[i] = 0.1F + static_cast<float>(x) * 0.0004F + (inside ? 0.04F : 0.0F);
        }
    }
    for (const std::string model : {"polynomial", "flexible"}) {
        CAPTURE(model);
        auto set = settings(1, "subtract", 16);
        set.set("model", model);
        set.set("sampling", std::string("outside"));
        starbench::Document doc(sky);
        CHECK_THROWS_WITH(doc.apply(removal(), set), ContainsSubstring("selection"));
        doc.set_selection(object);
        doc.set_selection_enabled(false);
        CHECK_THROWS_WITH(doc.apply(removal(), set), ContainsSubstring("selection"));
        doc.set_selection_enabled(true);
        const auto model_image =
            doc.apply_keeping_model(removal(), set, starbench::ModelKept::separate_image);
        REQUIRE(model_image.has_value());
        const auto corrected = doc.render();
        REQUIRE(doc.selection());
        const auto row = corrected->samples().subspan(128 * 256, 256);
        CHECK_THAT(row[224], WithinAbs(row[32], 0.0001));
        CHECK_THAT(row[80], WithinAbs(row[32] + 0.04, 0.0001));
        CHECK_THAT(row[176], WithinAbs(row[80], 0.0001));

        starbench::Document layered(sky);
        layered.set_selection(object);
        layered.invert_selection();
        set.set("sampling", std::string("inside"));
        (void)layered.apply_keeping_model(removal(), set, starbench::ModelKept::layer);
        CHECK(layered.layer_at(1).mask() == nullptr);
        CHECK(same_samples(*corrected, *layered.render()));
        REQUIRE(layered.selection());
        CHECK(layered.selection()->inverted());
        starbench::Document empty(sky);
        empty.set_selection(Image(256, 256, 1));
        CHECK_THROWS_WITH(empty.apply(removal(), set), ContainsSubstring("too few"));
    }
}

TEST_CASE("gradient_removal reports manual exclusions, rejected cells and gaps per channel",
          "[gradient_removal]") {
    Image field(256, 256, 3);
    std::fill(field.samples().begin(), field.samples().end(), 0.1F);
    for (std::size_t y = 0; y < 16; ++y) {
        for (std::size_t x = 0; x < 16; ++x) {
            field.at(x, y, 0) = 0.8F;
            field.at(x, y, 1) = std::numeric_limits<float>::quiet_NaN();
        }
    }
    using starbench::GradientCell;
    auto set = settings(1, "subtract", 16);
    const auto fit = checked(field, set).findings;
    REQUIRE(fit);
    REQUIRE(fit->samples.size() == 3);
    CHECK(fit->samples[0].cells[0] == GradientCell::rejected);
    CHECK(fit->samples[1].cells[0] == GradientCell::missing);
    CHECK(fit->samples[2].cells[0] == GradientCell::sky);
    CHECK_FALSE(fit->samples[0].poor_coverage);
    CHECK_FALSE(fit->samples[2].large_residual);

    CHECK(starbench::gradient_exclusions(2, 2, {0, 0, 0, 0}).empty());
    set.set("excluded_cells", starbench::gradient_exclusions(2, 2, {1, 0, 0, 0}));
    for (const std::string model : {"polynomial", "flexible"}) {
        CAPTURE(model);
        set.set("model", model);
        const auto masked = checked(field, set).findings;
        REQUIRE(masked);
        const std::size_t side = masked->x_edges.size() - 1;
        CHECK(side == (model == "flexible" ? 64 : 16));
        for (const auto& channel : masked->samples) {
            CHECK(channel.cells[0] == GradientCell::excluded);
            CHECK(channel.cells[side / 2] == GradientCell::sky);
            CHECK(channel.largest_gap == side / 2);
            CHECK(channel.poor_coverage);
            CHECK(channel.used == 3 * side * side / 4);
        }
    }
    for (const std::string invalid :
         {"0x1:", "2x2:00", "2x1:01a", "1x1:2", "1x1:1,", "99999999999999999999999x1:1"}) {
        set.set("excluded_cells", invalid);
        CHECK(removal().check(set).has_value());
    }
}

TEST_CASE("gradient_removal measures only allowed pixels in a half covered cell",
          "[gradient_removal]") {
    Image image(128, 128, 1);
    Image area(128, 128, 1);
    for (std::size_t y = 0; y < 128; ++y) {
        for (std::size_t x = 0; x < 128; ++x) {
            image.at(x, y) = x % 2 == 0 ? 0.1F : 0.6F;
            area.at(x, y) = x % 2 == 0 ? 0.5F : 0.49F;
        }
    }
    area.at(0, 0) = 0.0F;
    auto set = settings(1, "subtract", 16);
    set.set("result", std::string("background"));
    set.set("sampling", std::string("inside"));
    ExecutionContext context;
    context.measurement_selection = &area;
    std::shared_ptr<const starbench::GradientRemovalFindings> fit;
    context.findings = [&](const std::any& found) { fit = std::any_cast<decltype(fit)>(found); };
    removal().apply(image, set, context.part(0.0, 1.0));
    REQUIRE(fit);
    CHECK(fit->samples.front().cells[0] == starbench::GradientCell::excluded);
    CHECK(fit->samples.front().used == 255);
    CHECK(image.at(3, 5) == 0.1F);
}

TEST_CASE("gradient_removal detects a curved sky that a plane misses", "[gradient_removal]") {
    const auto image = sky(
        320, 320, 1,
        [](double x, double, std::size_t) {
            const double u = (x - 160.0) / 160.0;
            return 0.1 + 0.04 * u * u;
        },
        nothing(320 * 320), 0.001, 7);
    const auto plane = checked(image, settings(1, "subtract", 16)).findings;
    const auto curve = checked(image, settings(2, "subtract", 16)).findings;
    REQUIRE(plane);
    REQUIRE(curve);
    CHECK(plane->samples.front().large_residual);
    CHECK_FALSE(curve->samples.front().large_residual);
    CHECK(plane->samples.front().median_absolute_residual >
          10.0 * curve->samples.front().median_absolute_residual);
}

TEST_CASE("gradient_removal protects a faint extended nebula on a sloping star field",
          "[gradient_removal]") {
    constexpr std::size_t size = 512;
    const auto background = [](double x, double y, std::size_t) {
        return 0.1 + (0.06 * x + 0.02 * y) / size;
    };
    const auto field = objects(size, size, 47, 0.012, 0.12);
    const auto original = sky(size, size, 1, background, field, 0.001, 8);
    Image area(size, size, 1);
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const double dx = (static_cast<double>(x) - 256.0) / 190.0;
            const double dy = (static_cast<double>(y) - 256.0) / 115.0;
            area.at(x, y) = dx * dx + dy * dy < 1.0 ? 1.0F : 0.0F;
        }
    }
    for (const std::string model : {"polynomial", "flexible"}) {
        CAPTURE(model);
        auto set = settings(1, "subtract", 32, 2.5, false);
        set.set("model", model);
        set.set("sampling", std::string("outside"));
        starbench::Document doc(original);
        doc.set_selection(area);
        doc.apply(removal(), set);
        const auto corrected = doc.render();
        // Compare with the known sky, retaining the very same stars and noise in both images.
        double sky_error = 0;
        double nebula_error = 0;
        std::size_t count = 0;
        for (std::size_t y = 0; y < size; ++y) {
            for (std::size_t x = 0; x < size; ++x) {
                const double removed = original.at(x, y) - corrected->at(x, y);
                const double error = std::abs(removed - background(middle(x), middle(y), 0));
                if (x >= 230 && x < 282 && y >= 240 && y < 272) {
                    nebula_error += error;
                    ++count;
                }
                sky_error += error;
            }
        }
        CHECK(nebula_error / static_cast<double>(count) < 0.1 * field.galaxy_peak);
        CHECK(sky_error / (size * size) < 0.0005);
    }
}

TEST_CASE("gradient_removal keeps its sampling settings in projects and workflows",
          "[gradient_removal][document]") {
    const auto path = starbench::test::fresh_directory("gradient_grid") / "grid.xisf";
    const auto field = sky(
        192, 192, 1, [](double x, double, std::size_t) { return 0.1 + 0.0002 * x; },
        nothing(192 * 192), 0.001, 6);
    auto set = settings(1);
    set.set("sampling", std::string("outside"));
    set.set("excluded_cells", std::string("2x2:1000"));
    Image area(192, 192, 1);
    std::fill_n(area.samples().begin(), 192 * 32, 1.0F);
    starbench::Document doc(field);
    doc.set_selection(area);
    (void)doc.apply_keeping_model(removal(), set, starbench::ModelKept::layer);
    const auto sequence = doc.process_sequence();
    starbench::Document replay(field);
    CHECK_THROWS_WITH(replay.replay(sequence), ContainsSubstring("selection"));
    replay.set_selection(area);
    replay.replay(sequence);
    CHECK(same_samples(*doc.render(), *replay.render()));
    starbench::save_project(doc, doc.flattened_image(), path);
    const auto saved = starbench::read_project(path);
    REQUIRE(saved.document);
    REQUIRE(saved.document->selection());
    CHECK(same_samples(*saved.document->selection()->image(), area));
    REQUIRE_FALSE(saved.document->archive().steps.empty());
    const auto& step = saved.document->archive().steps.back();
    REQUIRE(step.process);
    CHECK(step.process->parameter_set(removal()) == set);
}
