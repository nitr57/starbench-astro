// SPDX-License-Identifier: GPL-3.0-or-later

// The GPU implementations that repeat the CPU's double-precision operations exactly
// (colour_balance, neutral_background and invert through processes/channel_scale.comp, curves
// through curves.comp, saturation, colour_ranges, green_cast_removal and masked_stretch through
// their own kernels, gaussian_blur and the plain unsharp_mask through gaussian_smoothing.comp,
// unsharp_mask with deringing, star protection or Brightness only through unsharp_mask.comp),
// against the CPU reference. Their declared tolerance is 0: every sample of the GPU result must
// have the CPU's bits (any NaN for NaN). The tests try to break this with samples of every size and
// kind (random bits, the special values, subnormal numbers, the largest floats, results that
// overflow, samples next to the control points of curves and at the ends of 0..1), extreme
// parameters, images smaller than the reach of the Gaussian, channels with and without NaN and
// infinities, and every tiling down to tiles with one-pixel cores, where the borders of the image
// are mirrored and the edges of the tiles must not be. They run on every usable device with
// validation (see test_support.h).
//
// convolution computes through convolution.comp, and its separable Gaussian through
// gaussian_smoothing.comp, where the CPU sums directly, and the tests check that it leaves the
// rest to the CPU.

#include "multiscale_reference.h"
#include "test_support.h"

#include "gpu/tiled_kernel.h"
#include "multiscale/convolution_2d.h"
#include "multiscale/neighbour_noise.h"
#include "processes/convolution_gpu.h"
#include "processes/gaussian_smoothing.h"
#include "processes/masked_stretch.h"
#include "processes/unsharp_mask_gpu.h"
#include "processes/wavelet_fast.h"
#include "tiling/tile_plan.h"

#include <starbench/convolution_kernel.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/mask_brush.h>
#include <starbench/process.h>

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <ios>
#include <iterator>
#include <limits>
#include <memory>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::GpuError;
using starbench::Image;
using starbench::ParameterSet;
using starbench::PointList;
using starbench::Process;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;

namespace {

const Process& process(std::string_view identifier) {
    const Process* found = starbench::find_process(identifier);
    REQUIRE(found != nullptr);
    REQUIRE(found->declaration().gpu.has_value());
    CHECK(found->declaration().gpu->tolerance == 0.0);
    return *found;
}

ExecutionContext on_device(GpuDevice& device, std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    return context;
}

/// Samples whose bits differ between the results; NaN matches any NaN. Reports the first few.
std::size_t differences(const Image& cpu, const Image& gpu) {
    REQUIRE(cpu.width() == gpu.width());
    REQUIRE(cpu.height() == gpu.height());
    REQUIRE(cpu.channels() == gpu.channels());
    CHECK(cpu.metadata() == gpu.metadata());
    std::size_t count = 0;
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = gpu.samples()[i];
        const bool same = std::isnan(a)
                              ? std::isnan(b)
                              : std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
        if (!same) {
            if (count < 5) {
                UNSCOPED_INFO("sample " << i << " (channel " << i / cpu.plane_size() << ", x "
                                        << i % cpu.plane_size() % cpu.width() << ", y "
                                        << i % cpu.plane_size() / cpu.width() << "): CPU " << a
                                        << " (bits " << std::hex << std::bit_cast<std::uint32_t>(a)
                                        << "), GPU " << b << " (bits "
                                        << std::bit_cast<std::uint32_t>(b) << ")" << std::dec);
            }
            ++count;
        }
    }
    return count;
}

/// Applies the process on the CPU and on the device with the given tile limit and checks that
/// the results agree bit for bit (or that both refuse the image with the same message).
void check_exact(const Process& process, const Image& input, const ParameterSet& parameters,
                 GpuDevice& device, std::size_t max_tile_pixels = 0) {
    Image cpu = input;
    std::string cpu_error;
    try {
        process.apply(cpu, parameters);
    } catch (const starbench::ProcessError& error) {
        cpu_error = error.what();
    }
    Image gpu = input;
    std::string gpu_error;
    try {
        process.apply(gpu, parameters, on_device(device, max_tile_pixels));
    } catch (const GpuError&) {
        throw;
    } catch (const starbench::ProcessError& error) {
        gpu_error = error.what();
    }
    CHECK(cpu_error == gpu_error);
    if (cpu_error.empty() && gpu_error.empty()) {
        CHECK(differences(cpu, gpu) == 0);
    }
}

/// Bits that are kept as they are: the special values of the tests and floats of every size.
constexpr std::uint32_t special_bits[] = {
    0x7FC00000U, 0xFFC00001U, 0x7F800001U, 0x7F800000U, 0xFF800000U, 0x00000000U, 0x80000000U,
    0x00000001U, 0x007FFFFFU, 0x80000001U, 0x00800000U, 0x7F7FFFFFU, 0xFF7FFFFFU, 0x7F000000U,
    0x3F800000U, 0x3F7FFFFFU, 0x3F800001U, 0xBF800000U, 0x3F000000U, 0x33800000U, 0x0DA24260U};

/// An image of the given size whose samples mix random bits (every float, NaN and infinities
/// included), random values in 0..1, values a little outside it, and the special bits above.
Image adversarial_image(std::size_t width, std::size_t height, std::size_t channels,
                        unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Image image(width, height, channels);
    for (float& sample : image.samples()) {
        switch (generator() % 8) {
        case 0:
            sample = std::bit_cast<float>(static_cast<std::uint32_t>(generator()));
            break;
        case 1:
            sample = std::bit_cast<float>(special_bits[generator() % std::size(special_bits)]);
            break;
        case 2:
            sample = unit(generator) * 4.0F - 2.0F;
            break;
        default:
            sample = unit(generator);
            break;
        }
    }
    image.metadata().keywords = {{"OBJECT", std::string("adversarial"), ""}};
    return image;
}

/// A smooth image with noise in 0..1, without special values.
Image smooth_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    std::mt19937 generator(seed);
    std::normal_distribution<float> noise(0.0F, 0.01F);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double u = static_cast<double>(x) / static_cast<double>(width);
                const double v = static_cast<double>(y) / static_cast<double>(height);
                image.at(x, y, c) =
                    static_cast<float>(0.1 + 0.05 * static_cast<double>(c) + 0.3 * u * v +
                                       0.2 * std::sin(7.0 * u + static_cast<double>(c))) +
                    noise(generator);
            }
        }
    }
    return image;
}

/// The tile limits of a test of the tiling for a kernel with the given margin: one tile, strips,
/// grids, and the smallest tiles, whose cores have one pixel.
std::vector<std::size_t> tile_limits(std::size_t width, std::size_t height, std::size_t margin) {
    const auto smallest =
        static_cast<std::size_t>(starbench::detail::smallest_tile_limit(width, height, margin));
    std::vector<std::size_t> limits{0,
                                    width * std::min(height, 2 * margin + 3),
                                    (2 * margin + 4) * (2 * margin + 5),
                                    (2 * margin + 2) * (2 * margin + 9),
                                    smallest + 1,
                                    smallest};
    return limits;
}

} // namespace

// --- colour_balance and neutral_background ----------------------------------------------------

TEST_CASE("the GPU colour balance gives the CPU's bits for every sample and factor",
          "[colour_balance][gpu]") {
    const Process& balance = process("colour_balance");
    on_each_float64_way([&](GpuDevice& device) {
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            CAPTURE(channels);
            const Image image =
                adversarial_image(61, 37, channels, 3 + static_cast<unsigned>(channels));
            for (const auto& [red, green, blue] :
                 {std::tuple{0.01, 100.0, 1.0}, std::tuple{100.0, 0.01, 0.3337},
                  std::tuple{1.0, 1.0, 1.0}, std::tuple{0.7, 1.3, 2.9},
                  std::tuple{99.9, 1.0, 0.0101}}) {
                for (const bool keep : {false, true}) {
                    ParameterSet parameters = balance.default_parameters();
                    parameters.set("red", red);
                    parameters.set("green", green);
                    parameters.set("blue", blue);
                    parameters.set("keep_brightness", keep);
                    CAPTURE(red, green, blue, keep);
                    check_exact(balance, image, parameters, device);
                }
            }
        }
    });
}

TEST_CASE("the GPU neutral background gives the CPU's bits for every sample and setting",
          "[neutral_background][gpu]") {
    const Process& neutral = process("neutral_background");
    on_each_float64_way([&](GpuDevice& device) {
        // A sky with a colour cast, noise, special values and huge values; and adversarial bits.
        Image sky = smooth_image(83, 59, 3, 21);
        starbench::test::add_special_values(sky, 4);
        const std::vector<Image> images{sky, adversarial_image(71, 43, 3, 22)};
        for (const Image& image : images) {
            for (const char* correction : {"shift", "scale"}) {
                for (const char* target : {"average", "darkest"}) {
                    for (const double ceiling : {1.0, 0.2}) {
                        ParameterSet parameters = neutral.default_parameters();
                        parameters.set("correction", std::string(correction));
                        parameters.set("target", std::string(target));
                        parameters.set("ceiling", ceiling);
                        parameters.set("tolerance", 1.5);
                        CAPTURE(correction, target, ceiling);
                        check_exact(neutral, image, parameters, device);
                        // Tiles of a few pixels, most of them cut by the image's border.
                        check_exact(neutral, image, parameters, device, 29);
                    }
                }
            }
        }
    });
}

// --- invert -----------------------------------------------------------------------------------

TEST_CASE("the GPU invert gives the CPU's bits for every sample", "[invert][gpu]") {
    const Process& invert = process("invert");
    on_each_float64_way([&](GpuDevice& device) {
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            CAPTURE(channels);
            const Image image =
                adversarial_image(67, 41, channels, 40 + static_cast<unsigned>(channels));
            check_exact(invert, image, invert.default_parameters(), device);
            // Tiles of a few pixels, most of them cut by the image's border.
            check_exact(invert, image, invert.default_parameters(), device, 29);
        }
        // Every special value, with its sign turned where 1 - v turns it, in one row.
        Image specials(std::size(special_bits), 1, 1);
        for (std::size_t i = 0; i < std::size(special_bits); ++i) {
            specials.at(i, 0, 0) = std::bit_cast<float>(special_bits[i]);
        }
        check_exact(invert, specials, invert.default_parameters(), device);
    });
}

// --- curves -----------------------------------------------------------------------------------

namespace {

/// Curves of every shape: straight, S, peaks and valleys, level pieces, points almost on top of
/// each other (huge coefficients), curves that start late and end early, and 16 random points.
std::vector<PointList> test_curves() {
    std::vector<PointList> curves{
        {{0.0, 0.0}, {1.0, 1.0}},
        {{0.0, 0.2}, {1.0, 0.7}},
        {{0.0, 0.0}, {0.25, 0.18}, {0.75, 0.82}, {1.0, 1.0}},
        {{0.05, 0.0}, {0.4, 0.5}, {0.95, 1.0}},
        {{0.0, 1.0}, {0.3, 0.0}, {0.6, 1.0}, {1.0, 0.0}},
        {{0.1, 0.5}, {0.2, 0.5}, {0.3, 0.9}, {0.9, 0.9}},
        {{0.0, 0.0}, {0.5, 0.0}, {0.5 + 1e-12, 1.0}, {1.0, 1.0}},
        {{0.3, 0.1}, {0.3 + 1e-15, 0.9}, {0.3 + 2e-15, 0.2}},
        {{0.0, 0.0}, {1e-300, 1.0}, {1.0, 1.0}},
        // Akima's curve swings above 1 after the peak and below 0 before the step, and is cut.
        {{0.0, 0.0}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}},
        {{0.0, 0.0}, {0.25, 0.0}, {0.5, 0.5}, {0.75, 0.75}, {1.0, 1.0}},
    };
    std::mt19937 generator(5);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<double> xs(16);
    for (double& x : xs) {
        x = unit(generator);
    }
    std::sort(xs.begin(), xs.end());
    std::vector<starbench::Point> random_points;
    for (const double x : xs) {
        random_points.push_back({x, unit(generator)});
    }
    curves.emplace_back(std::move(random_points));
    return curves;
}

/// Samples next to every control point (the nearest floats and a few on either side), at and
/// around 0 and 1, and the adversarial mixture, in one row.
Image curve_samples(const PointList& points, std::size_t channels, unsigned seed) {
    std::vector<float> samples;
    const auto add_around = [&samples](double value) {
        auto centre = static_cast<float>(value);
        float below = centre;
        float above = centre;
        samples.push_back(centre);
        for (int i = 0; i < 6; ++i) {
            below = std::nextafter(below, -std::numeric_limits<float>::infinity());
            above = std::nextafter(above, std::numeric_limits<float>::infinity());
            samples.push_back(below);
            samples.push_back(above);
        }
    };
    for (const auto& point : points) {
        add_around(point.x);
        add_around(point.y);
    }
    add_around(0.0);
    add_around(1.0);
    for (int i = 0; i <= 1000; ++i) {
        samples.push_back(static_cast<float>(i) / 1000.0F);
    }
    const Image mixture = adversarial_image(1000, 1, 1, seed);
    samples.insert(samples.end(), mixture.samples().begin(), mixture.samples().end());
    Image image(samples.size(), 1, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        // Rotated per channel, so that the colour mode sees varied pixels.
        for (std::size_t i = 0; i < samples.size(); ++i) {
            image.samples()[c * samples.size() + i] = samples[(i + 37 * c) % samples.size()];
        }
    }
    return image;
}

/// Pixels for the colour mode: random channels, some below 0, some far above 1, nearly white,
/// with luminance at or below 0, and with one special channel.
Image colour_pixels(unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    constexpr std::size_t count = 4000;
    Image image(count, 1, 3);
    for (std::size_t i = 0; i < count; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            float value = unit(generator);
            switch (i % 7) {
            case 1:
                value = value * 3.0F - 1.0F;
                break;
            case 2:
                value = 0.98F + value * 0.02F;
                break;
            case 3:
                value = -value;
                break;
            case 4:
                value *= 1e30F;
                break;
            case 5:
                value = c == i % 3 ? std::bit_cast<float>(special_bits[i % std::size(special_bits)])
                                   : value;
                break;
            default:
                break;
            }
            image.samples()[c * count + i] = value;
        }
    }
    return image;
}

} // namespace

TEST_CASE("the GPU curves give the CPU's bits next to every control point and beyond 0..1",
          "[curves][gpu]") {
    const Process& curves = process("curves");
    const std::vector<PointList> shapes = test_curves();
    on_each_float64_way([&](GpuDevice& device) {
        unsigned seed = 1;
        for (const char* interpolation : {"monotone", "akima", "spline", "linear"}) {
            for (const PointList& points : shapes) {
                ParameterSet parameters = curves.default_parameters();
                parameters.set("points", points);
                parameters.set("interpolation", std::string(interpolation));
                CAPTURE(interpolation, parameters.to_text("points"));
                for (const char* mode :
                     {"each_channel", "red", "green", "blue", "luminance", "lightness", "lab_a",
                      "lab_b", "chroma", "relative_chroma", "hue", "saturation"}) {
                    CAPTURE(mode);
                    parameters.set("acts_on", std::string(mode));
                    for (const std::size_t channels :
                         {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
                        check_exact(curves, curve_samples(points, channels, seed++), parameters,
                                    device);
                    }
                    check_exact(curves, colour_pixels(seed++), parameters, device);
                }
            }
        }
    });
}

TEST_CASE("the GPU curves give the CPU's bits for several curves in one step", "[curves][gpu]") {
    const Process& curves = process("curves");
    const std::vector<PointList> shapes = test_curves();
    on_each_float64_way([&](GpuDevice& device) {
        unsigned seed = 101;
        for (const char* interpolation : {"monotone", "akima", "spline", "linear"}) {
            for (std::size_t i = 0; i + 2 < shapes.size(); ++i) {
                // The channels, RGB and the luminance run on the GPU, one pass per curve; a
                // curve of L*a*b* or HSV beside them sends the step to the CPU.
                ParameterSet parameters = curves.default_parameters();
                parameters.set("interpolation", std::string(interpolation));
                parameters.set("points", shapes[i]);
                parameters.set("points_green", shapes[i + 1]);
                parameters.set("points_luminance", shapes[i + 2]);
                CAPTURE(interpolation, i);
                for (const std::size_t channels :
                     {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
                    check_exact(curves, curve_samples(shapes[i], channels, seed++), parameters,
                                device);
                }
                check_exact(curves, colour_pixels(seed++), parameters, device);
                parameters.set("points_relative_chroma", shapes[i + 1]);
                check_exact(curves, colour_pixels(seed++), parameters, device);
            }
        }
    });
}

namespace {

constexpr const char* range_sources[] = {"luminance", "lightness", "red",     "green",
                                         "blue",      "maximum",   "minimum", "saturation"};

} // namespace

TEST_CASE("the GPU curves give the CPU's bits for every set of curves in one step",
          "[curves][gpu]") {
    const Process& curves = process("curves");
    const std::vector<PointList> shapes = test_curves();
    const char* const lists[] = {"points", "points_red", "points_green", "points_blue",
                                 "points_luminance"};
    on_each_float64_way([&](GpuDevice& device) {
        unsigned seed = 501;
        for (unsigned set = 0; set < 32; ++set) {
            ParameterSet parameters = curves.default_parameters();
            for (std::size_t i = 0; i < 5; ++i) {
                if ((set >> i & 1U) != 0) {
                    // Not the first shape, the straight line, which is no stage.
                    parameters.set(lists[i], shapes[1 + (set + i) % (shapes.size() - 1)]);
                }
            }
            for (const bool limited : {false, true}) {
                if (limited) {
                    parameters.set("range_lower", 0.2);
                    parameters.set("range_upper", 0.7);
                    parameters.set("range_source", std::string(range_sources[set % 8]));
                    parameters.set("range_invert", set % 3 == 0);
                }
                CAPTURE(set, limited);
                for (const std::size_t channels :
                     {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
                    const Image image = adversarial_image(53, 41, channels, seed++);
                    check_exact(curves, image, parameters, device);
                    check_exact(curves, image, parameters, device, 211);
                }
                check_exact(curves, colour_pixels(seed++), parameters, device);
            }
            // A blurred range, and one with a painted stroke, which are mixed on the CPU.
            const Image image = adversarial_image(53, 41, 3, seed++);
            ParameterSet painted = parameters;
            painted.set(starbench::mask_strokes_key, std::string("+ 3 1 1 1 2 4 5"));
            check_exact(curves, image, painted, device);
            parameters.set("range_blur", 1.5);
            check_exact(curves, image, parameters, device);
        }
    });
}

TEST_CASE("the GPU curves do not depend on the tiling", "[curves][gpu]") {
    const Process& curves = process("curves");
    on_each_float64_way([&](GpuDevice& device) {
        const Image image = adversarial_image(53, 41, 3, 77);
        for (const char* mode :
             {"each_channel", "luminance", "lightness", "chroma", "blue", "lab_b", "hue"}) {
            ParameterSet parameters = curves.default_parameters();
            parameters.set("points", PointList{{0.0, 0.1}, {0.3, 0.6}, {1.0, 0.9}});
            parameters.set("acts_on", std::string(mode));
            parameters.set("interpolation", std::string(mode[0] == 'b' ? "linear" : "spline"));
            for (const std::size_t limit :
                 {std::size_t{0}, std::size_t{53 * 3}, std::size_t{7}, std::size_t{1}}) {
                CAPTURE(mode, limit);
                check_exact(curves, image, parameters, device, limit);
            }
        }
    });
}

namespace {

/// Ranges of tones for the tests of the curves: hard and soft edges, at the ends, inverted, and
/// limits on samples next to which the values of the tests lie.
struct TestRange {
    double lower;
    double upper;
    double softness;
    bool invert;
};
constexpr TestRange test_ranges[] = {
    {0.25, 0.75, 0.1, false}, {0.3, 0.3, 0.0, false}, {0.0, 0.4, 0.25, true},
    {0.6, 1.0, 0.5, false},   {0.0, 1.0, 0.1, true},  {0.1, 0.2, 0.0, true},
};

void set_range(ParameterSet& parameters, const TestRange& range, const char* source) {
    parameters.set("range_lower", range.lower);
    parameters.set("range_upper", range.upper);
    parameters.set("range_softness", range.softness);
    parameters.set("range_invert", range.invert);
    parameters.set("range_source", std::string(source));
}

} // namespace

TEST_CASE("the GPU curves limited to a range give the CPU's bits", "[curves][gpu]") {
    const Process& curves = process("curves");
    const PointList points{{0.0, 0.1}, {0.3, 0.6}, {1.0, 0.9}};
    on_each_float64_way([&](GpuDevice& device) {
        unsigned seed = 301;
        for (const TestRange& range : test_ranges) {
            for (const char* source : range_sources) {
                for (const char* mode : {"each_channel", "red", "luminance", "lightness", "hue"}) {
                    // One curve, mixed in the kernel (or after it, by lightness);
                    // the curves of L*a*b* and HSV run on the CPU.
                    ParameterSet parameters = curves.default_parameters();
                    parameters.set("points", points);
                    parameters.set("acts_on", std::string(mode));
                    set_range(parameters, range, source);
                    CAPTURE(range.lower, range.upper, range.softness, range.invert, source, mode);
                    for (const std::size_t channels :
                         {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
                        check_exact(curves, curve_samples(points, channels, seed++), parameters,
                                    device);
                    }
                    check_exact(curves, colour_pixels(seed++), parameters, device);
                }
                // Several curves, in several passes, mixed with the input after the last.
                ParameterSet several = curves.default_parameters();
                several.set("points", points);
                several.set("points_green", PointList{{0.0, 0.0}, {0.5, 0.7}, {1.0, 1.0}});
                several.set("points_luminance", PointList{{0.0, 0.05}, {1.0, 0.95}});
                set_range(several, range, source);
                check_exact(curves, colour_pixels(seed++), several, device);
                check_exact(curves, adversarial_image(41, 9, 3, seed++), several, device, 41 * 3);
            }
        }
    });
}

TEST_CASE("the GPU curves limited to a range do not depend on the tiling", "[curves][gpu]") {
    const Process& curves = process("curves");
    on_each_float64_way([&](GpuDevice& device) {
        const Image image = adversarial_image(53, 41, 3, 78);
        for (const char* source : {"luminance", "lightness", "saturation"}) {
            ParameterSet parameters = curves.default_parameters();
            parameters.set("points", PointList{{0.0, 0.1}, {0.3, 0.6}, {1.0, 0.9}});
            set_range(parameters, test_ranges[0], source);
            for (const std::size_t limit :
                 {std::size_t{0}, std::size_t{53 * 3}, std::size_t{7}, std::size_t{1}}) {
                CAPTURE(source, limit);
                check_exact(curves, image, parameters, device, limit);
            }
        }
    });
}

// --- saturation and green_cast_removal -------------------------------------------------------

namespace {

/// Settings of saturation that reach every branch of saturation.comp: amounts that lower, keep and
/// raise the colour, every hue or a range (wrapped around 0, without falloff, and with a falloff
/// that reaches the opposite hue), the brightness ramps with and without fades, and the range
/// limit on and off.
/// The parameters of a set as text, for messages.
std::string settings_text(const ParameterSet& set) {
    std::string text;
    for (const auto& parameter : set.declaration().parameters) {
        text += parameter.identifier + "=" + set.to_text(parameter.identifier) + " ";
    }
    return text;
}

std::vector<ParameterSet> saturation_settings(const Process& saturation) {
    using Values = std::vector<std::pair<const char*, const char*>>;
    const std::vector<Values> variants{
        {},
        {{"amount", "0"}},
        {{"amount", "1"}},
        {{"amount", "4"}, {"shadow_limit", "0"}, {"shadow_fade", "0"}},
        {{"amount", "0.35"}, {"protect_highlights", "false"}, {"keep_in_range", "false"}},
        {{"amount", "2.5"},
         {"hue_centre", "350"},
         {"hue_width", "40"},
         {"hue_falloff", "20"},
         {"shadow_limit", "0"}},
        {{"amount", "3"}, {"hue_centre", "120"}, {"hue_width", "0"}, {"hue_falloff", "0"}},
        {{"amount", "1.7"},
         {"hue_centre", "233"},
         {"hue_width", "300"},
         {"hue_falloff", "180"},
         {"keep_in_range", "false"}},
        {{"amount", "2"},
         {"shadow_limit", "0.1"},
         {"shadow_fade", "0"},
         {"highlight_limit", "0.6"},
         {"highlight_fade", "0"}},
        {{"amount", "4"},
         {"keep_in_range", "false"},
         {"shadow_limit", "0"},
         {"protect_highlights", "false"}},
    };
    std::vector<ParameterSet> sets;
    for (const Values& values : variants) {
        ParameterSet set = saturation.default_parameters();
        for (const auto& [name, value] : values) {
            set.set_from_text(name, value);
        }
        sets.push_back(set);
    }
    return sets;
}

} // namespace

TEST_CASE("the GPU saturation gives the CPU's bits for every sample and setting",
          "[saturation][gpu]") {
    const Process& saturation = process("saturation");
    const std::vector<ParameterSet> sets = saturation_settings(saturation);
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<Image> images;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            images.push_back(
                adversarial_image(61, 37, channels, 40 + static_cast<unsigned>(channels)));
        }
        images.push_back(colour_pixels(45));
        Image sky = smooth_image(83, 59, 3, 46);
        starbench::test::add_special_values(sky, 5);
        images.push_back(sky);
        for (const ParameterSet& parameters : sets) {
            CAPTURE(settings_text(parameters));
            for (const Image& image : images) {
                CAPTURE(image.channels(), image.width());
                check_exact(saturation, image, parameters, device);
            }
        }
    });
}

TEST_CASE("the GPU green cast removal gives the CPU's bits for every sample and setting",
          "[green_cast_removal][gpu]") {
    const Process& removal = process("green_cast_removal");
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<Image> images;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            images.push_back(
                adversarial_image(61, 37, channels, 50 + static_cast<unsigned>(channels)));
        }
        images.push_back(colour_pixels(55));
        // Every colour, protection method and way of keeping the lightness ("off" is the former
        // option that turns Preserve lightness off).
        for (const char* colour : {"green", "red", "blue"}) {
            for (const char* reference : {"average", "maximum", "additive_mask", "maximum_mask"}) {
                for (const char* keep : {"off", "shift", "scale", "lightness"}) {
                    for (const char* amount : {"0", "0.37", "1"}) {
                        ParameterSet parameters = removal.default_parameters();
                        parameters.set_from_text("colour", colour);
                        parameters.set_from_text("reference", reference);
                        parameters.set_from_text("keep_luminance", keep);
                        parameters.set_from_text("amount", amount);
                        CAPTURE(colour, reference, keep, amount);
                        for (const Image& image : images) {
                            CAPTURE(image.channels(), image.width());
                            check_exact(removal, image, parameters, device);
                        }
                    }
                }
            }
        }
    });
}

TEST_CASE("SCNR traces GPU memory through compilation, tiling and release",
          "[green_cast_removal][gpu]") {
    const Process& removal = process("green_cast_removal");
    const auto index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages validation;
    {
        std::vector<std::string> lines;
        auto options = validation.options();
        options.memory_trace = [&](const std::string& line) { lines.push_back(line); };
        GpuDevice device = starbench::open_gpu_device(index, options);
        const auto contains = [&](std::string_view text) {
            return std::any_of(lines.begin(), lines.end(), [&](const std::string& line) {
                return line.find(text) != std::string::npos;
            });
        };
        const Image image = adversarial_image(11, 7, 3, 812);
        const auto parameters = removal.default_parameters();
        check_exact(removal, image, parameters, device, 1);
        REQUIRE_FALSE(lines.empty());
        CHECK(lines.front().starts_with("SCNR #"));
        CHECK(contains("start image=11x7x3"));
        CHECK(contains("tiles=77"));
        CHECK(contains("shader FP64="));
        CHECK(contains("compile GLSL"));
        CHECK(contains("pass=1/3"));
        CHECK(contains("pass=2/3"));
        CHECK(contains("pass=3/3"));
        CHECK(device.compiled_kernel_count() == 3);
        CHECK(std::count_if(lines.begin(), lines.end(), [](const auto& line) {
                  return line.find("create Vulkan pipeline") != std::string::npos;
              }) == 3);
        CHECK(contains("upload buffers="));
        CHECK_FALSE(contains("upload buffers=0 bytes"));
        CHECK(contains("completed tile=77"));
        CHECK((contains("heapUsage=") || contains("VK_EXT_memory_budget=n/a")));
        CHECK(lines.back().find("finished buffers=0 bytes reserved=0 bytes") != std::string::npos);
        CHECK(lines.size() < 27);

        // The pipeline stays cached. The memory refusal gives the run to the CPU, and even
        // that leaves the last checkpoint after all buffers and the reservation have gone.
        lines.clear();
        starbench::detail::fail_gpu_buffer_allocations(device, true);
        check_exact(removal, image, parameters, device);
        REQUIRE_FALSE(lines.empty());
        CHECK_FALSE(contains("create Vulkan pipeline"));
        CHECK(contains("allocate buffers"));
        CHECK_FALSE(contains("dispatch"));
        CHECK(contains("interrupted buffers=0 bytes reserved=0 bytes"));
    }
    validation.check_none();
}

TEST_CASE("SCNR keeps all CPU bits across the three lightness passes and reused tiles",
          "[green_cast_removal][gpu]") {
    const Process& removal = process("green_cast_removal");
    on_each_float64_way([&](GpuDevice& device) {
        // Alternate changed and untouched pixels at the same scratch address. Include both
        // branches of Lab f, signed zero, a NaN payload and a channel outside RGB.
        Image input(47, 13, 4);
        const auto n = input.plane_size();
        auto values = input.samples();
        for (std::size_t i = 0; i < n; ++i) {
            values[i] = i % 2 == 0 ? 0.001F : -0.0F;
            values[n + i] = i % 2 == 0 ? (i % 4 == 0 ? 0.007F : 0.91F) : -0.0F;
            values[2 * n + i] = i % 6 == 1 ? std::bit_cast<float>(0x7FC12345U) : 0.002F;
            values[3 * n + i] = std::bit_cast<float>(0x80000000U + static_cast<unsigned>(i));
        }
        auto settings = removal.default_parameters();
        settings.set("amount", 0.731);
        Image cpu = input;
        removal.apply(cpu, settings);
        for (std::size_t limit : {1U, 37U, 0U}) {
            CAPTURE(limit);
            Image gpu = input;
            auto context = on_device(device, limit);
            starbench::GpuUse use;
            context.gpu.use = &use;
            removal.apply(gpu, settings, context);
            REQUIRE(use.device.load());
            REQUIRE_FALSE(use.processor.load());
            const auto result = gpu.samples();
            CHECK(std::equal(
                result.begin(), result.end(), cpu.samples().begin(), [](float a, float b) {
                    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
                }));
        }
    });
}

TEST_CASE("the GPU saturation and green cast removal do not depend on the tiling",
          "[saturation][green_cast_removal][gpu]") {
    const Process& saturation = process("saturation");
    const Process& removal = process("green_cast_removal");
    on_each_float64_way([&](GpuDevice& device) {
        const Image image = adversarial_image(53, 41, 3, 78);
        ParameterSet saturate = saturation.default_parameters();
        saturate.set("hue_width", 120.0);
        saturate.set("shadow_limit", 0.05);
        ParameterSet remove = removal.default_parameters();
        remove.set_from_text("keep_luminance", "scale");
        for (const std::size_t limit :
             {std::size_t{0}, std::size_t{53 * 3}, std::size_t{7}, std::size_t{1}}) {
            CAPTURE(limit);
            check_exact(saturation, image, saturate, device, limit);
            check_exact(removal, image, remove, device, limit);
        }
    });
}

// --- colour_ranges -----------------------------------------------------------------------------

namespace {

/// Settings of colour_ranges that reach every branch of colour_ranges.comp: changes of single
/// ranges and of neighbours, turns of every size (beyond 90 and 180 degrees, also summed with the
/// free range's), wider and narrower ranges, sharp borders, the free range across 0 and as a
/// single hue, the protections on and off, the range limit on and off, and the weight of fixed
/// ranges and of the free one.
std::vector<ParameterSet> colour_ranges_settings(const Process& ranges) {
    using Values = std::vector<std::pair<const char*, const char*>>;
    const std::vector<Values> variants{
        {},
        {{"red_saturation", "80"}, {"shadow_limit", "0"}, {"colour_limit", "0"}},
        {{"orange_hue_shift", "25"},
         {"yellow_hue_shift", "-40"},
         {"green_saturation", "-60"},
         {"cyan_lightness", "45"},
         {"blue_hue_shift", "120"},
         {"purple_saturation", "300"},
         {"magenta_lightness", "-70"},
         {"shadow_limit", "0.05"},
         {"keep_in_range", "false"}},
        {{"red_hue_shift", "-180"},
         {"magenta_hue_shift", "180"},
         {"free_hue_shift", "170"},
         {"free_start", "300"},
         {"free_end", "20"},
         {"shadow_limit", "0"},
         {"shadow_fade", "0"},
         {"colour_limit", "0"},
         {"colour_fade", "0"},
         {"protect_highlights", "false"}},
        {{"green_width", "150"},
         {"green_softness", "0"},
         {"yellow_softness", "0"},
         {"blue_width", "0"},
         {"blue_hue_shift", "60"},
         {"green_saturation", "100"},
         {"cyan_saturation", "-100"},
         {"highlight_limit", "0.7"},
         {"highlight_fade", "0"}},
        {{"free_saturation", "150"},
         {"free_lightness", "-30"},
         {"free_start", "200"},
         {"free_end", "200"},
         {"free_softness", "0"},
         {"colour_limit", "0.3"},
         {"colour_fade", "0"}},
        {{"free_saturation", "-50"}, {"free_start", "0"}, {"free_end", "360"}},
        // Widths that push the border of red and orange onto red's centre, where it is held 1
        // degree off; a colour limit without a fade.
        {{"orange_width", "90"},
         {"orange_hue_shift", "40"},
         {"red_width", "0"},
         {"red_saturation", "50"},
         {"colour_limit", "0.125"},
         {"colour_fade", "0"}},
        {{"result", "weight"}, {"shown_range", "cyan"}},
        {{"result", "weight"}, {"shown_range", "red"}, {"red_softness", "0"}},
        {{"result", "weight"},
         {"shown_range", "free"},
         {"free_start", "350"},
         {"free_end", "40"},
         {"shadow_limit", "0"}},
    };
    std::vector<ParameterSet> sets;
    for (const Values& values : variants) {
        ParameterSet set = ranges.default_parameters();
        for (const auto& [name, value] : values) {
            set.set_from_text(name, value);
        }
        sets.push_back(set);
    }
    return sets;
}

} // namespace

TEST_CASE("the GPU colour ranges give the CPU's bits for every sample and setting",
          "[colour_ranges][gpu]") {
    const Process& ranges = process("colour_ranges");
    const std::vector<ParameterSet> sets = colour_ranges_settings(ranges);
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<Image> images;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            images.push_back(
                adversarial_image(61, 37, channels, 90 + static_cast<unsigned>(channels)));
        }
        images.push_back(colour_pixels(95));
        Image sky = smooth_image(83, 59, 3, 96);
        starbench::test::add_special_values(sky, 6);
        images.push_back(sky);
        for (const ParameterSet& parameters : sets) {
            CAPTURE(settings_text(parameters));
            for (const Image& image : images) {
                CAPTURE(image.channels(), image.width());
                check_exact(ranges, image, parameters, device);
            }
        }
        // The tiling, down to tiles of one pixel.
        const Image image = adversarial_image(53, 41, 3, 97);
        for (const std::size_t limit :
             {std::size_t{0}, std::size_t{53 * 3}, std::size_t{7}, std::size_t{1}}) {
            CAPTURE(limit);
            check_exact(ranges, image, sets[2], device, limit);
        }
    });
}

// --- gaussian_blur and unsharp_mask -----------------------------------------------------------

namespace {

/// The reach of the truncated Gaussian of the given radius: ceil(4 radius).
std::size_t reach(double radius) { return static_cast<std::size_t>(std::ceil(4.0 * radius)); }

/// Images for the smoothing: sizes from a single pixel up, many smaller than the reach (the
/// mirror rule then reflects several times), with channels that have special values and
/// channels that have none, and a channel that has no finite sample at all.
std::vector<Image> smoothing_images() {
    std::vector<Image> images;
    images.push_back(smooth_image(1, 1, 1, 1));
    images.push_back(smooth_image(1, 9, 1, 2));
    images.push_back(smooth_image(9, 1, 3, 3));
    images.push_back(smooth_image(3, 2, 3, 4));
    images.push_back(smooth_image(47, 29, 1, 5));
    Image mixed = smooth_image(38, 27, 3, 6);
    // Channel 1 gets special values, channels 0 and 2 keep only finite samples.
    for (std::size_t i = 0; i < mixed.plane_size(); i += 13) {
        mixed.plane(1)[i] = std::bit_cast<float>(special_bits[i % std::size(special_bits)]);
    }
    // Huge finite values in channel 2: sums that overflow to infinity.
    mixed.plane(2)[5] = std::numeric_limits<float>::max();
    mixed.plane(2)[6] = std::numeric_limits<float>::max();
    mixed.plane(2)[200] = -std::numeric_limits<float>::max();
    images.push_back(mixed);
    Image holes = smooth_image(31, 17, 2, 7);
    // Channel 0 without any finite sample, channel 1 mostly without.
    for (float& sample : holes.plane(0)) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    for (std::size_t i = 0; i < holes.plane_size(); ++i) {
        if (i % 5 != 0) {
            holes.plane(1)[i] = std::numeric_limits<float>::infinity();
        }
    }
    images.push_back(holes);
    images.push_back(adversarial_image(29, 23, 3, 8));
    return images;
}

} // namespace

TEST_CASE("the GPU Gaussian blur gives the CPU's bits at the borders, around special values and "
          "for every tiling",
          "[gaussian_blur][gpu]") {
    const Process& blur = process("gaussian_blur");
    const std::vector<Image> images = smoothing_images();
    on_each_float64_way([&](GpuDevice& device) {
        for (const double radius : {0.3, 1.0, 2.6, 7.3}) {
            ParameterSet parameters = blur.default_parameters();
            parameters.set("radius", radius);
            for (const Image& image : images) {
                CAPTURE(radius, image.width(), image.height(), image.channels());
                for (const std::size_t limit :
                     tile_limits(image.width(), image.height(), reach(radius))) {
                    CAPTURE(limit);
                    check_exact(blur, image, parameters, device, limit);
                }
            }
        }
    });
}

TEST_CASE("the GPU unsharp mask gives the CPU's bits at the borders, around special values and "
          "for every tiling",
          "[unsharp_mask][gpu]") {
    const Process& sharpen = process("unsharp_mask");
    const std::vector<Image> images = smoothing_images();
    on_each_float64_way([&](GpuDevice& device) {
        for (const auto& [radius, amount, threshold] :
             {std::tuple{0.3, 5.0, 0.0}, std::tuple{1.5, 0.5, 0.0}, std::tuple{2.2, 0.05, 0.5},
              std::tuple{4.1, 1.7, 0.003}}) {
            ParameterSet parameters = sharpen.default_parameters();
            parameters.set("radius", radius);
            parameters.set("amount", amount);
            parameters.set("threshold", threshold);
            for (const Image& image : images) {
                CAPTURE(radius, amount, threshold, image.width(), image.height(), image.channels());
                for (const std::size_t limit :
                     tile_limits(image.width(), image.height(), reach(radius))) {
                    CAPTURE(limit);
                    check_exact(sharpen, image, parameters, device, limit);
                }
            }
        }
    });
}

namespace {

/// The settings of the unsharp mask with its rules, for the tests below.
struct UnsharpCase {
    double radius = 1.5;
    double amount = 0.5;
    double threshold = 0.0;
    double deringing = 0.0;
    double protection = 0.0;
    const char* colour = "each_channel";
};

ParameterSet unsharp_parameters(const Process& sharpen, const UnsharpCase& settings) {
    ParameterSet parameters = sharpen.default_parameters();
    parameters.set("radius", settings.radius);
    parameters.set("amount", settings.amount);
    parameters.set("threshold", settings.threshold);
    parameters.set("deringing", settings.deringing);
    parameters.set("star_protection", settings.protection);
    parameters.set_from_text("colour", settings.colour);
    return parameters;
}

/// The margin of the kernel of the rules for the settings and channels.
std::size_t unsharp_margin(const UnsharpCase& settings, std::size_t channels) {
    const auto half_width = static_cast<std::size_t>(std::ceil(2.0 * settings.radius));
    const starbench::detail::UnsharpRules rules{
        .amount = settings.amount,
        .threshold = settings.threshold,
        .deringing = settings.deringing,
        .half_width = half_width,
        .protection = settings.protection,
        .protection_half_width = std::max<std::size_t>(half_width, 8),
        .brightness = std::string_view(settings.colour) == "brightness"};
    return starbench::detail::unsharp_mask_margin(rules, reach(settings.radius), channels);
}

/// Images for the rules: those of the smoothing, an RGB image and a four-channel image with
/// special values and negative zeros, an RGB pixel, and an RGB image with a channel without any
/// finite sample.
std::vector<Image> unsharp_images() {
    std::vector<Image> images = smoothing_images();
    Image stars = smooth_image(33, 25, 3, 31);
    for (std::size_t c = 0; c < 3; ++c) {
        // Bright compact objects for the openings, one of them saturated beyond 1.
        stars.at(10, 8, c) = 0.9F + 0.1F * static_cast<float>(c);
        stars.at(11, 8, c) = 0.6F;
        stars.at(24, 17, c) = 3.0F;
        stars.at(5, 20, c) = -0.0F;
    }
    starbench::test::add_special_values(stars, 32);
    images.push_back(stars);
    Image four = smooth_image(21, 18, 4, 33);
    four.at(3, 3, 2) = -0.0F;
    four.at(9, 9, 1) = 2.5F;
    starbench::test::add_special_values(four, 34);
    images.push_back(four);
    images.push_back(smooth_image(1, 1, 3, 35));
    Image dark = smooth_image(19, 13, 3, 36);
    for (float& sample : dark.plane(2)) {
        sample = std::numeric_limits<float>::quiet_NaN();
    }
    images.push_back(dark);
    return images;
}

} // namespace

TEST_CASE("the GPU unsharp mask with deringing, star protection and Brightness only gives the "
          "CPU's bits",
          "[unsharp_mask][gpu]") {
    const Process& sharpen = process("unsharp_mask");
    const std::vector<Image> images = unsharp_images();
    std::size_t cases = 0;
    on_each_float64_way([&](GpuDevice& device) {
        // Radius 0.3 (a Gaussian of three weights), 1.5 and 3.5 (the openings at h and at 8
        // differ), 4.1 (they share one at 9).
        for (const double radius : {0.3, 1.5, 3.5, 4.1}) {
            for (const double deringing : {0.0, 0.4, 1.0}) {
                for (const double protection : {0.0, 0.5, 1.0}) {
                    for (const char* colour : {"each_channel", "brightness"}) {
                        const UnsharpCase settings{.radius = radius,
                                                   .amount = radius < 1.0 ? 5.0 : 1.3,
                                                   .threshold = radius > 4.0 ? 0.004 : 0.0,
                                                   .deringing = deringing,
                                                   .protection = protection,
                                                   .colour = colour};
                        const ParameterSet parameters = unsharp_parameters(sharpen, settings);
                        CHECK(sharpen.computes_on_gpu(parameters));
                        for (const Image& image : images) {
                            CAPTURE(radius, deringing, protection, colour, image.width(),
                                    image.height(), image.channels());
                            check_exact(sharpen, image, parameters, device);
                            ++cases;
                        }
                    }
                }
            }
        }
    });
    WARN(cases << " runs of the unsharp mask with its rules gave the CPU's bits");
}

TEST_CASE("the GPU unsharp mask and fast wavelet guard use one sky noise across tiles",
          "[brightness_guard][unsharp_mask][wavelet_sharpening][gpu][fast]") {
    // Unequal noise on the two halves. Both halves cross the limits of the guard.
    Image sky(97, 81, 3);
    std::mt19937 generator(473);
    std::normal_distribution<float> noise(0.0F, 0.001F);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < sky.height(); ++y) {
            for (std::size_t x = 0; x < sky.width(); ++x) {
                sky.at(x, y, c) =
                    0.00006F * static_cast<float>(y) + noise(generator) * (x < 48 ? 0.6F : 1.4F);
            }
        }
    }
    const Process& sharpen = process("unsharp_mask");
    const auto set =
        unsharp_parameters(sharpen, {.radius = 1.5, .amount = 1.0, .colour = "brightness"});
    on_each_float64_way([&](GpuDevice& device) {
        check_exact(sharpen, sky, set, device);
        check_exact(sharpen, sky, set, device, 48 * 48);
    });
    on_each_device([&](GpuDevice& device) {
        for (const auto* id : {"unsharp_mask", "wavelet_sharpening"}) {
            CAPTURE(id);
            const auto* filter = starbench::find_process(id);
            REQUIRE(filter != nullptr);
            auto settings = filter->default_parameters();
            settings.set_from_text("colour", "brightness");
            if (filter != &sharpen) {
                settings.set("noise_threshold", 0.0);
                settings.set("deringing", 0.0);
            }
            Image cpu = sky;
            filter->apply(cpu, settings);
            auto context = on_device(device);
            context.gpu.accuracy = starbench::GpuAccuracy::fast;
            Image whole = sky;
            filter->apply(whole, settings, context);
            context.gpu.max_tile_pixels = 48 * 48;
            Image tiled = sky;
            filter->apply(tiled, settings, context);
            CHECK(differences(whole, tiled) == 0);
            double largest = 0.0;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const double difference =
                    std::abs(static_cast<double>(whole.samples()[i]) - cpu.samples()[i]);
                if (!std::isfinite(difference)) {
                    FAIL("non-finite sample at " << i);
                }
                largest = std::max(largest, difference);
            }
            CHECK(largest <= filter->declaration().fast_gpu->tolerance);
        }
    });
}

TEST_CASE("the fast GPU unsharp mask and wavelet sharpening blend on the guard's ramp as the CPU",
          "[brightness_guard][unsharp_mask][wavelet_sharpening][gpu][fast]") {
    // Strongly coloured pixels with a brightness of 2.5 to 5.5 widths of the sky noise, each in
    // a pit of 3 x 3 pixels far below black, so that sharpening raises them a long way (by about
    // 0.4 with Unsharp Mask and 0.06 with Wavelet Sharpening): on the ramp of the guard a pure
    // addition or a linear step in place of the smooth one moves them by far more than the
    // tolerance of the fast kernels, which therefore tells them apart. The run must take place
    // on the device, in the fast kernel of each process: its settings lie within the bound of
    // that kernel, and the record of the run (GpuUse) says that no part of it went to the
    // processor, that no allocation failure replaced it by the reference, and that Unsharp Mask
    // did not hand it to its exact kernel (reference_kernel). Unsharp Mask with Star protection
    // on the same sky with one sample below the least magnitude its fast kernel takes does hand
    // it there, and the record says so.
    Image sky(97, 81, 3);
    std::mt19937 generator(474);
    std::normal_distribution<float> noise(0.0F, 0.001F);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < sky.height(); ++y) {
            for (std::size_t x = 0; x < sky.width(); ++x) {
                sky.at(x, y, c) = noise(generator);
            }
        }
    }
    const double nominal = 0.001 / std::sqrt(3.0);
    const std::array<float, 3> colour{2.2F, 0.6F, 0.2F};
    std::size_t pit = 0;
    for (std::size_t y = 6; y + 6 < sky.height(); y += 12) {
        for (std::size_t x = 6; x + 6 < sky.width(); x += 12) {
            const double i1 = nominal * (2.5 + static_cast<double>(pit % 4));
            ++pit;
            for (std::size_t c = 0; c < 3; ++c) {
                for (std::size_t v = y - 1; v <= y + 1; ++v) {
                    for (std::size_t u = x - 1; u <= x + 1; ++u) {
                        sky.at(u, v, c) = -1.0F + noise(generator);
                    }
                }
                sky.at(x, y, c) = static_cast<float>(i1) * colour.at(c);
            }
        }
    }
    const double sigma = starbench::detail::brightness_noise(sky, {});
    REQUIRE(std::abs(sigma / nominal - 1.0) < 0.1);
    std::vector<ParameterSet> sets;
    for (const auto* id : {"unsharp_mask", "wavelet_sharpening"}) {
        const auto* filter = starbench::find_process(id);
        REQUIRE(filter != nullptr);
        REQUIRE(filter->declaration().fast_gpu.has_value());
        auto settings = filter->default_parameters();
        settings.set_from_text("colour", "brightness");
        settings.set("amount", 1.0);
        if (std::string_view(id) == "wavelet_sharpening") {
            settings.set("noise_threshold", 0.0);
            settings.set("deringing", 0.0);
            // Within the gain the fast kernel takes (wavelet_sharpening computes larger ones with
            // the reference and reports it as work on the processor).
            CHECK(starbench::detail::fast_sharpening_covers(starbench::detail::FastSharpening{
                .amount = settings.real("amount"),
                .scales = static_cast<std::size_t>(settings.integer("scales")),
                .noise_threshold = settings.real("noise_threshold"),
                .falloff = settings.real("falloff"),
                .deringing = settings.real("deringing"),
                .joint = true}));
        } else {
            // Within the bound of unsharp_mask_fast.comp, which fast_unsharp_mask_on_gpu checks
            // before it hands the run to the exact kernel. The sky has no NaN or infinity, so no
            // plane is normalised.
            const double radius = settings.real("radius");
            const auto half_width = static_cast<std::size_t>(std::ceil(2.0 * radius));
            const starbench::detail::UnsharpRules rules{
                .amount = settings.real("amount"),
                .threshold = settings.real("threshold"),
                .deringing = settings.real("deringing"),
                .half_width = half_width,
                .protection = settings.real("star_protection"),
                .protection_half_width = std::max<std::size_t>(half_width, 8),
                .brightness = true};
            CHECK(rules.protection == 0.0);
            CHECK(starbench::detail::fast_unsharp_mask_bound(
                      rules, starbench::detail::gaussian_kernel(radius).reach(), 3, false) <=
                  starbench::detail::fast_unsharp_mask_tolerance);
        }
        sets.push_back(settings);
    }
    std::vector<Image> results;
    for (const ParameterSet& settings : sets) {
        CAPTURE(settings.declaration().identifier);
        const double tolerance = settings.declaration().fast_gpu->tolerance;
        Image cpu = sky;
        starbench::find_process(settings.declaration().identifier)->apply(cpu, settings);
        // What the wrong blends give on the ramp, from the CPU's change of the brightness.
        double addition = 0.0;
        double linear = 0.0;
        std::size_t ramp = 0;
        for (std::size_t i = 0; i < sky.plane_size(); ++i) {
            std::array<double, 3> before{};
            double i1 = 0.0;
            double changed = 0.0;
            for (std::size_t c = 0; c < 3; ++c) {
                before.at(c) = sky.plane(c)[i];
                i1 += before.at(c) / 3.0;
                changed += static_cast<double>(cpu.plane(c)[i]) / 3.0;
            }
            if (starbench::test::reference_guard_branch(i1, changed, sigma) !=
                starbench::test::GuardBranch::blend) {
                continue;
            }
            ++ramp;
            const double t = (i1 - 2.0 * sigma) / (4.0 * sigma);
            for (std::size_t c = 0; c < 3; ++c) {
                const double d = changed - i1;
                const double got = cpu.plane(c)[i];
                addition = std::max(addition, std::abs(before.at(c) + d - got));
                linear = std::max(
                    linear, std::abs(before.at(c) + d * ((1.0 - t) + t * before.at(c) / i1) - got));
            }
        }
        CAPTURE(ramp, addition, linear, tolerance);
        CHECK(ramp >= 20);
        CHECK(addition > 20.0 * tolerance);
        CHECK(linear > 5.0 * tolerance);
        results.push_back(std::move(cpu));
    }
    on_each_device([&](GpuDevice& device) {
        for (std::size_t k = 0; k < sets.size(); ++k) {
            CAPTURE(sets[k].declaration().identifier);
            auto context = on_device(device);
            context.gpu.accuracy = starbench::GpuAccuracy::fast;
            starbench::GpuUse use;
            context.gpu.use = &use;
            Image fast = sky;
            starbench::find_process(sets[k].declaration().identifier)
                ->apply(fast, sets[k], context);
            REQUIRE(use.device.load());
            REQUIRE_FALSE(use.processor.load());
            REQUIRE_FALSE(use.fast_fallback.load());
            CHECK_FALSE(use.reference_kernel.load());
            double largest = 0.0;
            for (std::size_t i = 0; i < fast.sample_count(); ++i) {
                const double difference =
                    std::abs(static_cast<double>(fast.samples()[i]) - results[k].samples()[i]);
                REQUIRE(std::isfinite(difference));
                largest = std::max(largest, difference);
            }
            CAPTURE(largest);
            CHECK(largest <= sets[k].declaration().fast_gpu->tolerance);
        }
        // Not eligible: Star protection, and a sample of 2^-110 (below 2^-100), so that
        // fast_unsharp_mask_on_gpu computes with the exact kernel on the device.
        Image tiny = sky;
        tiny.at(0, 0, 0) = std::ldexp(1.0F, -110);
        ParameterSet protected_set = sets.front();
        REQUIRE(protected_set.declaration().identifier == "unsharp_mask");
        protected_set.set("star_protection", 1.0);
        Image cpu = tiny;
        starbench::find_process("unsharp_mask")->apply(cpu, protected_set);
        auto context = on_device(device);
        context.gpu.accuracy = starbench::GpuAccuracy::fast;
        starbench::GpuUse use;
        context.gpu.use = &use;
        Image exact = tiny;
        starbench::find_process("unsharp_mask")->apply(exact, protected_set, context);
        REQUIRE(use.device.load());
        REQUIRE_FALSE(use.processor.load());
        REQUIRE_FALSE(use.fast_fallback.load());
        REQUIRE(use.reference_kernel.load());
        double largest = 0.0;
        for (std::size_t i = 0; i < exact.sample_count(); ++i) {
            const double difference =
                std::abs(static_cast<double>(exact.samples()[i]) - cpu.samples()[i]);
            REQUIRE(std::isfinite(difference));
            largest = std::max(largest, difference);
        }
        CAPTURE(largest);
        CHECK(largest <= protected_set.declaration().fast_gpu->tolerance);
    });
}

// One part for each of the settings, which can run at the same time: the smallest limit makes
// thousands of tiles, and each operation of a tile is a submission of its own.
TEMPLATE_TEST_CASE_SIG("the GPU unsharp mask with its rules gives the CPU's bits for every tiling",
                       "[unsharp_mask][gpu]", ((std::size_t Part), Part), 0, 1, 2, 3, 4) {
    // Images of 2 m + 4 by 2 m + 3 pixels for the margin m of the settings on three channels,
    // a little larger than a tile of one-pixel core with its margins (2 m + 1), so that each
    // limit but 0 splits them (checked): into strips, into 2 x 2 tiles, and at the smallest
    // limit into tiles whose inner cores have one pixel. An RGB image with stars and special
    // values, four channels, and an RGB image with a channel without any finite sample.
    const Process& sharpen = process("unsharp_mask");
    const std::array all_settings{
        UnsharpCase{.radius = 1.5, .amount = 1.0, .deringing = 1.0, .protection = 1.0},
        UnsharpCase{.radius = 1.5,
                    .amount = 2.0,
                    .deringing = 0.4,
                    .protection = 0.5,
                    .colour = "brightness"},
        UnsharpCase{.radius = 4.1, .amount = 0.7, .threshold = 0.002, .deringing = 1.0},
        UnsharpCase{.radius = 4.1, .amount = 0.7, .protection = 1.0},
        UnsharpCase{.radius = 3.5,
                    .amount = 1.0,
                    .deringing = 1.0,
                    .protection = 1.0,
                    .colour = "brightness"},
    };
    STATIC_REQUIRE(Part < std::tuple_size_v<decltype(all_settings)>);
    const UnsharpCase& settings = all_settings[Part];
    std::size_t cases = 0;
    on_each_float64_way([&](GpuDevice& device) {
        const ParameterSet parameters = unsharp_parameters(sharpen, settings);
        const std::size_t margin = unsharp_margin(settings, 3);
        const std::size_t width = 2 * margin + 4;
        const std::size_t height = 2 * margin + 3;
        Image stars = smooth_image(width, height, 3, 31);
        for (std::size_t c = 0; c < 3; ++c) {
            // Bright compact objects for the openings, one of them saturated beyond 1, at
            // the edges of the tiles and between them.
            stars.at(10, 8, c) = 0.9F + 0.1F * static_cast<float>(c);
            stars.at(margin + 1, margin, c) = 3.0F;
            stars.at(margin + 2, margin + 2, c) = 0.8F;
            stars.at(width - 3, height - 5, c) = -0.0F;
        }
        starbench::test::add_special_values(stars, 32);
        Image four = smooth_image(width, height, 4, 33);
        four.at(margin + 2, margin + 1, 1) = 2.5F;
        starbench::test::add_special_values(four, 34);
        Image dark = smooth_image(width, height, 3, 36);
        for (float& sample : dark.plane(2)) {
            sample = std::numeric_limits<float>::quiet_NaN();
        }
        const std::size_t smallest = (2 * margin + 1) * (2 * margin + 1);
        // Every limit for the stars, the smallest for the others, which keeps the test short.
        const std::vector<std::size_t> every{0, width * (2 * margin + 2),
                                             (2 * margin + 2) * (2 * margin + 2), smallest};
        const std::vector<std::size_t> least{smallest};
        for (const Image* image : {&stars, &four, &dark}) {
            // The four channels' margin is no larger: Brightness only acts on three.
            REQUIRE(unsharp_margin(settings, image->channels()) <= margin);
            for (const std::size_t limit : image == &stars ? every : least) {
                CAPTURE(settings.radius, settings.deringing, settings.protection,
                        settings.colour, image->width(), image->height(), image->channels(),
                        margin, limit);
                starbench::detail::TileRunTimes times;
                starbench::detail::measure_tile_runs(&times);
                check_exact(sharpen, *image, parameters, device, limit);
                starbench::detail::measure_tile_runs(nullptr);
                CHECK((limit == 0) == (times.tiles == 1));
                ++cases;
            }
        }
    });
    WARN(cases << " tilings of the unsharp mask with its rules gave the CPU's bits");
}

TEST_CASE("the GPU unsharp mask with its rules at the largest radius gives the CPU's bits",
          "[unsharp_mask][gpu]") {
    const Process& sharpen = process("unsharp_mask");
    on_each_float64_way([&](GpuDevice& device) {
        Image wide = smooth_image(61, 47, 3, 41);
        wide.at(30, 20, 0) = 1.0F;
        wide.at(30, 20, 1) = 1.0F;
        starbench::test::add_special_values(wide, 42);
        const Image small = smooth_image(7, 5, 3, 43);
        for (const UnsharpCase& settings :
             {UnsharpCase{.radius = 50.0, .amount = 5.0, .deringing = 1.0, .protection = 1.0},
              UnsharpCase{.radius = 50.0,
                          .amount = 0.5,
                          .threshold = 0.5,
                          .deringing = 1.0,
                          .protection = 0.5,
                          .colour = "brightness"}}) {
            const ParameterSet parameters = unsharp_parameters(sharpen, settings);
            CAPTURE(settings.amount, settings.colour);
            // The margin is the whole chain's: ceil(4 radius) + 4 + 2 hp + 2.
            CHECK(unsharp_margin(settings, 3) == 200 + 4 + 2 * 100 + 2);
            check_exact(sharpen, wide, parameters, device);
            // Tiles of a few pixels whose padded rectangles are the whole image.
            check_exact(sharpen, small, parameters, device, 35);
            check_exact(sharpen, small, parameters, device, 7 * 5 * 3);
        }
    });
}

TEST_CASE("the GPU unsharp mask with its rules refuses tiles too small for its margin",
          "[unsharp_mask][gpu]") {
    const Process& sharpen = process("unsharp_mask");
    on_each_device([&](GpuDevice& device) {
        const Image image = smooth_image(90, 80, 3, 44);
        const UnsharpCase settings{.radius = 2.0, .deringing = 1.0, .protection = 1.0};
        const ParameterSet parameters = unsharp_parameters(sharpen, settings);
        // ceil(4 radius) + 4 + 2 max(ceil(2 radius), 8) + 2 = 8 + 4 + 16 + 2.
        const std::size_t margin = unsharp_margin(settings, 3);
        REQUIRE(margin == 30);
        const std::size_t side = 2 * margin + 1;
        Image gpu = image;
        CHECK_THROWS_MATCHES(sharpen.apply(gpu, parameters, on_device(device, side * side - 1)),
                             GpuError,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("needs 30 pixels of the image on every side")));
        CHECK(starbench::test::identical(gpu, image));
        check_exact(sharpen, image, parameters, device, side * side);
        // The deringing alone needs ceil(4 radius) + 2 h + 2; Brightness only alone the reach.
        CHECK(unsharp_margin(UnsharpCase{.radius = 2.0, .deringing = 1.0}, 3) == 8 + 8 + 2);
        CHECK(unsharp_margin(UnsharpCase{.radius = 2.0, .colour = "brightness"}, 3) == 8);
    });
}

TEST_CASE("the GPU unsharp mask with its rules normalises exactly the channels with special "
          "values, for any number of channels",
          "[unsharp_mask][gpu]") {
    // Only the last channel has a sample without a value: five channels (its flag once fell on
    // that of the brightness), and 33 and 37 (beyond the bits of one word).
    const Process& sharpen = process("unsharp_mask");
    on_each_float64_way([&](GpuDevice& device) {
        for (const std::size_t channels : {std::size_t{5}, std::size_t{33}, std::size_t{37}}) {
            Image pair(2, 1, channels);
            for (std::size_t c = 0; c < channels; ++c) {
                pair.at(0, 0, c) = 1.0F;
                pair.at(1, 0, c) = 0.25F + 0.01F * static_cast<float>(c);
            }
            pair.at(1, 0, channels - 1) = std::numeric_limits<float>::quiet_NaN();
            Image wider = smooth_image(23, 17, channels, 49);
            wider.at(4, 5, channels - 1) = std::numeric_limits<float>::quiet_NaN();
            wider.at(15, 11, channels - 1) = std::numeric_limits<float>::infinity();
            for (const UnsharpCase& settings :
                 {UnsharpCase{.deringing = 1.0}, UnsharpCase{.protection = 1.0},
                  UnsharpCase{.amount = 1.3, .deringing = 0.4, .protection = 0.5}}) {
                CAPTURE(channels, settings.deringing, settings.protection);
                const ParameterSet parameters = unsharp_parameters(sharpen, settings);
                check_exact(sharpen, pair, parameters, device);
                check_exact(sharpen, wider, parameters, device);
            }
            // The CPU keeps the finite sample of the reviewed case at 1.
            Image cpu = pair;
            sharpen.apply(cpu, unsharp_parameters(sharpen, UnsharpCase{.deringing = 1.0}));
            CHECK(cpu.at(0, 0, channels - 1) == 1.0F);
        }
    });
}

TEST_CASE("the GPU unsharp mask without its rules runs the Gaussian's kernel as before",
          "[unsharp_mask][gpu]") {
    // Defaults, and Brightness only on images of other than three channels, which the CPU
    // sharpens channel by channel bit for bit as Each channel: the two passes of
    // gaussian_smoothing.comp per channel and a margin of the Gaussian's reach.
    const Process& sharpen = process("unsharp_mask");
    on_each_device([&](GpuDevice& device) {
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            Image image = smooth_image(40, 30, channels, 45);
            starbench::test::add_special_values(image, 46);
            for (const char* colour : {"each_channel", "brightness"}) {
                CAPTURE(channels, colour);
                const UnsharpCase settings{.radius = 2.0, .amount = 0.8, .colour = colour};
                const ParameterSet parameters = unsharp_parameters(sharpen, settings);
                if (channels == 3 && std::string_view(colour) == "brightness") {
                    continue;
                }
                Image cpu = image;
                sharpen.apply(cpu, parameters);
                Image each = image;
                sharpen.apply(
                    each, unsharp_parameters(sharpen, UnsharpCase{.radius = 2.0, .amount = 0.8}));
                CHECK(starbench::test::identical(cpu, each));
                starbench::detail::TileRunTimes times;
                starbench::detail::measure_tile_runs(&times);
                Image gpu = image;
                sharpen.apply(gpu, parameters, on_device(device));
                starbench::detail::measure_tile_runs(nullptr);
                CHECK(times.tiles == 1);
                CHECK(times.runs == 2 * channels);
                CHECK(differences(cpu, gpu) == 0);
                // A reach of 8 needs tiles of at least 17 x 17 pixels.
                Image refused = image;
                CHECK_THROWS_MATCHES(
                    sharpen.apply(refused, parameters, on_device(device, 17 * 17 - 1)), GpuError,
                    Catch::Matchers::MessageMatches(
                        ContainsSubstring("needs 8 pixels of the image on every side")));
                check_exact(sharpen, image, parameters, device, 17 * 17);
            }
        }
    });
}

TEST_CASE("the GPU unsharp mask with its rules reports its progress and can be cancelled",
          "[unsharp_mask][gpu]") {
    const Process& sharpen = process("unsharp_mask");
    on_each_device([&](GpuDevice& device) {
        Image original = smooth_image(90, 70, 3, 47);
        starbench::test::add_special_values(original, 48);
        for (const starbench::GpuAccuracy accuracy :
             {starbench::GpuAccuracy::reference, starbench::GpuAccuracy::fast}) {
            for (const UnsharpCase& settings :
                 {UnsharpCase{.deringing = 1.0, .protection = 1.0},
                  UnsharpCase{.deringing = 1.0, .protection = 1.0, .colour = "brightness"}}) {
                CAPTURE(static_cast<int>(accuracy), settings.colour);
                const ParameterSet parameters = unsharp_parameters(sharpen, settings);
                std::vector<double> fractions;
                ExecutionContext watched = on_device(device, 4900);
                watched.gpu.accuracy = accuracy;
                watched.progress = [&](double fraction) { fractions.push_back(fraction); };
                Image image = original;
                sharpen.apply(image, parameters, watched);
                REQUIRE(fractions.size() > 3);
                CHECK(fractions.front() >= 0.0);
                CHECK(fractions.back() == 1.0);
                CHECK(std::is_sorted(fractions.begin(), fractions.end()));
                // Cancelled before the start and at every report before the end, the image
                // stays.
                std::vector<double> points{-1.0};
                std::copy_if(fractions.begin(), fractions.end(), std::back_inserter(points),
                             [](double fraction) { return fraction < 1.0; });
                for (const double at : points) {
                    CAPTURE(at);
                    std::atomic<bool> cancel{at < 0.0};
                    ExecutionContext context = on_device(device, 4900);
                    context.gpu.accuracy = accuracy;
                    context.cancel = &cancel;
                    context.progress = [&](double fraction) {
                        if (fraction >= at && fraction < 1.0) {
                            cancel = true;
                        }
                    };
                    Image cancelled = original;
                    CHECK_THROWS_AS(sharpen.apply(cancelled, parameters, context),
                                    starbench::ProcessCancelled);
                    CHECK(starbench::test::identical(cancelled, original));
                }
            }
        }
    });
}

TEST_CASE("the GPU Gaussian blur with a large radius gives the CPU's bits",
          "[gaussian_blur][gpu]") {
    const Process& blur = process("gaussian_blur");
    on_each_float64_way([&](GpuDevice& device) {
        Image image = smooth_image(173, 131, 3, 9);
        starbench::test::add_special_values(image, 10);
        ParameterSet parameters = blur.default_parameters();
        parameters.set("radius", 30.0);
        check_exact(blur, image, parameters, device);
        // Strips and a grid of tiles whose margins are larger than their cores.
        check_exact(blur, image, parameters, device, 173 * 250);
        check_exact(blur, image, parameters, device, 250 * 250);
    });
}

TEST_CASE("the GPU Gaussian blur and unsharp mask give the CPU's bits near and far from samples "
          "without a value",
          "[gaussian_blur][unsharp_mask][gpu]") {
    // Large enough for blocks of 32 x 32 pixels with and without such a sample in their reach.
    constexpr std::size_t width = 421;
    constexpr std::size_t height = 331;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<Image> images;
    // An empty border, straight and slanted, each in one channel only.
    Image borders = smooth_image(width, height, 3, 21);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (x < 2 || y + 1 == height) {
                borders.at(x, y, 0) = nan;
            }
            if (x * 25 < y || y * 40 + x < 90) {
                borders.at(x, y, 2) = nan;
            }
        }
    }
    images.push_back(borders);
    // Single holes: inside, at the edges of blocks and in the last corner.
    Image holes = smooth_image(width, height, 3, 22);
    holes.at(200, 150, 0) = nan;
    holes.at(224, 160, 1) = nan;
    holes.at(255, 191, 1) = std::numeric_limits<float>::infinity();
    holes.at(width - 1, height - 1, 2) = nan;
    images.push_back(holes);
    const Process& blur = process("gaussian_blur");
    const Process& sharpen = process("unsharp_mask");
    on_each_float64_way([&](GpuDevice& device) {
        for (const Image& image : images) {
            // Reaches of 4, 32 and 33 pixels, the last two at and beyond the side of a block.
            for (const double radius : {1.0, 8.0, 8.1}) {
                CAPTURE(radius);
                ParameterSet parameters = blur.default_parameters();
                parameters.set("radius", radius);
                check_exact(blur, image, parameters, device);
                check_exact(blur, image, parameters, device, 170 * 170);
            }
            ParameterSet parameters = sharpen.default_parameters();
            parameters.set("radius", 5.0);
            check_exact(sharpen, image, parameters, device, 170 * 170);
        }
        // A reach of several blocks, with whole blocks beyond it, and sums of huge samples there.
        Image corner = smooth_image(width, height, 1, 23);
        corner.at(3, 5, 0) = nan;
        corner.at(300, 200, 0) = std::numeric_limits<float>::max();
        corner.at(301, 200, 0) = std::numeric_limits<float>::max();
        ParameterSet parameters = blur.default_parameters();
        parameters.set("radius", 25.0);
        check_exact(blur, corner, parameters, device);
        check_exact(blur, corner, parameters, device, 290 * 290);
    });
}

TEST_CASE("the GPU Gaussian blur beyond radius 100 gives the CPU's bits", "[gaussian_blur][gpu]") {
    // The kernel sums directly up to radius 100; beyond it the CPU's Fourier transform computes
    // the result also with a device, whatever tiles the device would allow.
    const Process& blur = process("gaussian_blur");
    const std::vector<Image> images = smoothing_images();
    on_each_float64_way([&](GpuDevice& device) {
        for (const double radius : {100.1, 1500.0}) {
            ParameterSet parameters = blur.default_parameters();
            parameters.set("radius", radius);
            for (const Image& image : images) {
                CAPTURE(radius, image.width(), image.height(), image.channels());
                check_exact(blur, image, parameters, device);
                check_exact(blur, image, parameters, device, 17 * 17);
            }
        }
        // At radius 100 the device sums (its tile runs are counted), at the next double above
        // the processor does, both with the CPU's bits.
        const Image image = smooth_image(70, 50, 2, 23);
        for (const double radius : {100.0, std::nextafter(100.0, 200.0)}) {
            CAPTURE(radius);
            ParameterSet parameters = blur.default_parameters();
            parameters.set("radius", radius);
            starbench::detail::TileRunTimes times;
            starbench::detail::measure_tile_runs(&times);
            Image gpu = image;
            blur.apply(gpu, parameters, on_device(device));
            starbench::detail::measure_tile_runs(nullptr);
            CHECK((times.runs > 0) == (radius == 100.0));
            Image cpu = image;
            blur.apply(cpu, parameters);
            CHECK(starbench::test::identical(gpu, cpu));
        }
    });
}

TEST_CASE("the GPU Gaussian blur refuses tiles too small for its reach", "[gaussian_blur][gpu]") {
    const Process& blur = process("gaussian_blur");
    on_each_device([&](GpuDevice& device) {
        const Image image = smooth_image(40, 30, 1, 11);
        ParameterSet parameters = blur.default_parameters();
        parameters.set("radius", 2.0);
        // A reach of 8 needs tiles of at least 17 x 17 pixels.
        Image gpu = image;
        CHECK_THROWS_MATCHES(blur.apply(gpu, parameters, on_device(device, 17 * 17 - 1)), GpuError,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("needs 8 pixels of the image on every side")));
        CHECK(starbench::test::identical(gpu, image));
        check_exact(blur, image, parameters, device, 17 * 17);
    });
}

// --- masked_stretch ----------------------------------------------------------------------------

TEST_CASE("the GPU masked stretch gives the CPU's bits for every sample and setting",
          "[masked_stretch][gpu]") {
    const Process& stretch = process("masked_stretch");
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<Image> images;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            images.push_back(
                adversarial_image(31, 23, channels, 90 + static_cast<unsigned>(channels)));
        }
        // A sky without black samples, so that the black point lies above 0, with special
        // values; the ceiling below takes most of it as background.
        Image sky = smooth_image(37, 29, 3, 95);
        starbench::test::add_special_values(sky, 6);
        images.push_back(sky);
        for (const char* protect_by : {"mean", "brightest"}) {
            for (const std::int64_t steps : {1, 3, 100}) {
                for (const double target : {0.125, 0.6}) {
                    ParameterSet parameters = stretch.default_parameters();
                    parameters.set_from_text("protect_by", protect_by);
                    parameters.set("steps", steps);
                    parameters.set("background_target", target);
                    parameters.set("background_ceiling", 0.3);
                    parameters.set("clipped_to_black", 0.5);
                    CAPTURE(protect_by, steps, target);
                    for (const Image& image : images) {
                        CAPTURE(image.channels(), image.width());
                        check_exact(stretch, image, parameters, device);
                    }
                }
            }
        }
        // The most steps, on a small image.
        ParameterSet most = stretch.default_parameters();
        most.set("steps", std::int64_t{1000});
        check_exact(stretch, adversarial_image(13, 11, 3, 97), most, device);
    });
}

TEST_CASE("the GPU masked stretch does not depend on the tiling and computes five channels on "
          "the CPU",
          "[masked_stretch][gpu]") {
    const Process& stretch = process("masked_stretch");
    on_each_float64_way([&](GpuDevice& device) {
        const Image image = adversarial_image(29, 19, 3, 98);
        ParameterSet parameters = stretch.default_parameters();
        parameters.set("steps", std::int64_t{20});
        for (const std::size_t limit :
             {std::size_t{0}, std::size_t{29 * 3}, std::size_t{7}, std::size_t{1}}) {
            CAPTURE(limit);
            check_exact(stretch, image, parameters, device, limit);
        }
        const Image five = adversarial_image(17, 13, 5, 99);
        check_exact(stretch, five, parameters, device);
        std::vector<std::string> messages;
        ExecutionContext context = on_device(device);
        context.messages = [&](std::string_view message) { messages.emplace_back(message); };
        Image gpu = five;
        stretch.apply(gpu, parameters, context);
        CHECK(std::any_of(messages.begin(), messages.end(), [](const std::string& message) {
            return message.find("the GPU device computes images of at most") != std::string::npos;
        }));
    });
}

namespace {

/// A sky of the given level and noise in every channel (channel c a little brighter), with a
/// sample at 1, a bright one and one at 0.
Image sky_image(std::size_t width, std::size_t height, std::size_t channels, float level,
                float noise, unsigned seed) {
    std::mt19937 generator(seed);
    std::normal_distribution<float> spread(0.0F, noise);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) =
                    level * (1.0F + 0.05F * static_cast<float>(c)) + spread(generator);
            }
        }
        image.at(3, 2, c) = 1.0F;
        image.at(4, 2, c) = 0.6F;
        image.at(5, 5, c) = 0.0F;
    }
    return image;
}

/// The steps of the chain on the CPU, as the process makes them after its measurements.
Image steps_on_cpu(const Image& input, const starbench::detail::MaskedChain& chain) {
    Image output = input;
    std::vector<double> values(input.channels());
    for (std::size_t i = 0; i < input.plane_size(); ++i) {
        bool any = false;
        for (std::size_t c = 0; c < input.channels(); ++c) {
            values[c] =
                starbench::detail::masked_normalised(chain, static_cast<double>(input.plane(c)[i]));
            any = any || !std::isnan(values[c]);
        }
        if (any) {
            starbench::detail::masked_steps(chain, values);
        }
        for (std::size_t c = 0; c < input.channels(); ++c) {
            if (!std::isnan(values[c])) {
                output.plane(c)[i] = static_cast<float>(values[c]);
            }
        }
    }
    return output;
}

/// The doubles after the last step on the CPU (NaN for NaN samples), planar as the samples.
std::vector<double> values_on_cpu(const Image& input, const starbench::detail::MaskedChain& chain) {
    Image output = input;
    std::vector<double> values(input.sample_count());
    starbench::detail::masked_steps_pixels(chain, input, output, 0, input.plane_size(),
                                           starbench::detail::MaskedStepsPath::scalar, values);
    return values;
}

/// The same on the device, from its two runs that return the low and the high words.
std::vector<double> values_on_device(const Image& input,
                                     const starbench::detail::MaskedChain& chain,
                                     const ExecutionContext& context, std::size_t steps_per_pass) {
    const Image low =
        starbench::detail::masked_steps_on_device(input, chain, context, steps_per_pass, 1);
    const Image high =
        starbench::detail::masked_steps_on_device(input, chain, context, steps_per_pass, 2);
    std::vector<double> values(input.sample_count());
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = std::bit_cast<double>(
            std::uint64_t{std::bit_cast<std::uint32_t>(low.samples()[i])} |
            (std::uint64_t{std::bit_cast<std::uint32_t>(high.samples()[i])} << 32U));
    }
    return values;
}

/// Doubles whose bits differ (any NaN for NaN); reports the first few.
std::size_t value_differences(const std::vector<double>& cpu, const std::vector<double>& gpu) {
    REQUIRE(cpu.size() == gpu.size());
    std::size_t count = 0;
    for (std::size_t i = 0; i < cpu.size(); ++i) {
        const bool same = std::isnan(cpu[i]) ? std::isnan(gpu[i])
                                             : std::bit_cast<std::uint64_t>(cpu[i]) ==
                                                   std::bit_cast<std::uint64_t>(gpu[i]);
        if (!same) {
            if (count < 5) {
                UNSCOPED_INFO("value " << i << ": CPU " << std::hexfloat << cpu[i] << ", GPU "
                                       << gpu[i] << std::defaultfloat);
            }
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("the GPU masked stretch gives the CPU's doubles before they are rounded to float",
          "[masked_stretch][gpu]") {
    using starbench::detail::MaskedChain;
    using starbench::detail::StretchProtection;
    on_each_float64_way([&](GpuDevice& device) {
        std::vector<Image> images;
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            images.push_back(
                adversarial_image(19, 13, channels, 120 + static_cast<unsigned>(channels)));
        }
        // Samples at 0 and 1 give quotients of 0 and 1, the latter a power of two.
        images.push_back(sky_image(17, 11, 3, 0.01F, 0.004F, 125));
        for (const auto protection : {StretchProtection::mean, StretchProtection::brightest}) {
            for (const double midtone : {0.3, 0.4999, 1e-6}) {
                for (const std::size_t steps : {std::size_t{1}, std::size_t{7}}) {
                    const MaskedChain chain = MaskedChain::make(0.004, midtone, steps, protection);
                    CAPTURE(protection == StretchProtection::mean, midtone, steps);
                    for (const Image& image : images) {
                        CAPTURE(image.channels());
                        const Image expected = steps_on_cpu(image, chain);
                        const std::vector<double> expected_values = values_on_cpu(image, chain);
                        // Small tiles and whole images; the doubles before the rounding too,
                        // where a wrong last bit seldom shows.
                        for (const std::size_t limit : {std::size_t{7}, std::size_t{0}}) {
                            CAPTURE(limit);
                            const ExecutionContext context = on_device(device, limit);
                            const Image result =
                                starbench::detail::masked_steps_on_device(image, chain, context);
                            CHECK(differences(expected, result) == 0);
                            CHECK(value_differences(expected_values,
                                                    values_on_device(image, chain, context, 0)) ==
                                  0);
                        }
                    }
                }
            }
        }
    });
}

namespace {

/// The steps of the chain on the device, split over kernel runs of 1, 2, 3 and all steps, in one
/// tile and in tiles of 7 pixels, against the CPU.
void check_passes(GpuDevice& device) {
    using starbench::detail::MaskedChain;
    using starbench::detail::StretchProtection;
    std::vector<Image> images;
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        images.push_back(adversarial_image(11, 7, channels, 160 + static_cast<unsigned>(channels)));
    }
    Image sky = sky_image(13, 9, 3, 0.01F, 0.004F, 165);
    starbench::test::add_special_values(sky, 9);
    images.push_back(sky);
    for (const auto protection : {StretchProtection::mean, StretchProtection::brightest}) {
        const MaskedChain chain = MaskedChain::make(0.004, 0.3, 7, protection);
        for (const Image& image : images) {
            const Image expected = steps_on_cpu(image, chain);
            const std::vector<double> expected_values = values_on_cpu(image, chain);
            for (const std::size_t steps_per_pass :
                 {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{7}}) {
                for (const std::size_t limit : {std::size_t{0}, std::size_t{7}}) {
                    CAPTURE(protection == StretchProtection::mean, image.channels(), steps_per_pass,
                            limit);
                    const Image result = starbench::detail::masked_steps_on_device(
                        image, chain, on_device(device, limit), steps_per_pass);
                    CHECK(differences(expected, result) == 0);
                    CHECK(value_differences(expected_values,
                                            values_on_device(image, chain, on_device(device, limit),
                                                             steps_per_pass)) == 0);
                }
            }
        }
    }
}

} // namespace

TEST_CASE("the GPU masked stretch splits its steps over kernel runs without changing a bit",
          "[masked_stretch][gpu]") {
    on_each_float64_way([&](GpuDevice& device) { check_passes(device); });
}

TEST_CASE("the division of the prelude gives the CPU's quotients of the masked stretch",
          "[masked_stretch][gpu]") {
    // The divisions of masked_stretch.comp on their own, in every way of the prelude: a kernel
    // divides pairs of doubles (f64_div) or the first of each pair by three (f64_div_by_three
    // from the product with the double nearest 1/3, for the mean of three channels). Their
    // quotients must be the CPU's bit for bit.
    const std::string kernel_source =
        "#version 450\n"
        "layout(local_size_x = 64) in;\n"
        "layout(std430, set = 0, binding = 0) readonly buffer Operands { uint operands[]; };\n"
        "layout(std430, set = 0, binding = 1) writeonly buffer Results { uint results[]; };\n"
        "layout(push_constant) uniform Parameters { uint count; uint third; } p;\n"
        "void main() {\n"
        "    uint i = gl_GlobalInvocationID.x;\n"
        "    if (i >= p.count) {\n"
        "        return;\n"
        "    }\n"
        "    uvec2 a = uvec2(operands[4u * i], operands[4u * i + 1u]);\n"
        "    uvec2 b = uvec2(operands[4u * i + 2u], operands[4u * i + 3u]);\n"
        "    uvec2 q = p.third != 0u ? f64_div_by_three(a, f64_mul(a, f64_third))\n"
        "                            : f64_div(a, b);\n"
        "    results[2u * i] = q.x;\n"
        "    results[2u * i + 1u] = q.y;\n"
        "}\n";

    // Quotients near 1 and powers of two (also of 1 itself, whose neighbour below lies half as
    // far, and within a few units of it on both sides), those of the steps (values from 1e-45 to 1,
    // midtones from 1e-12 to 1/2, means of up to four channels), random operands of every size, and
    // the special values, whose quotients are zero, subnormal, infinite or NaN, or whose operands
    // are.
    std::vector<std::pair<double, double>> pairs;
    std::mt19937_64 generator(150);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (const double a : {1.0, 2.0, 3.0, 0.75, std::nextafter(1.0, 0.0), std::nextafter(1.0, 2.0),
                           0x1p-1021, 0x1p-1022, 0x1p1023, 1e300}) {
        for (const double b : {1.0, 3.0, 0.5, std::nextafter(1.0, 0.0), std::nextafter(1.0, 2.0),
                               -1.0, 0x1p-1022, 1e-300, 1e300}) {
            pairs.emplace_back(a, b);
            pairs.emplace_back(-a, b);
        }
    }
    for (int i = 0; i < 20000; ++i) {
        const double x = std::pow(10.0, -45.0 * unit(generator));
        const double m =
            i % 4 == 0 ? 0.5 * unit(generator) : std::pow(10.0, -12.0 * unit(generator));
        const double numerator = (m - 1.0) * x;
        pairs.emplace_back(numerator, (2.0 * m - 1.0) * x - m);
        pairs.emplace_back(x + unit(generator), static_cast<double>(2 + i % 3));
        pairs.emplace_back(numerator, numerator);
        const auto random_double = [&generator] {
            return std::bit_cast<double>(static_cast<std::uint64_t>(generator()));
        };
        pairs.emplace_back(random_double(), random_double());
        pairs.emplace_back(unit(generator), unit(generator));
    }
    // Quotients within a few units of 1, a power of two, from either side.
    for (int i = 0; i < 4000; ++i) {
        const double b = 1.0 + unit(generator);
        pairs.emplace_back((1.0 + (6.0 * unit(generator) - 3.0) * 0x1p-52) * b, b);
    }
    // Sums of three channels whose thirds lie at and next to powers of two.
    for (int e = -150; e <= 2; ++e) {
        double a = std::ldexp(3.0, e);
        for (int k = 0; k < 3; ++k) {
            pairs.emplace_back(a, 3.0);
            pairs.emplace_back(std::nextafter(std::ldexp(3.0, e), 0.0), 3.0);
            a = std::nextafter(a, 4.0);
        }
    }
    constexpr double infinity = std::numeric_limits<double>::infinity();
    for (const double a : {0.0, -0.0, 0x1p-1074, 0x1p-1060, infinity, -infinity,
                           std::numeric_limits<double>::quiet_NaN(), 1.0, 1e-300}) {
        for (const double b : {0.0, -0.0, 0x1p-1074, infinity, 1.0, 1e300, 3.0}) {
            pairs.emplace_back(a, b);
        }
    }

    on_each_float64_way([&](GpuDevice& device) {
        // Compiled in the way of the masked stretch, whose declaration it takes.
        const starbench::GpuKernel kernel =
            starbench::detail::create_tile_kernel(device, "masked_stretch", kernel_source);
        std::vector<float> words(4 * pairs.size());
        for (std::size_t i = 0; i < pairs.size(); ++i) {
            const auto a = std::bit_cast<std::uint64_t>(pairs[i].first);
            const auto b = std::bit_cast<std::uint64_t>(pairs[i].second);
            for (std::size_t k = 0; k < 4; ++k) {
                const std::uint64_t value = k < 2 ? a : b;
                words[4 * i + k] =
                    std::bit_cast<float>(static_cast<std::uint32_t>(value >> (32U * (k % 2))));
            }
        }
        starbench::GpuBuffer operands = device.create_buffer(words.size());
        starbench::GpuBuffer results = device.create_buffer(2 * pairs.size());
        operands.write(0, words);
        for (const bool third : {false, true}) {
            CAPTURE(third);
            struct Parameters {
                std::uint32_t count;
                std::uint32_t third;
            };
            const Parameters parameters{static_cast<std::uint32_t>(pairs.size()), third ? 1U : 0U};
            kernel.run({&operands, &results}, starbench::gpu_parameter_bytes(parameters),
                       {starbench::gpu_group_count(pairs.size(), 64), 1, 1});
            std::vector<float> out(2 * pairs.size());
            results.read(0, out);
            std::size_t failures = 0;
            for (std::size_t i = 0; i < pairs.size(); ++i) {
                const auto got = std::bit_cast<double>(
                    std::uint64_t{std::bit_cast<std::uint32_t>(out[2 * i])} |
                    (std::uint64_t{std::bit_cast<std::uint32_t>(out[2 * i + 1])} << 32U));
                const double want = pairs[i].first / (third ? 3.0 : pairs[i].second);
                const bool same = std::isnan(want) ? std::isnan(got)
                                                   : std::bit_cast<std::uint64_t>(got) ==
                                                         std::bit_cast<std::uint64_t>(want);
                if (!same) {
                    if (failures < 5) {
                        UNSCOPED_INFO(std::hexfloat << pairs[i].first << " / " << pairs[i].second
                                                    << ": got " << got << ", expected " << want);
                    }
                    ++failures;
                }
            }
            CHECK(failures == 0);
        }
    });
}

TEST_CASE("the GPU masked stretch measures, refuses and leaves images as the CPU does",
          "[masked_stretch][gpu]") {
    const Process& stretch = process("masked_stretch");
    on_each_float64_way([&](GpuDevice& device) {
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            CAPTURE(channels);
            Image sky = sky_image(41, 27, channels, 0.002F, 0.0004F, 130);
            starbench::test::add_special_values(sky, 7);
            for (const char* protect_by : {"mean", "brightest"}) {
                for (const char* area : {"whole", "rectangle"}) {
                    ParameterSet parameters = stretch.default_parameters();
                    parameters.set_from_text("protect_by", protect_by);
                    parameters.set_from_text("background_area", area);
                    parameters.set("area_left", std::int64_t{6});
                    parameters.set("area_top", std::int64_t{4});
                    parameters.set("area_width", std::int64_t{20});
                    CAPTURE(protect_by, area);
                    // One tile, and tiles whose seams cross the image.
                    for (const std::size_t limit :
                         {std::size_t{0}, std::size_t{41 * 4}, std::size_t{11}}) {
                        CAPTURE(limit);
                        check_exact(stretch, sky, parameters, device, limit);
                    }
                }
            }
            // A sky above Ceiling, with some or none of its samples below it, is refused with the
            // same message; a sky above the target, as after a stretch, is left as it is.
            const ParameterSet defaults = stretch.default_parameters();
            for (const auto& [level, noise] :
                 {std::pair{0.075F, 0.01F}, std::pair{0.075F, 0.002F}, std::pair{0.3F, 0.01F}}) {
                CAPTURE(level, noise);
                check_exact(stretch, sky_image(23, 19, channels, level, noise, 131), defaults,
                            device);
            }
        }
    });
}

TEST_CASE("the GPU masked stretch says when it computed few values on the CPU",
          "[masked_stretch][gpu]") {
    const Process& stretch = process("masked_stretch");
    ParameterSet parameters = stretch.default_parameters();
    parameters.set("steps", std::int64_t{100});
    on_each_device([&](GpuDevice& device) {
        for (const bool few : {false, true}) {
            // Samples in steps of 1 / 65535, or each a value of its own.
            Image sky = sky_image(127, 101, 1, 0.002F, 0.0004F, 132);
            for (float& sample : sky.samples()) {
                sample = few ? std::round(sample * 65535.0F) / 65535.0F : sample;
            }
            for (const auto accuracy :
                 {starbench::GpuAccuracy::reference, starbench::GpuAccuracy::fast}) {
                CAPTURE(few, accuracy == starbench::GpuAccuracy::fast);
                Image image = sky;
                ExecutionContext context = on_device(device, 0);
                context.gpu.accuracy = accuracy;
                starbench::GpuUse use;
                context.gpu.use = &use;
                stretch.apply(image, parameters, context);
                CHECK(use.processor.load() == few);
            }
        }
    });
}

TEST_CASE("the GPU masked stretch gives the CPU's bits on a device without 64-bit floats",
          "[masked_stretch][gpu]") {
    const Process& stretch = process("masked_stretch");
    const std::size_t index = starbench::test::device_under_test();
    const starbench::test::ValidationMessages validation;
    {
        starbench::GpuDeviceOptions options = validation.options();
        options.float64 = false;
        GpuDevice device = starbench::open_gpu_device(index, options);
        CHECK_FALSE(device.info().float64);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            Image image = sky_image(23, 17, channels, 0.002F, 0.0004F, 140);
            starbench::test::add_special_values(image, 8);
            for (const char* protect_by : {"mean", "brightest"}) {
                ParameterSet parameters = stretch.default_parameters();
                parameters.set_from_text("protect_by", protect_by);
                parameters.set("steps", std::int64_t{30});
                CAPTURE(channels, protect_by);
                check_exact(stretch, image, parameters, device);
                check_exact(stretch, image, parameters, device, 9);
            }
        }
        check_passes(device);
        // Only the kernel in the integer arithmetic of the prelude was compiled.
        CHECK(device.compiled_kernel_count() == 1);
    }
    validation.check_none();
}

// --- convolution -------------------------------------------------------------------------------

namespace {

/// Convolution with a matrix, Keep brightness and Result.
ParameterSet convolution_matrix(const Process& convolution, const std::string& text,
                                bool keep_brightness = true,
                                const std::string& result = "as_computed") {
    ParameterSet parameters = convolution.default_parameters();
    parameters.set("kernel", std::string("matrix"));
    parameters.set("matrix", text);
    parameters.set("keep_brightness", keep_brightness);
    parameters.set("result", result);
    return parameters;
}

/// Convolution with a shape.
ParameterSet convolution_shape(const Process& convolution, double radius, double shape,
                               double aspect_ratio, double rotation, bool keep_brightness = true) {
    ParameterSet parameters = convolution.default_parameters();
    parameters.set("radius", radius);
    parameters.set("shape", shape);
    parameters.set("aspect_ratio", aspect_ratio);
    parameters.set("rotation", rotation);
    parameters.set("keep_brightness", keep_brightness);
    return parameters;
}

/// Convolution with the kernel image of that name.
ParameterSet convolution_image(const Process& convolution, const std::string& name,
                               bool keep_brightness = true,
                               const std::string& result = "as_computed") {
    ParameterSet parameters = convolution.default_parameters();
    parameters.set("kernel", std::string("image"));
    parameters.set("kernel_image", name);
    parameters.set("keep_brightness", keep_brightness);
    parameters.set("result", result);
    return parameters;
}

/// A context that gives the kernel images by their names; they must outlive it.
void give_images(ExecutionContext& context,
                 const std::vector<std::pair<std::string, Image>>& images) {
    context.images = [&images](std::string_view wanted) -> std::shared_ptr<const Image> {
        for (const auto& [name, image] : images) {
            if (name == wanted) {
                return {&image, [](const Image* /*image*/) {}};
            }
        }
        return nullptr;
    };
}

/// A matrix of rows x columns weights from a seed, as text: integers and decimals, with negative
/// ones where asked, never all 0 and never summing to about 0 unless the weights do so by chance.
std::string random_matrix(std::size_t rows, std::size_t columns, bool negative, unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_int_distribution<int> whole(negative ? -9 : 0, 9);
    std::ostringstream text;
    for (std::size_t r = 0; r < rows; ++r) {
        for (std::size_t c = 0; c < columns; ++c) {
            const int value = whole(generator);
            text << (c == 0 ? "" : " ");
            if (generator() % 3 == 0) {
                text << value << ".375";
            } else {
                text << value;
            }
        }
        text << (r + 1 < rows ? "\n" : "");
    }
    return text.str();
}

/// A star of width x height samples with a sky around it, for kernel images, of the given
/// channels: each channel a little wider than the one before, off centre.
Image star_kernel(std::size_t width, std::size_t height, std::size_t channels, unsigned seed) {
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> noise(0.0F, 0.002F);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const double sigma = 0.8 + 0.3 * static_cast<double>(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double dx = static_cast<double>(x) - 0.45 * static_cast<double>(width);
                const double dy = static_cast<double>(y) - 0.55 * static_cast<double>(height);
                image.at(x, y, c) = static_cast<float>(0.01 + std::exp(-(dx * dx + dy * dy) /
                                                                       (2 * sigma * sigma))) +
                                    noise(generator);
            }
        }
    }
    return image;
}

/// The settings of the bit-equality tests of convolution: the matrices, shapes and kernel images
/// that go the direct way, each with a name for the messages and the largest reach of its kernel.
struct ConvolutionCase {
    std::string name;
    ParameterSet parameters;
    std::size_t reach = 0;
    /// The channels the case needs: 0 for any, 3 for a kernel image of three channels.
    std::size_t channels = 0;
};

std::vector<ConvolutionCase> convolution_cases(const Process& convolution) {
    std::vector<ConvolutionCase> cases;
    // reach is given for the kernel images, at least as far as they reach; the others say it.
    const auto add = [&](std::string name, ParameterSet parameters, std::size_t reach,
                         std::size_t channels = 0) {
        if (parameters.choice("kernel") != "image") {
            const starbench::ConvolutionKernel kernel = starbench::convolution_kernel(parameters);
            reach = std::max({kernel.centre_x, kernel.width - 1 - kernel.centre_x, kernel.centre_y,
                              kernel.height - 1 - kernel.centre_y});
        }
        cases.push_back(ConvolutionCase{.name = std::move(name),
                                        .parameters = std::move(parameters),
                                        .reach = reach,
                                        .channels = channels});
    };
    // Matrices: 1 x 1, 3 x 3, 5 x 7 and 15 x 15, with and without negative weights, symmetric and
    // not, with Keep brightness on and off and every Result.
    const std::string binomial = "1 2 1\n2 4 2\n1 2 1";
    const std::string sharpen = "0 -1 0\n-1 5 -1\n0 -1 0";
    const std::string laplacian = "1 1 1\n1 -8 1\n1 1 1";
    const std::string asymmetric = random_matrix(5, 7, false, 3);
    const std::string asymmetric_negative = random_matrix(5, 7, true, 4);
    const std::string wide = random_matrix(15, 15, false, 5);
    const std::string wide_negative = random_matrix(15, 15, true, 6);
    for (const bool keep : {true, false}) {
        for (const char* result : {"as_computed", "absolute", "rescaled"}) {
            const std::string suffix = std::string(keep ? ", keep" : ", as given") + ", " + result;
            add("1 x 1" + suffix, convolution_matrix(convolution, "-2.5", keep, result), 0);
            add("binomial" + suffix, convolution_matrix(convolution, binomial, keep, result), 0);
            add("sharpen" + suffix, convolution_matrix(convolution, sharpen, keep, result), 0);
            add("laplacian" + suffix, convolution_matrix(convolution, laplacian, keep, result), 0);
            add("5 x 7" + suffix, convolution_matrix(convolution, asymmetric, keep, result), 0);
            add("5 x 7 negative" + suffix,
                convolution_matrix(convolution, asymmetric_negative, keep, result), 0);
        }
        add(std::string("15 x 15") + (keep ? ", keep" : ""),
            convolution_matrix(convolution, wide, keep), 0);
        add(std::string("15 x 15 negative") + (keep ? ", keep" : ""),
            convolution_matrix(convolution, wide_negative, keep, "rescaled"), 0);
        // Shapes that go the direct way: an ellipse turned, Shape below and above 2, and the
        // separable Gaussian.
        add(std::string("ellipse") + (keep ? ", keep" : ""),
            convolution_shape(convolution, 1.6, 2.0, 0.45, 33.0, keep), 0);
        add(std::string("shape 1.3") + (keep ? ", keep" : ""),
            convolution_shape(convolution, 0.6, 1.3, 1.0, 0.0, keep), 0);
        add(std::string("shape 4.5") + (keep ? ", keep" : ""),
            convolution_shape(convolution, 2.3, 4.5, 0.7, 120.0, keep), 0);
        add(std::string("separable") + (keep ? ", keep" : ""),
            convolution_shape(convolution, 1.4, 2.0, 1.0, 50.0, keep), 0);
        // Kernel images of one and three channels.
        add(std::string("kernel image") + (keep ? ", keep" : ""),
            convolution_image(convolution, "star", keep, keep ? "as_computed" : "rescaled"), 7);
        add(std::string("kernel image of three channels") + (keep ? ", keep" : ""),
            convolution_image(convolution, "colour star", keep, keep ? "absolute" : "as_computed"),
            8, 3);
    }
    return cases;
}

/// The kernel images of convolution_cases.
std::vector<std::pair<std::string, Image>> convolution_kernel_images() {
    std::vector<std::pair<std::string, Image>> images;
    images.emplace_back("star", star_kernel(8, 7, 1, 1));
    images.emplace_back("colour star", star_kernel(7, 9, 3, 2));
    return images;
}

/// Images for the convolution: those of the smoothing (a single pixel, lines, images smaller
/// than the kernel, channels with and without special values, a channel without any finite
/// sample, random bits) and images of two and four channels.
std::vector<Image> convolution_images() {
    std::vector<Image> images = smoothing_images();
    images.push_back(adversarial_image(13, 11, 4, 31));
    Image two = smooth_image(19, 6, 2, 32);
    two.plane(1)[7] = -0.0F;
    two.plane(1)[8] = std::numeric_limits<float>::infinity();
    images.push_back(two);
    return images;
}

/// Whether a run of the process on the device computed there (tile runs counted) and nowhere
/// else, with the results of the CPU bit for bit for each tile limit.
void check_convolution(const Process& convolution, const Image& image,
                       const ParameterSet& parameters,
                       const std::vector<std::pair<std::string, Image>>& kernel_images,
                       GpuDevice& device, std::span<const std::size_t> limits, bool on_the_device) {
    Image cpu = image;
    ExecutionContext on_cpu;
    give_images(on_cpu, kernel_images);
    convolution.apply(cpu, parameters, on_cpu);
    for (const std::size_t limit : limits) {
        CAPTURE(limit);
        Image gpu = image;
        ExecutionContext context = on_device(device, limit);
        give_images(context, kernel_images);
        starbench::GpuUse use;
        context.gpu.use = &use;
        starbench::detail::TileRunTimes times;
        starbench::detail::measure_tile_runs(&times);
        convolution.apply(gpu, parameters, context);
        starbench::detail::measure_tile_runs(nullptr);
        CHECK((times.runs > 0) == on_the_device);
        CHECK(use.device.load() == on_the_device);
        CHECK(use.processor.load() == !on_the_device);
        CHECK(differences(cpu, gpu) == 0);
    }
}

/// The bit-equality runs of the convolution cases whose names start with one of the prefixes,
/// on every device in every way: every tiling for the cases without Result, one tile and the
/// smallest for the others (Result is applied to the whole image after the tiles). The cases are
/// split over several test cases to keep each within the time limit of a test.
void check_convolution_cases(std::initializer_list<std::string_view> prefixes) {
    const Process& convolution = process("convolution");
    std::vector<ConvolutionCase> cases;
    for (ConvolutionCase& item : convolution_cases(convolution)) {
        if (std::any_of(prefixes.begin(), prefixes.end(), [&](std::string_view prefix) {
                return std::string_view(item.name).starts_with(prefix);
            })) {
            cases.push_back(std::move(item));
        }
    }
    REQUIRE_FALSE(cases.empty());
    const std::vector<Image> images = convolution_images();
    const auto kernel_images = convolution_kernel_images();
    on_each_float64_way([&](GpuDevice& device) {
        std::size_t runs = 0;
        for (const ConvolutionCase& item : cases) {
            for (const Image& image : images) {
                if (item.channels != 0 && item.channels != image.channels()) {
                    continue;
                }
                CAPTURE(item.name, image.width(), image.height(), image.channels());
                std::vector<std::size_t> limits =
                    tile_limits(image.width(), image.height(), item.reach);
                if (item.parameters.choice("kernel") != "shape" &&
                    item.parameters.choice("result") != "as_computed") {
                    limits = {0, limits.back()};
                }
                check_convolution(convolution, image, item.parameters, kernel_images, device,
                                  limits, true);
                runs += limits.size();
            }
        }
        WARN(runs << " runs of the convolution gave the CPU's bits");
    });
}

} // namespace

TEST_CASE("the GPU convolution gives the CPU's bits for small matrices at the borders, around "
          "special values and for every tiling",
          "[convolution][gpu]") {
    check_convolution_cases({"1 x 1", "binomial", "sharpen", "laplacian"});
}

TEST_CASE("the GPU convolution gives the CPU's bits for matrices of 5 x 7 and 15 x 15 at the "
          "borders, around special values and for every tiling",
          "[convolution][gpu]") {
    check_convolution_cases({"5 x 7", "15 x 15"});
}

TEST_CASE("the GPU convolution gives the CPU's bits for shapes and kernel images at the borders, "
          "around special values and for every tiling",
          "[convolution][gpu]") {
    check_convolution_cases({"ellipse", "shape", "separable", "kernel image"});
}

TEST_CASE("the GPU convolution leaves to the CPU what the CPU computes by Fourier transform",
          "[convolution][gpu]") {
    // The CPU chooses its way from the kernel, the size and the samples, and the two ways give
    // different bits; the device sums directly, so a run there gives the CPU's bits only where
    // the CPU sums directly, and computes everything else on the CPU.
    const Process& convolution = process("convolution");
    using starbench::detail::convolution_way;
    using starbench::detail::ConvolutionWay;
    using starbench::detail::PlaneSize;
    const std::vector<std::pair<std::string, Image>> none;
    // A dense 15 x 15 matrix on an image whose samples fill one range of magnitudes: tiled on the
    // CPU; with samples spread over six ranges (and on a small image) the same kernel is summed
    // directly, on the device.
    std::string dense;
    for (std::size_t r = 0; r < 15; ++r) {
        for (std::size_t c = 0; c < 15; ++c) {
            dense += std::to_string(1 + (r * 15 + c) % 7) + (c + 1 < 15 ? " " : "");
        }
        dense += r + 1 < 15 ? "\n" : "";
    }
    const ParameterSet matrix = convolution_matrix(convolution, dense);
    starbench::detail::Kernel2d kernel;
    {
        const starbench::ConvolutionKernel public_kernel = starbench::convolution_kernel(matrix);
        kernel.width = public_kernel.width;
        kernel.height = public_kernel.height;
        kernel.centre_x = public_kernel.centre_x;
        kernel.centre_y = public_kernel.centre_y;
        kernel.weights = public_kernel.weights;
    }
    REQUIRE(starbench::detail::nonzero_tap_count(kernel) == 225);
    // Tiles of 128 x 128 hold 114 x 114 results: 8 x 7 of them cover the image exactly.
    Image narrow(912, 798, 1);
    Image spread(912, 798, 1);
    std::mt19937 generator(71);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    for (std::size_t i = 0; i < narrow.sample_count(); ++i) {
        narrow.samples()[i] = 0.5F + 0.4F * unit(generator);
        spread.samples()[i] = std::exp2(-36.0F * unit(generator));
    }
    starbench::test::add_special_values(narrow, 72);
    const PlaneSize size{.width = 912, .height = 798};
    REQUIRE(starbench::detail::dense_magnitude_ranges(narrow.plane(0), ExecutionContext{}) == 1);
    REQUIRE(convolution_way(kernel, size, 1) == ConvolutionWay::tiled);
    const std::size_t ranges =
        starbench::detail::dense_magnitude_ranges(spread.plane(0), ExecutionContext{});
    REQUIRE(convolution_way(kernel, size, ranges) == ConvolutionWay::direct);
    // A shape whose kernel has more taps than the device sums: on the CPU even where the CPU
    // sums directly (a small image).
    const ParameterSet wide_shape = convolution_shape(convolution, 9.0, 2.0, 0.9, 10.0);
    REQUIRE(starbench::convolution_kernel(wide_shape).weights.size() >
            starbench::detail::largest_device_taps);
    Image small = smooth_image(9, 7, 2, 73);
    starbench::test::add_special_values(small, 74);
    // The separable Gaussian beyond radius 100: on the CPU, as Gaussian Blur.
    const ParameterSet wide_gaussian = convolution_shape(convolution, 101.0, 2.0, 1.0, 0.0);
    CHECK_FALSE(convolution.computes_on_gpu(wide_gaussian));
    CHECK(convolution.computes_on_gpu(convolution_shape(convolution, 100.0, 2.0, 1.0, 0.0)));
    CHECK(convolution.computes_on_gpu(matrix));
    CHECK(convolution.computes_on_gpu(wide_shape));
    CHECK(convolution.computes_on_gpu(convolution_image(convolution, "star")));
    const std::vector<std::size_t> one_tile{0};
    on_each_device([&](GpuDevice& device) {
        check_convolution(convolution, narrow, matrix, none, device, one_tile, false);
        check_convolution(convolution, spread, matrix, none, device, one_tile, true);
        check_convolution(convolution, small, wide_shape, none, device, one_tile, false);
        check_convolution(convolution, small, wide_gaussian, none, device, one_tile, false);
        check_convolution(convolution, small, matrix, none, device, one_tile, true);
    });
}

TEST_CASE("the GPU convolution computes only where every kernel's way gives the CPU's bits",
          "[convolution][gpu]") {
    // A kernel image of two channels: a single weight at the centre, which the CPU sums directly
    // on any image, and 31 x 31 ones, which it transforms on this image. Each kernel takes its own
    // way on the CPU, so the device would give the CPU's bits for one channel only: the run is
    // the CPU's. With a small second kernel both are summed directly, on the device.
    const Process& convolution = process("convolution");
    const Image image = smooth_image(400, 300, 2, 81);
    ParameterSet parameters = convolution_image(convolution, "weights", true);
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    for (const std::size_t impulse : {std::size_t{0}, std::size_t{1}}) {
        CAPTURE(impulse);
        Image dense_kernel(31, 31, 2);
        dense_kernel.at(15, 15, impulse) = 1.0F;
        std::fill(dense_kernel.plane(1 - impulse).begin(), dense_kernel.plane(1 - impulse).end(),
                  1.0F);
        Image small_kernel(31, 31, 2);
        small_kernel.at(15, 15, impulse) = 1.0F;
        for (std::size_t y = 14; y <= 16; ++y) {
            for (std::size_t x = 14; x <= 16; ++x) {
                small_kernel.at(x, y, 1 - impulse) = 1.0F;
            }
        }
        const std::vector<std::pair<std::string, Image>> dense{{"weights", dense_kernel}};
        const std::vector<std::pair<std::string, Image>> small{{"weights", small_kernel}};
        const std::vector<std::size_t> one_tile{0};
        on_each_device([&](GpuDevice& device) {
            check_convolution(convolution, image, parameters, dense, device, one_tile, false);
            check_convolution(convolution, image, parameters, small, device, one_tile, true);
        });
    }
}

TEST_CASE("the GPU convolution takes a kernel without a weight other than 0",
          "[convolution][gpu]") {
    // A flat kernel image less the median of its border leaves weights of 0 only; the CPU gives
    // 0 for every finite sample, and the device the same bits, also for one flat channel of a
    // kernel image of three channels.
    const Process& convolution = process("convolution");
    Image flat(3, 3, 1);
    std::fill(flat.samples().begin(), flat.samples().end(), 0.4F);
    Image colour = star_kernel(7, 9, 3, 2);
    std::fill(colour.plane(1).begin(), colour.plane(1).end(), 0.3F);
    const std::vector<std::pair<std::string, Image>> kernel_images{{"flat", flat},
                                                                   {"colour", colour}};
    ParameterSet parameters = convolution_image(convolution, "flat", false);
    parameters.set("kernel_centre", std::string("image_centre"));
    ParameterSet three = convolution_image(convolution, "colour", false);
    Image image = smooth_image(40, 30, 3, 82);
    starbench::test::add_special_values(image, 83);
    on_each_float64_way([&](GpuDevice& device) {
        const std::vector<std::size_t> limits{0, 300};
        check_convolution(convolution, image, parameters, kernel_images, device, limits, true);
        check_convolution(convolution, image, three, kernel_images, device, limits, true);
    });
    Image zero = image;
    ExecutionContext context;
    give_images(context, kernel_images);
    convolution.apply(zero, parameters, context);
    for (std::size_t i = 0; i < zero.sample_count(); ++i) {
        if (std::isfinite(image.samples()[i])) {
            REQUIRE(zero.samples()[i] == 0.0F);
        }
    }
}

TEST_CASE("the GPU convolution adds in the CPU's order and mirrors as it does",
          "[convolution][gpu]") {
    // 1 1 1 on 2^60, -2^60 and 1 (in the order of the taps) gives 1 only in that order; a tap
    // three to the right on a row of three is mirrored twice, a b c giving b a b.
    const Process& convolution = process("convolution");
    Image row(3, 1, 1);
    row.at(0, 0) = 1.0F;
    row.at(1, 0) = -0x1p60F;
    row.at(2, 0) = 0x1p60F;
    Image abc(3, 1, 1);
    abc.at(0, 0) = 0.25F;
    abc.at(1, 0) = 0.5F;
    abc.at(2, 0) = 0.75F;
    const ParameterSet sums = convolution_matrix(convolution, "1 1 1", false);
    const ParameterSet far = convolution_matrix(convolution, "1 0 0 0 0 0 0");
    const std::vector<std::pair<std::string, Image>> none;
    const std::vector<std::size_t> one_tile{0};
    on_each_float64_way([&](GpuDevice& device) {
        check_convolution(convolution, row, sums, none, device, one_tile, true);
        check_convolution(convolution, abc, far, none, device, one_tile, true);
        Image summed = row;
        convolution.apply(summed, sums, on_device(device));
        CHECK(summed.at(1, 0) == 1.0F);
        Image mirrored = abc;
        convolution.apply(mirrored, far, on_device(device));
        CHECK(mirrored.at(0, 0) == 0.5F);
        CHECK(mirrored.at(1, 0) == 0.25F);
        CHECK(mirrored.at(2, 0) == 0.5F);
    });
}

TEST_CASE("the GPU convolution reports its progress and can be cancelled", "[convolution][gpu]") {
    const Process& convolution = process("convolution");
    const auto kernel_images = convolution_kernel_images();
    on_each_device([&](GpuDevice& device) {
        Image original = smooth_image(90, 70, 3, 75);
        starbench::test::add_special_values(original, 76);
        for (const ParameterSet& parameters :
             {convolution_matrix(convolution, "0 -1 0\n-1 5 -1\n0 -1 0", true, "rescaled"),
              convolution_shape(convolution, 1.5, 2.0, 1.0, 0.0, false),
              convolution_image(convolution, "colour star")}) {
            CAPTURE(parameters.choice("kernel"));
            std::vector<double> fractions;
            ExecutionContext watched = on_device(device, 900);
            give_images(watched, kernel_images);
            watched.progress = [&](double fraction) { fractions.push_back(fraction); };
            Image image = original;
            convolution.apply(image, parameters, watched);
            REQUIRE(fractions.size() > 3);
            CHECK(fractions.front() >= 0.0);
            CHECK(fractions.back() == 1.0);
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            // Cancelled before the start and at every report before the end, the image stays.
            std::vector<double> points{-1.0};
            std::copy_if(fractions.begin(), fractions.end(), std::back_inserter(points),
                         [](double fraction) { return fraction < 1.0; });
            for (const double at : points) {
                CAPTURE(at);
                std::atomic<bool> cancel{at < 0.0};
                ExecutionContext context = on_device(device, 900);
                give_images(context, kernel_images);
                context.cancel = &cancel;
                context.progress = [&](double fraction) {
                    if (fraction >= at && fraction < 1.0) {
                        cancel = true;
                    }
                };
                Image cancelled = original;
                CHECK_THROWS_AS(convolution.apply(cancelled, parameters, context),
                                starbench::ProcessCancelled);
                CHECK(starbench::test::identical(cancelled, original));
            }
        }
    });
}

TEST_CASE("the GPU convolution refuses tiles too small for its kernel's reach",
          "[convolution][gpu]") {
    const Process& convolution = process("convolution");
    on_each_device([&](GpuDevice& device) {
        const Image image = smooth_image(40, 30, 2, 77);
        // A 5 x 7 kernel reaches 3 pixels: tiles need at least 7 x 7 pixels.
        const ParameterSet parameters =
            convolution_matrix(convolution, random_matrix(5, 7, true, 78));
        Image gpu = image;
        CHECK_THROWS_MATCHES(convolution.apply(gpu, parameters, on_device(device, 7 * 7 - 1)),
                             GpuError,
                             Catch::Matchers::MessageMatches(
                                 ContainsSubstring("needs 3 pixels of the image on every side")));
        CHECK(starbench::test::identical(gpu, image));
        check_exact(convolution, image, parameters, device, 7 * 7);
    });
}
