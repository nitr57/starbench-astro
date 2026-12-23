// SPDX-License-Identifier: GPL-3.0-or-later

// The fast GPU variants of the processes for previews (ProcessDeclaration::fast_gpu, chosen with
// GpuAccuracy::fast), against the CPU reference: synthetic images from 0 to 1 that look like
// astronomical images (a background with a gradient, noise, stars, saturated cores), with and
// without NaN and infinite samples, at sizes that put the borders close to every pixel (down to
// one pixel), with default, example and extreme parameters, and with tiles small enough that
// the edges of the tiles cross the image. A fast result must agree with the CPU result by the
// rule of FastGpuImplementation, and must not depend on the tiling. The variant is used only
// when it is asked for. The tests run on every usable device with validation (test_support.h).

#include "test_support.h"

#include "gpu/tiled_kernel.h"
#include "multiscale/convolution_2d.h"
#include "processes/convolution_gpu.h"
#include "processes/convolution_kernel.h"
#include "processes/gaussian_smoothing.h"
#include "processes/unsharp_mask_gpu.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::GpuAccuracy;
using starbench::GpuDevice;
using starbench::GpuError;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::on_each_device;

namespace {

ExecutionContext on_device(GpuDevice& device, GpuAccuracy accuracy,
                           std::size_t max_tile_pixels = 0) {
    ExecutionContext context;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_tile_pixels;
    context.gpu.accuracy = accuracy;
    return context;
}

/// An image from 0 to 1 that looks like an astronomical one: a background of 0.05 to 0.15 with a
/// gradient, Gaussian noise of 0.01, stars of every brightness (some saturated at 1) and, with
/// special, NaN samples along the left border and scattered, and a few infinite samples. In
/// three channels the stars have different colours.
Image sky_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                bool special) {
    Image image(width, height, channels);
    std::mt19937 random(seed);
    std::normal_distribution<float> noise(0.0F, 0.01F);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    struct Star {
        float x;
        float y;
        float peak;
        float width;
    };
    std::vector<Star> stars;
    const std::size_t count = 3 + width * height / 2000;
    for (std::size_t i = 0; i < count; ++i) {
        stars.push_back(Star{.x = unit(random) * static_cast<float>(width),
                             .y = unit(random) * static_cast<float>(height),
                             .peak = std::pow(unit(random), 3.0F) * 1.5F,
                             .width = 0.7F + 2.5F * unit(random)});
    }
    for (std::size_t c = 0; c < channels; ++c) {
        const auto plane = image.plane(c);
        const float tint = 0.8F + 0.2F * static_cast<float>(c);
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                float value = 0.05F + 0.1F * static_cast<float>(x) /
                                          static_cast<float>(std::max<std::size_t>(width, 2) - 1);
                value += noise(random);
                for (const Star& star : stars) {
                    const float dx = static_cast<float>(x) - star.x;
                    const float dy = static_cast<float>(y) - star.y;
                    const float d2 = dx * dx + dy * dy;
                    if (d2 < 100.0F * star.width * star.width) {
                        value +=
                            tint * star.peak * std::exp(-d2 / (2.0F * star.width * star.width));
                    }
                }
                plane[y * width + x] = std::clamp(value, 0.0F, 1.0F);
            }
        }
    }
    if (special) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float infinity = std::numeric_limits<float>::infinity();
        for (std::size_t c = 0; c < channels; ++c) {
            const auto plane = image.plane(c);
            // A border without values, as registration leaves it.
            for (std::size_t y = 0; y < height; ++y) {
                plane[y * width] = nan;
            }
            for (std::size_t i = 97 + 13 * c; i < plane.size(); i += 991) {
                plane[i] = nan;
            }
            if (plane.size() > 50) {
                plane[plane.size() / 2 + c] = c % 2 == 0 ? infinity : -infinity;
            }
        }
    }
    return image;
}

/// The processes with a fast variant.
std::vector<const Process*> fast_processes() {
    std::vector<const Process*> result;
    for (const Process* process : starbench::test::builtin_processes()) {
        if (process->declaration().fast_gpu) {
            result.push_back(process);
        }
    }
    return result;
}

/// Default, example and extreme parameter sets of a process, as assignments.
std::vector<std::vector<std::pair<std::string, std::string>>>
parameter_variants(std::string_view identifier) {
    using Set = std::vector<std::pair<std::string, std::string>>;
    std::vector<Set> sets{Set{}};
    if (identifier == "colour_balance") {
        sets.push_back({{"red", "1.5"}, {"blue", "0.7"}});
        sets.push_back({{"red", "4"}, {"green", "0.01"}, {"keep_brightness", "true"}});
        // Beyond the fast kernel's bound: computed exactly.
        sets.push_back({{"red", "100"}, {"green", "0.01"}});
    } else if (identifier == "neutral_background") {
        sets.push_back({{"correction", "scale"}});
        sets.push_back({{"target", "darkest"}, {"tolerance", "1"}});
    } else if (identifier == "curves") {
        // Monotone named, the default these sets were written for; then Akima, the default now.
        for (const char* shape : {"monotone", "akima"}) {
            const std::pair<std::string, std::string> joined{"interpolation", shape};
            sets.push_back({{"points", "0,0; 0.25,0.18; 0.75,0.82; 1,1"}, joined});
            sets.push_back({{"points", "0,0; 0.4,0.5; 1,1"}, joined});
            sets.push_back({{"points", "0.05,0; 0.3,0.9; 1,1"}, joined});
            sets.push_back({{"points", "0,0; 0.5,0.49; 0.51,0.9; 1,1"}, joined});
            sets.push_back(
                {{"points", "0,0; 0.25,0.18; 0.75,0.82; 1,1"}, {"acts_on", "luminance"}, joined});
            sets.push_back(
                {{"points", "0,0; 0.25,0.18; 0.75,0.82; 1,1"}, {"acts_on", "red"}, joined});
            sets.push_back({{"points", "0,0; 0.4,0.5; 1,1"}, {"acts_on", "lightness"}, joined});
            sets.push_back({{"points", "0,0; 0.2,0.35; 1,1"}, {"acts_on", "chroma"}, joined});
        }
        // Several curves: of the channels, RGB and the luminance on the GPU, curve by curve;
        // with a curve of the colour on the CPU.
        sets.push_back({{"points", "0,0; 0.4,0.5; 1,1"},
                        {"points_red", "0,0; 0.5,0.45; 1,1"},
                        {"points_luminance", "0,0; 0.25,0.18; 0.75,0.82; 1,1"}});
        sets.push_back({{"points_blue", "0,0.02; 0.5,0.55; 1,1"},
                        {"points_relative_chroma", "0,0; 0.2,0.35; 1,1"},
                        {"points_hue", "0,0; 0.33,0.4; 1,1"}});
        // Akima's curve, with swings beyond the points that are cut at 0 and 1, and with the
        // steepest secant the fast kernel takes (8) and a steeper one.
        sets.push_back(
            {{"points", "0,0; 0.3,0.25; 0.5,0.8; 0.7,0.6; 1,0.9"}, {"interpolation", "akima"}});
        sets.push_back(
            {{"points", "0,0; 0.3,0.6; 0.5,1; 0.6,0.95; 1,0.3"}, {"interpolation", "akima"}});
        sets.push_back({{"points", "0,0.1; 0.45,0.2; 0.55,1; 0.8,0.4; 0.9,0.6; 1,0"},
                        {"interpolation", "akima"}});
        sets.push_back({{"points", "0,0; 0.5,0.49; 0.51,0.9; 1,1"}, {"interpolation", "akima"}});
        // The cubic spline and the straight lines: within the bounds of the fast kernel, beyond
        // them (close points make the spline steep) and with every target of colour.
        sets.push_back(
            {{"points", "0,0; 0.3,0.25; 0.5,0.8; 0.7,0.6; 1,0.9"}, {"interpolation", "spline"}});
        sets.push_back(
            {{"points", "0,0; 0.3,0.6; 0.5,1; 0.6,0.95; 1,0.3"}, {"interpolation", "spline"}});
        sets.push_back({{"points", "0,0; 0.5,0.49; 0.51,0.9; 1,1"}, {"interpolation", "spline"}});
        sets.push_back({{"points", "0,0.1; 0.45,0.2; 0.55,1; 0.8,0.4; 0.9,0.6; 1,0"},
                        {"interpolation", "linear"}});
        sets.push_back({{"points", "0,0; 0.5,0.49; 0.51,0.9; 1,1"}, {"interpolation", "linear"}});
        sets.push_back({{"points", "0,0; 0.5,0.56; 1,1"}, {"acts_on", "lab_a"}});
        sets.push_back({{"points", "0,0; 0.5,0.45; 1,1"}, {"acts_on", "lab_b"}});
        sets.push_back({{"points", "0,0; 0.3,0.4; 1,1"}, {"acts_on", "hue"}});
        sets.push_back({{"points", "0,0; 0.3,0.45; 1,1"}, {"acts_on", "saturation"}});
        // Limited to a range of tones: mixed in the fast kernel, after it by lightness, with
        // hard and soft edges and inverted.
        sets.push_back({{"points", "0,0; 0.25,0.18; 0.75,0.82; 1,1"},
                        {"range_lower", "0.2"},
                        {"range_upper", "0.6"}});
        sets.push_back({{"points", "0,0; 0.4,0.5; 1,1"},
                        {"acts_on", "luminance"},
                        {"range_lower", "0.3"},
                        {"range_upper", "0.3"},
                        {"range_softness", "0"},
                        {"range_source", "maximum"}});
        sets.push_back({{"points", "0,0.1; 0.5,0.7; 1,1"},
                        {"range_upper", "0.4"},
                        {"range_softness", "0.5"},
                        {"range_invert", "true"},
                        {"range_source", "lightness"}});
        sets.push_back({{"points", "0,0; 0.4,0.5; 1,1"},
                        {"points_red", "0,0; 0.5,0.45; 1,1"},
                        {"range_lower", "0.5"},
                        {"range_source", "saturation"}});
    } else if (identifier == "convolution") {
        // Matrices within the bound of the fast kernel, an edge filter with Absolute, and beyond
        // it (Keep brightness off, Rescaled) the exact kernel; shapes small and large, the
        // separable Gaussian with and without Keep brightness.
        const auto matrix = [](const char* text) {
            return Set{{"kernel", "matrix"}, {"matrix", text}};
        };
        sets.push_back(matrix("0 -1 0; -1 5 -1; 0 -1 0"));
        sets.push_back(matrix("1 1 1; 1 -8 1; 1 1 1"));
        Set sobel = matrix("-1 0 1; -2 0 2; -1 0 1");
        sobel.emplace_back("result", "absolute");
        sets.push_back(sobel);
        Set rescaled = matrix("-1 -2 -1; 0 0 0; 1 2 1");
        rescaled.emplace_back("result", "rescaled");
        sets.push_back(rescaled);
        Set given = matrix("1 4 6 4 1; 4 16 24 16 4; 6 24 36 24 6; 4 16 24 16 4; 1 4 6 4 1");
        given.emplace_back("keep_brightness", "false");
        sets.push_back(given);
        sets.push_back({{"radius", "3"}, {"aspect_ratio", "0.6"}, {"rotation", "30"}});
        sets.push_back({{"radius", "8"}, {"aspect_ratio", "0.6"}, {"rotation", "30"}});
        sets.push_back({{"radius", "1.5"}, {"shape", "0.8"}});
        sets.push_back({{"radius", "3"}});
        sets.push_back({{"radius", "0.4"}, {"keep_brightness", "false"}});
        sets.push_back({{"radius", "3"}, {"keep_brightness", "false"}});
    } else if (identifier == "gaussian_blur") {
        sets.push_back({{"radius", "0.3"}});
        sets.push_back({{"radius", "30"}});
        sets.push_back({{"radius", "100"}});
        // Computed on the CPU, through the Fourier transform.
        sets.push_back({{"radius", "1000"}});
    } else if (identifier == "unsharp_mask") {
        sets.push_back({{"radius", "50"}, {"amount", "5"}, {"threshold", "0"}});
        sets.push_back({{"radius", "0.3"}, {"amount", "0.05"}, {"threshold", "0.5"}});
        // The rules in the fast kernel, and beyond its bound in the exact one.
        sets.push_back({{"deringing", "1"}});
        sets.push_back({{"star_protection", "1"}, {"threshold", "0.01"}});
        sets.push_back({{"deringing", "1"}, {"star_protection", "1"}, {"amount", "1"}});
        sets.push_back({{"colour", "brightness"}});
        sets.push_back({{"colour", "brightness"}, {"amount", "3"}, {"radius", "4"}});
        sets.push_back({{"colour", "brightness"}, {"deringing", "1"}, {"star_protection", "1"}});
        sets.push_back({{"radius", "50"}, {"deringing", "1"}});
        sets.push_back({{"amount", "5"}, {"deringing", "1"}, {"star_protection", "1"}});
    } else if (identifier == "wavelet_noise_reduction") {
        sets.push_back({{"amount", "0.2"}, {"colour_strength", "0.5"}});
        sets.push_back({{"amount", "0.2"}, {"colour_strength", "1"}});
        sets.push_back({{"colour", "each_channel"}});
        sets.push_back({{"shrinkage", "hard"}, {"protection", "50"}});
        sets.push_back({{"colour", "each_channel"}, {"protection", "10"}, {"scales", "2"}});
        sets.push_back({{"scales", "6"},
                        {"strength", "10"},
                        {"amount", "1"},
                        {"falloff", "1"},
                        {"colour_strength", "4"}});
        sets.push_back({{"scales", "1"}, {"strength", "0.5"}, {"amount", "0.05"}});
    } else if (identifier == "masked_stretch") {
        // The sky of these images lies above the default Ceiling.
        sets = {Set{{"background_ceiling", "0.3"}},
                Set{{"background_ceiling", "0.3"}, {"steps", "1000"}},
                Set{{"background_ceiling", "0.3"}, {"steps", "500"}, {"protect_by", "brightest"}},
                Set{{"background_ceiling", "0.3"}, {"steps", "1"}, {"background_target", "0.5"}},
                Set{{"background_ceiling", "0.3"}, {"steps", "3"}, {"clipped_to_black", "0"}},
                Set{}};
    } else if (identifier == "wavelet_sharpening") {
        sets.push_back({{"colour", "brightness"}});
        // The largest sum of gains the variant covers, and beyond it (computed by the CPU).
        sets.push_back({{"scales", "5"}, {"amount", "4"}, {"falloff", "1"}});
        sets.push_back({{"scales", "5"}, {"amount", "5"}, {"falloff", "2"}});
        sets.push_back({{"scales", "1"}, {"deringing", "0"}, {"noise_threshold", "0"}});
        sets.push_back(
            {{"colour", "brightness"}, {"scales", "4"}, {"amount", "3"}, {"deringing", "0.5"}});
    }
    return sets;
}

ParameterSet parameters_of(const Process& process,
                           const std::vector<std::pair<std::string, std::string>>& assignments) {
    ParameterSet parameters = process.default_parameters();
    for (const auto& [identifier, value] : assignments) {
        parameters.set_from_text(identifier, value);
    }
    return parameters;
}

std::string describe(const std::vector<std::pair<std::string, std::string>>& assignments) {
    std::ostringstream text;
    for (const auto& [identifier, value] : assignments) {
        text << identifier << '=' << value << ' ';
    }
    return assignments.empty() ? std::string("defaults") : text.str();
}

/// Compares a fast result with the CPU result by the rule of FastGpuImplementation: NaN in the
/// same places, the same infinities, finite samples within the tolerance except at most the
/// allowed fraction.
struct Comparison {
    double largest = 0.0;
    std::size_t beyond = 0;
    std::size_t special_mismatches = 0;
};

Comparison compare(const Image& cpu, const Image& fast, double tolerance) {
    REQUIRE(cpu.width() == fast.width());
    REQUIRE(cpu.height() == fast.height());
    REQUIRE(cpu.channels() == fast.channels());
    Comparison result;
    for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
        const float a = cpu.samples()[i];
        const float b = fast.samples()[i];
        if (!std::isfinite(a) || !std::isfinite(b)) {
            if (!(std::isnan(a) && std::isnan(b)) && a != b) {
                ++result.special_mismatches;
            }
            continue;
        }
        const double difference = std::abs(static_cast<double>(a) - static_cast<double>(b));
        result.largest = std::max(result.largest, difference);
        if (!(difference <= tolerance)) {
            ++result.beyond;
        }
    }
    return result;
}

/// Whether the images agree bit for bit, any NaN matching any NaN.
bool same_samples(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const float x = a.samples()[i];
        const float y = b.samples()[i];
        if (std::isnan(x) ? !std::isnan(y)
                          : std::bit_cast<std::uint32_t>(x) != std::bit_cast<std::uint32_t>(y)) {
            return false;
        }
    }
    return true;
}

/// The fast convolution's rules for a run, channel by channel as convolution.cpp decides them:
/// for each channel the bound of the fast kernel against the CPU, or nothing where the run is
/// left to the exact way (Rescaled; a kernel beyond the tolerance or largest_device_taps; the
/// normalised convolution of a channel with samples without a value where the CPU transforms
/// its kernel or where the kernel has a weight other than 0 below
/// smallest_fast_normalised_weight).
std::optional<std::vector<double>>
fast_convolution_bounds(const ParameterSet& parameters,
                        const std::vector<starbench::detail::Kernel2d>& kernels,
                        const Image& input) {
    using starbench::detail::ConvolutionWay;
    const double tolerance = starbench::detail::fast_convolution_tolerance;
    if (parameters.choice("kernel") != "shape" && parameters.choice("result") == "rescaled") {
        return std::nullopt;
    }
    const starbench::detail::PlaneSize size{.width = input.width(), .height = input.height()};
    std::vector<double> bounds;
    for (std::size_t c = 0; c < input.channels(); ++c) {
        const std::size_t k = kernels.size() == 1 ? 0 : c;
        const starbench::detail::Kernel2d& kernel = kernels[k];
        const std::size_t taps = starbench::detail::nonzero_tap_count(kernel);
        std::size_t ranges = 1;
        for (std::size_t p = 0; p < input.channels(); ++p) {
            if (kernels.size() == 1 || p == c) {
                ranges = std::max(ranges, starbench::detail::dense_magnitude_ranges(
                                              input.plane(p), ExecutionContext{}));
            }
        }
        const bool tiled =
            taps > starbench::detail::taps_always_direct() &&
            starbench::detail::convolution_way(kernel, size, ranges) == ConvolutionWay::tiled;
        double magnitudes = 0.0;
        double smallest = std::numeric_limits<double>::infinity();
        for (const double w : kernel.weights) {
            magnitudes += std::abs(w);
            if (w != 0.0) {
                smallest = std::min(smallest, std::abs(w));
            }
        }
        const double bound = starbench::detail::fast_convolution_bound(taps, magnitudes, tiled);
        if (taps > starbench::detail::largest_device_taps || !(bound <= tolerance)) {
            return std::nullopt;
        }
        const auto plane = input.plane(c);
        const bool masked =
            !std::all_of(plane.begin(), plane.end(), [](float v) { return std::isfinite(v); });
        if (masked && !starbench::detail::has_negative_weight(kernel) &&
            (tiled || smallest < starbench::detail::smallest_fast_normalised_weight)) {
            return std::nullopt;
        }
        bounds.push_back(bound);
    }
    return bounds;
}

/// The largest difference of channel c of two images, and the samples of it beyond bound.
Comparison compare_channel(const Image& cpu, const Image& fast, std::size_t c, double bound) {
    Image a(cpu.width(), cpu.height(), 1);
    Image b(cpu.width(), cpu.height(), 1);
    std::copy(cpu.plane(c).begin(), cpu.plane(c).end(), a.plane(0).begin());
    std::copy(fast.plane(c).begin(), fast.plane(c).end(), b.plane(0).begin());
    return compare(a, b, bound);
}

} // namespace

TEST_CASE("fast GPU variants are declared with a tolerance", "[process][gpu][fast]") {
    const std::vector<std::string_view> expected{
        "colour_balance",    "convolution",        "curves",       "gaussian_blur",
        "masked_stretch",    "neutral_background", "unsharp_mask", "wavelet_noise_reduction",
        "wavelet_sharpening"};
    for (const std::string_view identifier : expected) {
        CAPTURE(identifier);
        const Process* process = starbench::find_process(identifier);
        REQUIRE(process != nullptr);
        REQUIRE(process->declaration().fast_gpu.has_value());
        const auto& fast = *process->declaration().fast_gpu;
        CHECK(fast.tolerance > 0.0);
        CHECK(fast.tolerance <= 2e-3);
        CHECK(fast.outlier_fraction >= 0.0);
        CHECK(fast.outlier_fraction <= 1e-3);
    }
    CHECK(fast_processes().size() == expected.size());
    // The filters over neighbourhoods are worth the copies to the device; the others are not.
    CHECK(starbench::find_process("gaussian_blur")->declaration().fast_gpu->outweighs_copying);
    CHECK(starbench::find_process("convolution")->declaration().fast_gpu->outweighs_copying);
    CHECK(starbench::find_process("wavelet_noise_reduction")
              ->declaration()
              .fast_gpu->outweighs_copying);
    CHECK_FALSE(
        starbench::find_process("colour_balance")->declaration().fast_gpu->outweighs_copying);
    // Only Masked Stretch lets a program keep the steps of its fast variant.
    for (const Process* process : fast_processes()) {
        CAPTURE(process->declaration().identifier);
        CHECK(process->declaration().fast_gpu->may_be_kept ==
              (process->declaration().identifier == "masked_stretch"));
    }
}

TEST_CASE("every fast GPU variant agrees with the CPU within its declared tolerance",
          "[process][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        for (const Process* process : fast_processes()) {
            const auto& fast = *process->declaration().fast_gpu;
            CAPTURE(process->declaration().identifier, fast.tolerance, fast.outlier_fraction);
            double largest = 0.0;
            std::size_t outliers = 0;
            std::size_t samples = 0;
            for (const auto& [width, height, channels, special] :
                 {std::tuple{613, 409, 3, false}, std::tuple{613, 409, 3, true},
                  std::tuple{331, 217, 1, true}, std::tuple{1, 1, 1, false},
                  std::tuple{1, 1, 3, false}, std::tuple{257, 3, 3, true},
                  std::tuple{3, 129, 1, false}, std::tuple{17, 31, 3, false}}) {
                CAPTURE(width, height, channels, special);
                const Image input =
                    sky_image(static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                              static_cast<std::size_t>(channels), 11, special);
                for (const auto& assignments :
                     parameter_variants(process->declaration().identifier)) {
                    CAPTURE(describe(assignments));
                    const ParameterSet parameters = parameters_of(*process, assignments);
                    Image cpu = input;
                    try {
                        process->apply(cpu, parameters);
                    } catch (const starbench::ProcessError&) {
                        // An image the process refuses (such as a background at 0 with Scale):
                        // the fast variant refuses it too.
                        Image refused = input;
                        CHECK_THROWS_AS(process->apply(refused, parameters,
                                                       on_device(device, GpuAccuracy::fast)),
                                        starbench::ProcessError);
                        continue;
                    }
                    Image gpu = input;
                    process->apply(gpu, parameters, on_device(device, GpuAccuracy::fast));
                    CHECK(gpu.metadata() == input.metadata());
                    const Comparison result = compare(cpu, gpu, fast.tolerance);
                    CHECK(result.special_mismatches == 0);
                    // Outliers are allowed only for decisions at a threshold, and only in the
                    // declared fraction of a whole image.
                    const auto allowed = static_cast<std::size_t>(
                        fast.outlier_fraction * static_cast<double>(cpu.sample_count()));
                    CHECK(result.beyond <= allowed);
                    largest = std::max(largest, result.largest);
                    outliers += result.beyond;
                    samples += cpu.sample_count();
                }
            }
            WARN(process->declaration().identifier
                 << " (fast) on " << device.info().name << ": largest difference " << largest
                 << " (tolerance " << fast.tolerance << "), " << outliers << " of " << samples
                 << " samples beyond it");
        }
    });
}

namespace {

/// The pixels of an RGB result of the fast unsharp mask with Brightness only that differ from the
/// CPU's by more than bound although neither the brightness I1 of the input nor the sharpened
/// brightness, the I1 of the CPU's result, lies within bound of 0, where the two branches of the
/// change of the channels meet.
std::size_t unexplained_outliers(const Image& input, const Image& cpu, const Image& fast,
                                 double bound) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < input.plane_size(); ++i) {
        double i1 = 0.0;
        double v = 0.0;
        bool beyond = false;
        for (std::size_t c = 0; c < 3; ++c) {
            const double a = cpu.plane(c)[i];
            const double b = fast.plane(c)[i];
            i1 += static_cast<double>(input.plane(c)[i]) / 3.0;
            v += a / 3.0;
            beyond = beyond || (std::isfinite(a) && !(std::abs(a - b) <= bound));
        }
        if (beyond && std::abs(i1) > bound && std::abs(v) > bound) {
            if (count < 5) {
                UNSCOPED_INFO("pixel " << i << ": I1 " << i1 << ", sharpened " << v);
            }
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("the fast unsharp mask with its rules stays within its derived bound",
          "[unsharp_mask][gpu][fast]") {
    // Each setting either runs the fast kernel, whose differences from the CPU must lie within
    // the bound derived for it (and within the declared tolerance), or, where that bound passes
    // the tolerance, the exact kernel, which gives the CPU's bits. With Brightness only the
    // samples whose sharpened brightness lies within the bound of 0 may take the other branch;
    // they are counted against the declared fraction.
    const Process* sharpen = starbench::find_process("unsharp_mask");
    REQUIRE(sharpen != nullptr);
    const auto& fast = *sharpen->declaration().fast_gpu;
    on_each_device([&](GpuDevice& device) {
        std::size_t fast_runs = 0;
        std::size_t exact_runs = 0;
        // The last image has its background at 0 (the bounds hold for samples from 0 to 1), where
        // Brightness only switches between scaling and shifting.
        for (const auto& [width, height, channels, special, dark] :
             {std::tuple{613, 409, 3, false, false}, std::tuple{613, 409, 3, true, false},
              std::tuple{331, 217, 1, true, false}, std::tuple{97, 61, 4, false, false},
              std::tuple{613, 409, 3, false, true}}) {
            Image input =
                sky_image(static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                          static_cast<std::size_t>(channels), 23, special);
            if (dark) {
                for (float& sample : input.samples()) {
                    sample = std::max(sample - 0.1F, 0.0F);
                }
            }
            for (const double radius : {0.3, 1.5, 4.0, 20.0, 50.0}) {
                for (const double amount : {0.5, 1.5, 3.0, 5.0}) {
                    for (const auto& [deringing, protection, colour] :
                         {std::tuple{1.0, 0.0, "each_channel"},
                          std::tuple{0.0, 1.0, "each_channel"},
                          std::tuple{0.5, 0.5, "each_channel"}, std::tuple{0.0, 0.0, "brightness"},
                          std::tuple{1.0, 1.0, "brightness"}}) {
                        if (radius > 10.0 && amount > 1.0) {
                            continue;
                        }
                        CAPTURE(width, height, channels, special, dark, radius, amount, deringing,
                                protection, colour);
                        ParameterSet parameters = sharpen->default_parameters();
                        parameters.set("radius", radius);
                        parameters.set("amount", amount);
                        parameters.set("deringing", deringing);
                        parameters.set("star_protection", protection);
                        parameters.set_from_text("colour", colour);
                        const auto half_width = static_cast<std::size_t>(std::ceil(2.0 * radius));
                        const bool brightness =
                            std::string_view(colour) == "brightness" && channels == 3;
                        const starbench::detail::UnsharpRules rules{
                            .amount = amount,
                            .threshold = 0.0,
                            .deringing = deringing,
                            .half_width = half_width,
                            .protection = protection,
                            .protection_half_width = std::max<std::size_t>(half_width, 8),
                            .brightness = std::string_view(colour) == "brightness"};
                        if (!(deringing > 0.0 || protection > 0.0 || brightness)) {
                            continue;
                        }
                        const double bound = starbench::detail::fast_unsharp_mask_bound(
                            rules, static_cast<std::size_t>(std::ceil(4.0 * radius)),
                            static_cast<std::size_t>(channels), special);
                        Image cpu = input;
                        sharpen->apply(cpu, parameters);
                        Image gpu = input;
                        sharpen->apply(gpu, parameters, on_device(device, GpuAccuracy::fast));
                        if (bound > fast.tolerance) {
                            CHECK(same_samples(cpu, gpu));
                            ++exact_runs;
                            continue;
                        }
                        ++fast_runs;
                        const Comparison result = compare(cpu, gpu, bound);
                        CHECK(result.special_mismatches == 0);
                        CHECK(result.largest > 0.0);
                        if (brightness) {
                            CHECK(result.beyond <= static_cast<std::size_t>(
                                                       fast.outlier_fraction *
                                                       static_cast<double>(cpu.sample_count())));
                            // Each outlier lies at a pixel whose brightness or sharpened
                            // brightness (that of the CPU's result) lies within the bound of 0.
                            CHECK(unexplained_outliers(input, cpu, gpu, bound) == 0);
                        } else {
                            CHECK(result.beyond == 0);
                        }
                        UNSCOPED_INFO("largest " << result.largest << " of bound " << bound
                                                 << ", beyond " << result.beyond);
                    }
                }
            }
        }
        CHECK(fast_runs > 0);
        CHECK(exact_runs > 0);
        WARN("unsharp_mask (fast) on " << device.info().name << ": " << fast_runs
                                       << " runs of the fast kernel, " << exact_runs
                                       << " of the exact one");
    });
}

TEST_CASE("the fast unsharp mask with star protection keeps its bound for subnormal samples",
          "[unsharp_mask][gpu][fast]") {
    // A share of two subnormal numbers has no relative bound: their terms in the smoothing may
    // round or be flushed to 0. Zeros with a sample of twice the smallest subnormal number at
    // column 29, then 0.5 from column 32: the share there is 0.5 on the CPU and could be 1 in
    // floats, and its spread over 9 x 9 reaches the bright samples. The fast variant leaves
    // such images to the exact kernel; without the star protection its bound holds as it is.
    const Process* sharpen = starbench::find_process("unsharp_mask");
    REQUIRE(sharpen != nullptr);
    const double tolerance = sharpen->declaration().fast_gpu->tolerance;
    on_each_device([&](GpuDevice& device) {
        for (const float tiny : {2.0F * std::numeric_limits<float>::denorm_min(),
                                 std::numeric_limits<float>::min() / 3.0F, 0x1p-110F}) {
            for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
                Image input(64, 3, channels);
                for (std::size_t c = 0; c < channels; ++c) {
                    for (std::size_t y = 0; y < 3; ++y) {
                        for (std::size_t x = 0; x < 64; ++x) {
                            input.at(x, y, c) = x >= 32 ? 0.5F : 0.0F;
                        }
                        input.at(29, y, c) = tiny;
                    }
                }
                for (const auto& [protection, deringing, colour] :
                     {std::tuple{1.0, 0.0, "each_channel"}, std::tuple{0.5, 1.0, "each_channel"},
                      std::tuple{1.0, 0.0, "brightness"}, std::tuple{0.0, 1.0, "each_channel"},
                      std::tuple{0.0, 1.0, "brightness"}}) {
                    CAPTURE(tiny, channels, protection, deringing, colour);
                    ParameterSet parameters = sharpen->default_parameters();
                    parameters.set("star_protection", protection);
                    parameters.set("deringing", deringing);
                    parameters.set_from_text("colour", colour);
                    Image cpu = input;
                    sharpen->apply(cpu, parameters);
                    Image gpu = input;
                    sharpen->apply(gpu, parameters, on_device(device, GpuAccuracy::fast));
                    if (protection > 0.0) {
                        CHECK(same_samples(cpu, gpu));
                    } else {
                        const Comparison result = compare(cpu, gpu, tolerance);
                        CHECK(result.beyond == 0);
                    }
                }
            }
        }
    });
}

TEST_CASE("the fast unsharp mask with its rules normalises exactly the channels with special "
          "values, for any number of channels",
          "[unsharp_mask][gpu][fast]") {
    // Only the last channel has samples without a value: five channels (its flag once fell on
    // that of the brightness), and 37 (beyond the bits of one word).
    const Process* sharpen = starbench::find_process("unsharp_mask");
    REQUIRE(sharpen != nullptr);
    on_each_device([&](GpuDevice& device) {
        for (const std::size_t channels : {std::size_t{5}, std::size_t{37}}) {
            Image input = sky_image(41, 29, channels, 29, false);
            input.at(4, 5, channels - 1) = std::numeric_limits<float>::quiet_NaN();
            input.at(30, 20, channels - 1) = std::numeric_limits<float>::infinity();
            for (const auto& [deringing, protection] :
                 {std::pair{1.0, 0.0}, std::pair{0.0, 1.0}, std::pair{0.5, 0.5}}) {
                CAPTURE(channels, deringing, protection);
                ParameterSet parameters = sharpen->default_parameters();
                parameters.set("deringing", deringing);
                parameters.set("star_protection", protection);
                const starbench::detail::UnsharpRules rules{.amount = 0.5,
                                                            .deringing = deringing,
                                                            .half_width = 3,
                                                            .protection = protection,
                                                            .protection_half_width = 8};
                const double bound =
                    starbench::detail::fast_unsharp_mask_bound(rules, 6, channels, true);
                REQUIRE(bound <= sharpen->declaration().fast_gpu->tolerance);
                Image cpu = input;
                sharpen->apply(cpu, parameters);
                Image gpu = input;
                sharpen->apply(gpu, parameters, on_device(device, GpuAccuracy::fast));
                const Comparison result = compare(cpu, gpu, bound);
                CHECK(result.special_mismatches == 0);
                CHECK(result.beyond == 0);
            }
        }
    });
}

TEST_CASE("the fast convolution stays within its derived bound", "[convolution][gpu][fast]") {
    // Each setting either runs the fast kernel, whose differences from the CPU must lie within
    // the bound derived for each channel's kernel (and within the declared tolerance), or the
    // exact way, which gives the CPU's bits (on the device where the CPU sums directly, else on
    // the CPU), by the rules of fast_convolution_bounds. A run counts as fast only where its
    // result differs from the CPU's bits somewhere; the settings whose sums in 32 bits differ
    // on a large image (the kernel images, the Gaussian of two passes within the tolerance, a
    // wide matrix and shape) must have such runs, so that a run that gives the exact result
    // where the rules ask for the fast kernel is noticed.
    const Process* convolution = starbench::find_process("convolution");
    REQUIRE(convolution != nullptr);
    const auto& fast = *convolution->declaration().fast_gpu;
    namespace kernels = starbench::detail::convolution;
    const auto matrix = [&](const std::string& text, bool keep, const std::string& result) {
        ParameterSet parameters = convolution->default_parameters();
        parameters.set("kernel", std::string("matrix"));
        parameters.set("matrix", text);
        parameters.set("keep_brightness", keep);
        parameters.set("result", result);
        return parameters;
    };
    const auto shape = [&](double radius, double k, double aspect, bool keep) {
        ParameterSet parameters = convolution->default_parameters();
        parameters.set("radius", radius);
        parameters.set("shape", k);
        parameters.set("aspect_ratio", aspect);
        parameters.set("rotation", 40.0);
        parameters.set("keep_brightness", keep);
        return parameters;
    };
    const auto image_kernel = [&](const std::string& name, bool keep) {
        ParameterSet parameters = convolution->default_parameters();
        parameters.set("kernel", std::string("image"));
        parameters.set("kernel_image", name);
        parameters.set("keep_brightness", keep);
        return parameters;
    };
    std::string wide;
    for (std::size_t r = 0; r < 15; ++r) {
        for (std::size_t c = 0; c < 15; ++c) {
            wide += std::to_string(1 + (r * 15 + c) % 5) + (c + 1 < 15 ? " " : "");
        }
        wide += r + 1 < 15 ? "\n" : "";
    }
    // Kernel images: a star of one channel, one of three, and one of three with a flat channel,
    // which loses every weight with its background.
    std::vector<std::pair<std::string, Image>> kernel_images;
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        Image star(9, 7, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            const double sigma = 0.9 + 0.4 * static_cast<double>(c);
            for (std::size_t y = 0; y < 7; ++y) {
                for (std::size_t x = 0; x < 9; ++x) {
                    const double dx = static_cast<double>(x) - 4.2;
                    const double dy = static_cast<double>(y) - 3.1;
                    star.at(x, y, c) = static_cast<float>(
                        0.02 + std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma)));
                }
            }
        }
        kernel_images.emplace_back(channels == 1 ? "star" : "colour star", star);
    }
    Image flat_channel = kernel_images.back().second;
    std::fill(flat_channel.plane(1).begin(), flat_channel.plane(1).end(), 0.3F);
    kernel_images.emplace_back("flat channel", flat_channel);
    const auto give = [&](ExecutionContext& context) {
        context.images = [&](std::string_view wanted) -> std::shared_ptr<const Image> {
            for (const auto& [name, image] : kernel_images) {
                if (name == wanted) {
                    return {&image, [](const Image* /*image*/) {}};
                }
            }
            return nullptr;
        };
    };
    const std::vector<ParameterSet> settings{
        matrix("0 -1 0\n-1 5 -1\n0 -1 0", true, "as_computed"),
        matrix("1 1 1\n1 -8 1\n1 1 1", true, "absolute"),
        matrix("-1 -1 -1\n-1 9 -1\n-1 -1 -1", true, "as_computed"),
        matrix("-1 -1 -1\n-1 9 -1\n-1 -1 -1", true, "rescaled"),
        matrix("1 2 1\n2 4 2\n1 2 1", false, "as_computed"),
        matrix(wide, true, "as_computed"),
        matrix("1 1e-30 1", true, "as_computed"),
        shape(1.2, 2.0, 0.5, true),
        shape(3.0, 1.2, 0.8, true),
        shape(8.0, 2.0, 0.6, true),
        shape(2.0, 3.0, 1.0, false),
        // The Gaussian of two passes without Keep brightness: its factor, the sum of the weights,
        // within the fast kernel's tolerance at radius 0.5 and beyond it at radius 1.
        shape(0.5, 2.0, 1.0, false),
        shape(1.0, 2.0, 1.0, false),
        image_kernel("star", true),
        image_kernel("colour star", true),
        image_kernel("flat channel", false),
    };
    // The settings that must have runs of the fast kernel, by their place in settings.
    const std::vector<std::size_t> must_differ{5, 8, 11, 13, 14, 15};
    on_each_device([&](GpuDevice& device) {
        std::size_t fast_runs = 0;
        std::size_t exact_runs = 0;
        std::vector<std::size_t> differing(settings.size(), 0);
        double largest = 0.0;
        double share = 0.0;
        for (const auto& [width, height, channels, special] :
             {std::tuple{613, 409, 3, false}, std::tuple{613, 409, 3, true},
              std::tuple{331, 217, 1, true}, std::tuple{97, 61, 4, false},
              std::tuple{5, 3, 2, true}}) {
            const Image input =
                sky_image(static_cast<std::size_t>(width), static_cast<std::size_t>(height),
                          static_cast<std::size_t>(channels), 29, special);
            for (std::size_t index = 0; index < settings.size(); ++index) {
                const ParameterSet& parameters = settings[index];
                CAPTURE(width, height, channels, special, parameters.choice("kernel"),
                        parameters.text("matrix"), parameters.real("radius"),
                        parameters.text("kernel_image"), parameters.boolean("keep_brightness"),
                        parameters.choice("result"));
                const auto* image = [&]() -> const Image* {
                    for (const auto& [name, kernel] : kernel_images) {
                        if (name == parameters.text("kernel_image")) {
                            return &kernel;
                        }
                    }
                    return nullptr;
                }();
                if (parameters.choice("kernel") == "image" && image->channels() != 1 &&
                    image->channels() != input.channels()) {
                    continue;
                }
                ExecutionContext on_cpu;
                give(on_cpu);
                Image cpu = input;
                convolution->apply(cpu, parameters, on_cpu);
                ExecutionContext context = on_device(device, GpuAccuracy::fast);
                give(context);
                Image gpu = input;
                convolution->apply(gpu, parameters, context);
                std::optional<std::vector<double>> bounds;
                if (kernels::separable_gaussian(parameters)) {
                    // The fast kernel of Gaussian Blur, its result times the factor.
                    const auto kernel =
                        starbench::detail::gaussian_kernel(parameters.real("radius"));
                    double line = 0.0;
                    for (std::size_t k = 0; k < kernel.weights.size(); ++k) {
                        const auto d = static_cast<double>(k);
                        const double radius = parameters.real("radius");
                        const double w = std::exp(-0.5 * d * d / (radius * radius));
                        line += k == 0 ? w : 2.0 * w;
                    }
                    const double factor = parameters.boolean("keep_brightness") ? 1.0 : line * line;
                    const double bound =
                        (starbench::detail::fast_gaussian_blur_tolerance + 0x1p-24) * factor;
                    if (bound <= fast.tolerance) {
                        bounds = std::vector<double>(input.channels(), bound);
                    }
                } else {
                    bounds = fast_convolution_bounds(
                        parameters, kernels::kernels_for(parameters, image, input.channels()),
                        input);
                }
                if (!bounds) {
                    CHECK(same_samples(cpu, gpu));
                    ++exact_runs;
                    continue;
                }
                if (!same_samples(cpu, gpu)) {
                    ++fast_runs;
                    ++differing[index];
                }
                for (std::size_t c = 0; c < input.channels(); ++c) {
                    CAPTURE(c);
                    CHECK((*bounds)[c] <= fast.tolerance);
                    const Comparison result = compare_channel(cpu, gpu, c, (*bounds)[c]);
                    CHECK(result.special_mismatches == 0);
                    CHECK(result.beyond == 0);
                    largest = std::max(largest, result.largest);
                    share = std::max(share, result.largest / (*bounds)[c]);
                }
            }
        }
        CHECK(fast_runs > 0);
        CHECK(exact_runs > 0);
        for (const std::size_t index : must_differ) {
            CAPTURE(index);
            CHECK(differing[index] > 0);
        }
        WARN("convolution (fast) on "
             << device.info().name << ": " << fast_runs << " runs of the fast kernel, "
             << exact_runs << " of the exact way; largest difference " << largest << ", at most "
             << share << " of the bound");
    });
}

TEST_CASE("the fast convolution leaves to the exact way a usable weight beyond its floats",
          "[convolution][gpu][fast]") {
    // Keep brightness makes 1 1e-50 0 into 1, 1e-50 and 0; on a row NaN 1 NaN the middle's only
    // usable weight is 1e-50, and the CPU gives 1. As a float that weight is 0: a normalised
    // convolution whose weights lie below smallest_fast_normalised_weight is computed exactly.
    const Process* convolution = starbench::find_process("convolution");
    REQUIRE(convolution != nullptr);
    ParameterSet parameters = convolution->default_parameters();
    parameters.set("kernel", std::string("matrix"));
    parameters.set("matrix", std::string("1 1e-50 0"));
    Image row(3, 1, 1);
    row.at(0, 0) = std::numeric_limits<float>::quiet_NaN();
    row.at(1, 0) = 1.0F;
    row.at(2, 0) = std::numeric_limits<float>::quiet_NaN();
    const Image sky = sky_image(97, 61, 1, 41, true);
    on_each_device([&](GpuDevice& device) {
        for (const Image& input : {row, sky}) {
            Image cpu = input;
            convolution->apply(cpu, parameters);
            Image gpu = input;
            starbench::GpuUse use;
            ExecutionContext context = on_device(device, GpuAccuracy::fast);
            context.gpu.use = &use;
            convolution->apply(gpu, parameters, context);
            CHECK(same_samples(cpu, gpu));
            CHECK(use.device.load());
        }
        Image gpu = row;
        convolution->apply(gpu, parameters, on_device(device, GpuAccuracy::fast));
        CHECK(gpu.at(1, 0) == 1.0F);
    });
}

TEST_CASE("the fast convolution decides channel by channel", "[convolution][gpu][fast]") {
    // A kernel image of two channels, both transformed by the CPU on this image: 31 x 31 ones
    // with one weight -1 for a channel without special values, and 31 x 31 ones for a channel
    // with samples without a value. The negative weight of the first kernel does not let the
    // second channel's normalised convolution, which the CPU transforms, run in 32 bits: the run
    // is the CPU's.
    const Process* convolution = starbench::find_process("convolution");
    REQUIRE(convolution != nullptr);
    Image input = sky_image(226, 226, 2, 43, false);
    const auto masked = input.plane(1);
    for (std::size_t i = 37; i < masked.size(); i += 389) {
        masked[i] = std::numeric_limits<float>::quiet_NaN();
    }
    Image weights(31, 31, 2);
    std::fill(weights.samples().begin(), weights.samples().end(), 1.0F);
    weights.at(3, 5, 0) = -1.0F;
    ParameterSet parameters = convolution->default_parameters();
    parameters.set("kernel", std::string("image"));
    parameters.set("kernel_image", std::string("weights"));
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    const std::vector<starbench::detail::Kernel2d> found =
        starbench::detail::convolution::kernels_for(parameters, &weights, 2);
    for (std::size_t c = 0; c < 2; ++c) {
        REQUIRE(
            starbench::detail::convolution_way(
                found[c], starbench::detail::PlaneSize{.width = 226, .height = 226},
                starbench::detail::dense_magnitude_ranges(input.plane(c), ExecutionContext{})) ==
            starbench::detail::ConvolutionWay::tiled);
    }
    REQUIRE_FALSE(fast_convolution_bounds(parameters, found, input));
    ExecutionContext on_cpu;
    on_cpu.images = [&](std::string_view) -> std::shared_ptr<const Image> {
        return {&weights, [](const Image* /*image*/) {}};
    };
    Image cpu = input;
    convolution->apply(cpu, parameters, on_cpu);
    on_each_device([&](GpuDevice& device) {
        Image gpu = input;
        starbench::GpuUse use;
        ExecutionContext context = on_device(device, GpuAccuracy::fast);
        context.images = on_cpu.images;
        context.gpu.use = &use;
        convolution->apply(gpu, parameters, context);
        CHECK(use.processor.load());
        CHECK(same_samples(cpu, gpu));
    });
}

TEST_CASE("the fast convolution adds in the CPU's order and mirrors as it does",
          "[convolution][gpu][fast]") {
    // 1 1 1 on 2^60, -2^60 and 1 (in the order of the taps) gives 1 only in that order, which
    // the blocks of the fast kernel keep; a tap three to the right on a row of three is mirrored
    // twice, a b c giving b a b.
    const Process* convolution = starbench::find_process("convolution");
    REQUIRE(convolution != nullptr);
    ParameterSet sums = convolution->default_parameters();
    sums.set("kernel", std::string("matrix"));
    sums.set("matrix", std::string("1 1 1"));
    sums.set("keep_brightness", false);
    ParameterSet far = sums;
    far.set("matrix", std::string("1 0 0 0 0 0 0"));
    Image row(3, 1, 1);
    row.at(0, 0) = 1.0F;
    row.at(1, 0) = -0x1p60F;
    row.at(2, 0) = 0x1p60F;
    Image abc(3, 1, 1);
    abc.at(0, 0) = 0.25F;
    abc.at(1, 0) = 0.5F;
    abc.at(2, 0) = 0.75F;
    on_each_device([&](GpuDevice& device) {
        starbench::detail::TileRunTimes times;
        starbench::detail::measure_tile_runs(&times);
        Image summed = row;
        convolution->apply(summed, sums, on_device(device, GpuAccuracy::fast));
        Image mirrored = abc;
        convolution->apply(mirrored, far, on_device(device, GpuAccuracy::fast));
        starbench::detail::measure_tile_runs(nullptr);
        CHECK(times.runs == 2);
        CHECK(summed.at(1, 0) == 1.0F);
        CHECK(mirrored.at(0, 0) == 0.5F);
        CHECK(mirrored.at(1, 0) == 0.25F);
        CHECK(mirrored.at(2, 0) == 0.5F);
    });
}

TEST_CASE("a tile limit of the caller does not lift the convolution's limit of work per tile",
          "[convolution][gpu][fast]") {
    // A kernel of 783 weights allows tiles of a little more than preferred_tile_pixels; a caller
    // that allows twice that still gets tiles within the limit of work, so an image of a few
    // more pixels than the limit takes two tiles at least.
    const Process* convolution = starbench::find_process("convolution");
    REQUIRE(convolution != nullptr);
    Image weights(27, 29, 1);
    std::fill(weights.samples().begin(), weights.samples().end(), 1.0F);
    ParameterSet parameters = convolution->default_parameters();
    parameters.set("kernel", std::string("image"));
    parameters.set("kernel_image", std::string("weights"));
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    Image input(4400, 4000, 1);
    for (std::size_t y = 0; y < input.height(); ++y) {
        for (std::size_t x = 0; x < input.width(); ++x) {
            input.at(x, y) = 0.3F + 0.2F * static_cast<float>(x) / 4400.0F;
        }
    }
    REQUIRE(input.sample_count() > 2 * (starbench::detail::largest_direct_taps + 1) *
                                       starbench::detail::preferred_tile_pixels / 783);
    on_each_device([&](GpuDevice& device) {
        starbench::detail::TileRunTimes times;
        ExecutionContext context = on_device(device, GpuAccuracy::fast, std::size_t{1} << 25U);
        context.images = [&](std::string_view) -> std::shared_ptr<const Image> {
            return {&weights, [](const Image* /*image*/) {}};
        };
        starbench::GpuUse use;
        context.gpu.use = &use;
        Image gpu = input;
        starbench::detail::measure_tile_runs(&times);
        convolution->apply(gpu, parameters, context);
        starbench::detail::measure_tile_runs(nullptr);
        CHECK(use.device.load());
        CHECK_FALSE(use.processor.load());
        CHECK(times.tiles >= 2);
    });
}

TEST_CASE("the result of a fast GPU variant does not depend on the tile size",
          "[process][gpu][fast]") {
    on_each_device([](GpuDevice& device) {
        const Image input = sky_image(301, 233, 3, 5, true);
        for (const Process* process : fast_processes()) {
            CAPTURE(process->declaration().identifier);
            // Settings with a large margin need tiles larger than this image; others are tiled.
            std::size_t tiled_runs = 0;
            for (const auto& assignments : parameter_variants(process->declaration().identifier)) {
                CAPTURE(describe(assignments));
                const ParameterSet parameters = parameters_of(*process, assignments);
                Image whole = input;
                try {
                    process->apply(whole, parameters, on_device(device, GpuAccuracy::fast));
                } catch (const starbench::ProcessError&) {
                    continue;
                }
                for (const std::size_t tile_pixels :
                     {std::size_t{40000}, std::size_t{9000}, std::size_t{2500}}) {
                    CAPTURE(tile_pixels);
                    Image tiled = input;
                    try {
                        process->apply(tiled, parameters,
                                       on_device(device, GpuAccuracy::fast, tile_pixels));
                    } catch (const GpuError&) {
                        // Tiles this small cannot hold the margin of these settings.
                        continue;
                    }
                    ++tiled_runs;
                    CHECK(same_samples(whole, tiled));
                }
            }
            CHECK(tiled_runs > 0);
        }
    });
}

TEST_CASE("the fast variant runs only when it is asked for, and only on a device",
          "[process][gpu][fast]") {
    const Process& blur = *starbench::find_process("gaussian_blur");
    ParameterSet parameters = blur.default_parameters();
    parameters.set_from_text("radius", "7");
    const Image input = sky_image(211, 157, 3, 3, true);
    Image cpu = input;
    blur.apply(cpu, parameters);

    // Without a device the accuracy changes nothing: the CPU computes.
    Image no_device = input;
    ExecutionContext fast_without_device;
    fast_without_device.gpu.accuracy = GpuAccuracy::fast;
    blur.apply(no_device, parameters, fast_without_device);
    CHECK(same_samples(cpu, no_device));

    on_each_device([&](GpuDevice& device) {
        // The reference GPU implementation of the blur is exact; the fast one is not.
        Image reference = input;
        blur.apply(reference, parameters, on_device(device, GpuAccuracy::reference));
        CHECK(same_samples(cpu, reference));
        Image fast = input;
        blur.apply(fast, parameters, on_device(device, GpuAccuracy::fast));
        CHECK_FALSE(same_samples(cpu, fast));
        CHECK(compare(cpu, fast, blur.declaration().fast_gpu->tolerance).beyond == 0);
    });
}

TEST_CASE("a cancelled fast GPU run leaves nothing that a later run reuses",
          "[process][gpu][fast]") {
    // The fast variants may measure on the CPU and share the measurements with the reference
    // computation of the same input (named by immutable_input).
    on_each_device([](GpuDevice& device) {
        const Image original = sky_image(160, 120, 3, 21, true);
        for (const Process* process : fast_processes()) {
            CAPTURE(process->declaration().identifier);
            // The first variants cover the colour modes and the measurements they need.
            auto variants = parameter_variants(process->declaration().identifier);
            variants.resize(std::min<std::size_t>(variants.size(), 3));
            for (const auto& assignments : variants) {
                CAPTURE(describe(assignments));
                const ParameterSet parameters = parameters_of(*process, assignments);
                const auto unseen = std::make_shared<const Image>(original);
                ExecutionContext plain;
                plain.immutable_input = unseen;
                Image cpu = original;
                try {
                    process->apply(cpu, parameters, plain);
                } catch (const starbench::ProcessError&) {
                    continue;
                }
                ExecutionContext fast_plain = on_device(device, GpuAccuracy::fast);
                fast_plain.immutable_input = std::make_shared<const Image>(original);
                Image fast = original;
                process->apply(fast, parameters, fast_plain);

                for (const double at : {0.0, 0.05, 0.3}) {
                    CAPTURE(at);
                    const auto input = std::make_shared<const Image>(original);
                    std::atomic<bool> cancel{false};
                    ExecutionContext context = on_device(device, GpuAccuracy::fast);
                    context.cancel = &cancel;
                    context.immutable_input = input;
                    context.progress = [&](double fraction) {
                        if (fraction > at && fraction < 1.0) {
                            cancel = true;
                        }
                    };
                    Image image = original;
                    try {
                        process->apply(image, parameters, context);
                    } catch (const starbench::ProcessCancelled&) {
                        CHECK(same_samples(image, original));
                    }

                    // The same input again: the reference computation, then the fast variant.
                    ExecutionContext again;
                    again.immutable_input = input;
                    Image next = original;
                    process->apply(next, parameters, again);
                    CHECK(same_samples(next, cpu));
                    ExecutionContext fast_again = on_device(device, GpuAccuracy::fast);
                    fast_again.immutable_input = input;
                    Image next_fast = original;
                    process->apply(next_fast, parameters, fast_again);
                    CHECK(same_samples(next_fast, fast));
                }
            }
        }
    });
}

TEST_CASE("a step computed by a fast variant on a copy of a document leaves the document alone",
          "[process][gpu][fast][document]") {
    on_each_device([](GpuDevice& device) {
        const Process& reduction = *starbench::find_process("wavelet_noise_reduction");
        starbench::Document document(sky_image(160, 120, 3, 9, false));
        const auto before = document.render();
        const std::size_t steps = document.history().size();

        starbench::Document preview = document;
        preview.apply(reduction, reduction.default_parameters(),
                      on_device(device, GpuAccuracy::fast));
        CHECK(preview.history().size() == steps + 1);
        CHECK(document.history().size() == steps);
        CHECK(document.render() == before);

        // The step, applied for real, is the CPU's, bit for bit.
        Image cpu = *before;
        reduction.apply(cpu, reduction.default_parameters());
        document.apply(reduction, reduction.default_parameters());
        CHECK(same_samples(*document.render(), cpu));
    });
}
