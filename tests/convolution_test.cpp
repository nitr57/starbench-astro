// SPDX-License-Identifier: GPL-3.0-or-later

// convolution: the kernels, the matrix parser, both ways of convolve_planes against the direct
// convolution in long double of multiscale_reference.h (general_convolution), the Gaussian of
// Gaussian Blur bit for bit, the rules for samples without a value, the error bound of the tiled
// way with a sample far brighter than the rest, kernel images, the flux calibration, and the
// process in a document.

#include "multiscale/convolution_2d.h"
#include "multiscale_reference.h"
#include "processes/convolution_gpu.h"
#include "processes/convolution_kernel.h"
#include "test_support.h"

#include <starbench/convolution_kernel.h>
#include <starbench/document.h>
#include <starbench/flux_scale.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::detail::ConvolutionWay;
using starbench::detail::Kernel2d;
using starbench::test::GeneralKernel;
using starbench::test::Size;

namespace kernels = starbench::detail::convolution;

namespace {

const Process& convolution() {
    const Process* process = starbench::find_process("convolution");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet shape(double radius, double k, double aspect = 1.0, double rotation = 0.0) {
    ParameterSet parameters = convolution().default_parameters();
    parameters.set("radius", radius);
    parameters.set("shape", k);
    parameters.set("aspect_ratio", aspect);
    parameters.set("rotation", rotation);
    return parameters;
}

ParameterSet matrix(const std::string& text) {
    ParameterSet parameters = convolution().default_parameters();
    parameters.set("kernel", std::string("matrix"));
    parameters.set("matrix", text);
    return parameters;
}

ParameterSet kernel_image(const std::string& name) {
    ParameterSet parameters = convolution().default_parameters();
    parameters.set("kernel", std::string("image"));
    parameters.set("kernel_image", name);
    return parameters;
}

/// A context that gives the image under the name; the image must outlive it.
ExecutionContext reading(const std::string& name, const Image& image, unsigned threads = 0) {
    ExecutionContext context;
    context.thread_limit = threads;
    context.images = [name, &image](std::string_view wanted) -> std::shared_ptr<const Image> {
        if (wanted == name) {
            return {&image, [](const Image* /*image*/) {}};
        }
        return nullptr;
    };
    return context;
}

/// Uniform random samples in low .. high, with every hundredth NaN where asked.
Image random_image(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                   bool with_nan = false, float low = 0.0F, float high = 1.0F) {
    Image image(width, height, channels);
    std::mt19937 generator(seed);
    std::uniform_real_distribution<float> distribution(low, high);
    std::uniform_int_distribution<int> special(0, 99);
    for (float& sample : image.samples()) {
        const bool nan = with_nan && special(generator) == 0;
        sample = nan ? std::numeric_limits<float>::quiet_NaN() : distribution(generator);
    }
    return image;
}

GeneralKernel reference_kernel(const Kernel2d& kernel) {
    return GeneralKernel{.width = kernel.width,
                         .height = kernel.height,
                         .centre_x = kernel.centre_x,
                         .centre_y = kernel.centre_y,
                         .weights = kernel.weights};
}

double magnitudes(const Kernel2d& kernel) {
    double sum = 0.0;
    for (const double w : kernel.weights) {
        sum += std::abs(w);
    }
    return sum;
}

double total(const Kernel2d& kernel) {
    double sum = 0.0;
    for (const double w : kernel.weights) {
        sum += w;
    }
    return sum;
}

/// The largest magnitude of a usable sample within the kernel's reach of (x, y).
double largest_within(const std::vector<double>& plane, Size size, const Kernel2d& kernel,
                      std::size_t x, std::size_t y) {
    double largest = 0.0;
    for (std::size_t j = 0; j < kernel.height; ++j) {
        for (std::size_t i = 0; i < kernel.width; ++i) {
            const std::size_t sx = starbench::test::reflect(
                static_cast<std::ptrdiff_t>(x + kernel.centre_x) - static_cast<std::ptrdiff_t>(i),
                size.width);
            const std::size_t sy = starbench::test::reflect(
                static_cast<std::ptrdiff_t>(y + kernel.centre_y) - static_cast<std::ptrdiff_t>(j),
                size.height);
            const double v = plane[sy * size.width + sx];
            if (std::isfinite(v)) {
                largest = std::max(largest, std::abs(v));
            }
        }
    }
    return largest;
}

/// Convolves one plane with convolve_planes by the given way.
std::vector<float> convolved(const std::vector<float>& plane, Size size, const Kernel2d& kernel,
                             ConvolutionWay way, unsigned threads = 0) {
    std::vector<float> result(plane.size());
    const starbench::detail::PlaneConvolution job{
        .source = plane, .target = result, .kernel = &kernel};
    ExecutionContext context;
    context.thread_limit = threads;
    starbench::detail::convolve_planes(
        std::span(&job, 1),
        starbench::detail::PlaneSize{.width = size.width, .height = size.height}, way, context);
    return result;
}

/// Checks a result against general_convolution: within half a unit in the last place of the
/// float plus allowance times the sum of the magnitudes of the weights times the largest
/// magnitude within the reach (divided, for a normalised result next to samples without a
/// value, by the share of the weights on usable samples; where that share is 0 the result is
/// the reference's 0 within the unit alone). Values without a value must match; a finite input
/// must give a result that is not NaN.
void check_against_reference(const std::vector<float>& result, const std::vector<float>& plane,
                             Size size, const Kernel2d& kernel, double allowance) {
    const std::vector<double> input(plane.begin(), plane.end());
    const long double scale = kernel.divided_by_sum ? 1.0L : total(kernel);
    const std::vector<long double> expected =
        starbench::test::general_convolution(input, size, reference_kernel(kernel), scale);
    const double weights = magnitudes(kernel);
    const bool negative = starbench::detail::has_negative_weight(kernel);
    std::size_t wrong = 0;
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const std::size_t index = y * size.width + x;
            const long double want = expected[index];
            const float got = result[index];
            if (!std::isfinite(plane[index])) {
                if (!(std::isnan(got) ? std::isnan(plane[index]) : got == plane[index])) {
                    ++wrong;
                }
                continue;
            }
            // The share of the weights on usable samples, for the normalised results.
            double share = 1.0;
            if (!negative) {
                double usable = 0.0;
                for (std::size_t j = 0; j < kernel.height; ++j) {
                    for (std::size_t i = 0; i < kernel.width; ++i) {
                        const std::size_t sx = starbench::test::reflect(
                            static_cast<std::ptrdiff_t>(x + kernel.centre_x) -
                                static_cast<std::ptrdiff_t>(i),
                            size.width);
                        const std::size_t sy = starbench::test::reflect(
                            static_cast<std::ptrdiff_t>(y + kernel.centre_y) -
                                static_cast<std::ptrdiff_t>(j),
                            size.height);
                        if (std::isfinite(plane[sy * size.width + sx])) {
                            usable += kernel.at(i, j);
                        }
                    }
                }
                share = usable / total(kernel);
            }
            const double ulp = std::abs(static_cast<double>(static_cast<float>(want))) *
                               std::numeric_limits<float>::epsilon();
            const double bound =
                0.5 * ulp + 1e-300 +
                (share > 0.0
                     ? allowance * weights * largest_within(input, size, kernel, x, y) / share
                     : 0.0);
            // Written so that a NaN result fails.
            if (!(std::abs(static_cast<long double>(got) - want) <= bound)) {
                if (wrong < 5) {
                    UNSCOPED_INFO("at " << x << ", " << y << ": " << got << " instead of "
                                        << static_cast<double>(want) << " (bound " << bound << ")");
                }
                ++wrong;
            }
        }
    }
    CHECK(wrong == 0);
}

/// The allowance of the direct sums: (n + 1) 2^-53 per tap, generously above.
double direct_allowance(const Kernel2d& kernel) {
    return static_cast<double>(kernel.weights.size() + 1) * 0x1p-52;
}

constexpr double tiled_allowance = 4e-8;

std::vector<float> plane_of(const Image& image, std::size_t channel) {
    const auto plane = image.plane(channel);
    return {plane.begin(), plane.end()};
}

/// Whether two images have the same size and the same samples, bit for bit; the headers aside.
bool same_samples(const Image& a, const Image& b) {
    Image x = a;
    Image y = b;
    x.metadata() = {};
    y.metadata() = {};
    return starbench::test::identical(x, y);
}

Kernel2d asymmetric_kernel() {
    Kernel2d kernel;
    kernel.width = 5;
    kernel.height = 3;
    kernel.centre_x = 1;
    kernel.centre_y = 2;
    kernel.weights = {0.5, 1.0, 0.0,  -0.25, 2.0, 0.0, 3.0, 0.75,
                      1.5, 0.1, -1.0, 0.2,   0.4, 0.3, 0.6};
    return kernel;
}

} // namespace

TEST_CASE("convolution: the declaration", "[convolution]") {
    const starbench::ProcessDeclaration& declaration = convolution().declaration();
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK(declaration.keeps_flux_scale);
    CHECK(declaration.changes_flux_scale_with);
    CHECK(declaration.uses_images);
    CHECK_FALSE(declaration.settles_images);
    CHECK(declaration.layer_without_images);
    CHECK(declaration.images_of_any_size);
    CHECK(declaration.reduced_preview == starbench::ReducedPreview::scaled);
    REQUIRE(declaration.gpu);
    CHECK(declaration.gpu->tolerance == 0.0);
    REQUIRE(declaration.fast_gpu);
    CHECK(declaration.fast_gpu->tolerance == starbench::detail::fast_convolution_tolerance);
    CHECK(declaration.fast_gpu->outlier_fraction == 0.0);
    CHECK_FALSE(declaration.fast_gpu->may_be_kept);
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    CHECK(identifiers == std::vector<std::string>{"kernel", "radius", "shape", "aspect_ratio",
                                                  "rotation", "matrix", "kernel_image",
                                                  "kernel_centre", "remove_background",
                                                  "keep_brightness", "result"});
    // The defaults are complete: an adjustment layer can be made with them.
    CHECK_FALSE(convolution().check(convolution().default_parameters()));
    CHECK_FALSE(convolution().needs_images(convolution().default_parameters()));
    // Only a shape with Keep brightness scales on a reduced copy.
    CHECK(starbench::reduced_preview_with(shape(3.0, 1.5)) == starbench::ReducedPreview::scaled);
    ParameterSet dark = shape(3.0, 1.5);
    dark.set("keep_brightness", false);
    CHECK(starbench::reduced_preview_with(dark) == starbench::ReducedPreview::full);
    CHECK(starbench::reduced_preview_with(matrix("1 1 1")) == starbench::ReducedPreview::full);
    CHECK(starbench::reduced_preview_with(kernel_image("PSF")) == starbench::ReducedPreview::full);
    // Every template passes as a matrix.
    const auto& text =
        std::get<starbench::TextParameter>(declaration.find_parameter("matrix")->kind);
    CHECK(text.examples.size() == text.example_labels.size());
    for (const std::string& example : text.examples) {
        CAPTURE(example);
        CHECK_FALSE(convolution().check(matrix(example)));
    }
}

TEST_CASE("convolution: the reach of a shape", "[convolution]") {
    // The reach in radii from Q(2 / k, T) = exp(-8), as the plan of the process lists it.
    const std::vector<std::pair<double, double>> table = {{0.5, 52.1}, {0.75, 18.4}, {1.0, 10.4},
                                                          {1.5, 5.62}, {2.0, 4.0},   {3.0, 2.76},
                                                          {4.0, 2.25}, {6.0, 1.80},  {10.0, 1.48}};
    for (const auto& [k, radii] : table) {
        CAPTURE(k);
        CHECK(std::abs(kernels::shape_reach_radii(k) - radii) < 0.006 * radii);
    }
    CHECK(kernels::shape_reach_radii(2.0) == 4.0);
    // k = 1 has the closed form Q(2, T) = (1 + T) exp(-T): the weight beyond the reach is exp(-8).
    const double t = kernels::shape_reach_radii(1.0);
    CHECK(std::abs((1.0 + t) * std::exp(-t) - std::exp(-8.0)) < 1e-12);
    // Shape 2 and aspect ratio 1 reach ceil(4 radius), as Gaussian Blur.
    CHECK(kernels::shape_reach(2.5, 2.0, 1.0, 37.0).x == 10);
    CHECK(kernels::shape_reach(2.5, 2.0, 1.0, 37.0).y == 10);
    // Turned by 90 degrees, the long axis is upright.
    const auto upright = kernels::shape_reach(10.0, 2.0, 0.2, 90.0);
    CHECK(upright.x == 8);
    CHECK(upright.y == 40);
    // At most 1024 pixels: refused with what to change, also by apply.
    CHECK_FALSE(convolution().check(shape(250.0, 2.0)));
    CHECK_FALSE(convolution().check(shape(19.6, 0.5)));
    const auto problem = convolution().check(shape(20.0, 0.5));
    REQUIRE(problem);
    CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("1024"));
    CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("Radius"));
    Image image = random_image(8, 8, 1, 1);
    const Image before = image;
    CHECK_THROWS_AS(convolution().apply(image, shape(20.0, 0.5)), starbench::ParameterError);
    CHECK(starbench::test::identical(image, before));
}

TEST_CASE("convolution: the matrix is read as written", "[convolution]") {
    const auto read = [](const std::string& text) {
        const auto parsed = kernels::parse_matrix(text);
        REQUIRE(std::holds_alternative<kernels::Matrix>(parsed));
        return std::get<kernels::Matrix>(parsed);
    };
    const auto mistake = [](const std::string& text) {
        const auto parsed = kernels::parse_matrix(text);
        REQUIRE(std::holds_alternative<kernels::MatrixMistake>(parsed));
        return std::get<kernels::MatrixMistake>(parsed);
    };
    const std::vector<double> binomial{1, 2, 1, 2, 4, 2, 1, 2, 1};
    for (const std::string text :
         {"1 2 1\n2 4 2\n1 2 1", "1 2 1; 2 4 2; 1 2 1", "1\t2\t1\r\n2\t4\t2\r\n1\t2\t1\n",
          "1, 2, 1\n2, 4, 2\n1, 2, 1", "  1 2 1 ;\n\n 2 4 2;1 2 1;", "+1 2e0 1.0\n2 4 2\n1 2 1"}) {
        CAPTURE(text);
        const kernels::Matrix m = read(text);
        CHECK(m.rows == 3);
        CHECK(m.columns == 3);
        CHECK(m.weights == binomial);
    }
    const kernels::Matrix wide = read("1 4 6 4 1");
    CHECK(wide.rows == 1);
    CHECK(wide.columns == 5);
    CHECK(read("-0.5").weights == std::vector<double>{-0.5});
    // A decimal comma is refused where it stands, with a word on the point.
    const auto comma = mistake("1 0,5 1");
    CHECK(comma.offset == 3);
    CHECK_THAT(comma.message, Catch::Matchers::ContainsSubstring("point"));
    CHECK(mistake("1,2 1").offset == 1);
    CHECK(mistake("1 2 1\n2 4\n1 2 1").offset == 6);
    CHECK_THAT(mistake("1 2 1\n2 4\n1 2 1").message, Catch::Matchers::ContainsSubstring("row 2"));
    CHECK_THAT(mistake("1 2").message, Catch::Matchers::ContainsSubstring("odd"));
    CHECK_THAT(mistake("1 2 1\n1 2 1").message, Catch::Matchers::ContainsSubstring("odd"));
    CHECK(mistake("").offset == 0);
    CHECK(mistake(" \n ;").offset == 4);
    CHECK_THAT(mistake("0 0 0").message, Catch::Matchers::ContainsSubstring("0"));
    CHECK(mistake("1 x 1").offset == 2);
    CHECK(mistake("1 inf 1").offset == 2);
    CHECK(mistake("1, ").offset == 1);
    std::string seventeen;
    for (int i = 0; i < 17; ++i) {
        seventeen += "1 ";
    }
    CHECK_THAT(mistake(seventeen).message, Catch::Matchers::ContainsSubstring("15"));
    std::string tall;
    for (int i = 0; i < 17; ++i) {
        tall += "1\n";
    }
    CHECK(mistake(tall).offset == 30);
    // The process says where, as Pixel Math does.
    const auto problem = convolution().check_problem(matrix("1 2 1\n2 4,2 2\n1 2 1"));
    REQUIRE(problem);
    REQUIRE(problem->position);
    CHECK(problem->position->parameter == "matrix");
    CHECK(problem->position->offset == 9);
    CHECK_THAT(problem->message, Catch::Matchers::ContainsSubstring("character 10"));
    // An unused matrix is not checked.
    ParameterSet unused = matrix("1 2");
    unused.set("kernel", std::string("shape"));
    CHECK_FALSE(convolution().check(unused));
}

TEST_CASE("convolution: the public kernel is the one the computation uses", "[convolution]") {
    // Shapes, also the Gaussian computed as two passes, and matrices, with and without Keep
    // brightness: the weights of kernels_for bit for bit.
    std::vector<ParameterSet> sets{shape(2.0, 2.0),
                                   shape(3.5, 0.8, 0.4, 30.0),
                                   shape(1.2, 6.0, 0.7, 120.0),
                                   matrix("1 2 3\n4 5 6\n7 8 10"),
                                   matrix("0 1 0\n1 -4 1\n0 1 0"),
                                   matrix("1 4 6 4 1")};
    for (ParameterSet parameters : sets) {
        for (const bool keep : {true, false}) {
            parameters.set("keep_brightness", keep);
            const Kernel2d expected = kernels::kernels_for(parameters, nullptr, 3).front();
            const starbench::ConvolutionKernel kernel = starbench::convolution_kernel(parameters);
            CHECK(kernel.stride == 1);
            CHECK(kernel.width == expected.width);
            CHECK(kernel.height == expected.height);
            CHECK(kernel.centre_x == expected.centre_x);
            CHECK(kernel.centre_y == expected.centre_y);
            CHECK(kernel.columns == expected.width);
            CHECK(kernel.rows == expected.height);
            CHECK(kernel.weights == expected.weights);
            // A kernel that fits is not sampled.
            CHECK(starbench::convolution_kernel(parameters, std::max(kernel.columns, kernel.rows))
                      .weights == expected.weights);
        }
    }
    // The Gaussian that is computed as two passes: the product of the weights of the passes
    // (gaussian_kernel), times the sum of the weights in two dimensions without Keep brightness.
    for (const double radius : {0.7, 2.0, 5.5}) {
        for (const bool keep : {true, false}) {
            CAPTURE(radius, keep);
            ParameterSet parameters = shape(radius, 2.0);
            parameters.set("keep_brightness", keep);
            const starbench::ConvolutionKernel kernel = starbench::convolution_kernel(parameters);
            const std::vector<double> pass = starbench::detail::gaussian_kernel(radius).weights;
            const std::size_t reach = pass.size() - 1;
            REQUIRE(kernel.width == 2 * reach + 1);
            REQUIRE(kernel.height == 2 * reach + 1);
            double line = 0.0;
            for (std::size_t k = 0; k <= 2 * reach; ++k) {
                const double d = static_cast<double>(k) - static_cast<double>(reach);
                line += std::exp(-0.5 * d * d / (radius * radius));
            }
            const double factor = keep ? 1.0 : line * line;
            const auto weight = [&](std::size_t i) {
                return pass[i >= reach ? i - reach : reach - i];
            };
            for (std::size_t j = 0; j < kernel.height; ++j) {
                for (std::size_t i = 0; i < kernel.width; ++i) {
                    CHECK(kernel.at(i, j) == Catch::Approx(weight(i) * weight(j) * factor)
                                                 .epsilon(1e-12)
                                                 .margin(1e-300));
                }
            }
        }
    }
    // Row 0 at the top, as written.
    const starbench::ConvolutionKernel written = [] {
        ParameterSet parameters = matrix("1 2 3\n4 5 6\n7 8 10");
        parameters.set("keep_brightness", false);
        return starbench::convolution_kernel(parameters);
    }();
    CHECK(written.at(2, 0) == 3.0);
    CHECK(written.at(0, 2) == 7.0);

    // A large shape sampled: the weights at taps stride apart, up to one factor, the centre
    // among them; at most the samples asked for along a side.
    ParameterSet wide = shape(20.0, 1.5, 0.5, 20.0);
    const starbench::ConvolutionKernel full = starbench::convolution_kernel(wide);
    const starbench::ConvolutionKernel sampled = starbench::convolution_kernel(wide, 31);
    CHECK(sampled.width == full.width);
    CHECK(sampled.height == full.height);
    CHECK(sampled.centre_x == full.centre_x);
    REQUIRE(sampled.stride > 1);
    CHECK(sampled.columns <= 31);
    CHECK(sampled.rows <= 31);
    // The smallest stride that fits.
    const std::size_t farthest = std::max(full.centre_x, full.centre_y);
    CHECK(farthest / sampled.stride <= 15);
    CHECK(farthest / (sampled.stride - 1) > 15);
    const double factor = full.at(full.centre_x, full.centre_y) /
                          sampled.at(sampled.centre_column, sampled.centre_row);
    for (std::size_t j = 0; j < sampled.rows; ++j) {
        for (std::size_t i = 0; i < sampled.columns; ++i) {
            const std::size_t x =
                full.centre_x + i * sampled.stride - sampled.centre_column * sampled.stride;
            const std::size_t y =
                full.centre_y + j * sampled.stride - sampled.centre_row * sampled.stride;
            CHECK(sampled.at(i, j) * factor ==
                  Catch::Approx(full.at(x, y)).epsilon(1e-12).margin(1e-300));
        }
    }
    // The largest shape is sampled to a few thousand weights.
    const starbench::ConvolutionKernel largest =
        starbench::convolution_kernel(shape(250.0, 2.0), 94);
    CHECK(largest.width == 2001);
    CHECK(largest.columns <= 94);
    CHECK(largest.weights.size() <= 94 * 94);

    // Refused as the process refuses, and for a kernel image.
    CHECK_THROWS_AS(starbench::convolution_kernel(matrix("1 2")), starbench::ParameterError);
    CHECK_THROWS_AS(starbench::convolution_kernel(kernel_image("PSF")), ProcessError);
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    CHECK_THROWS_AS(starbench::convolution_kernel(blur->default_parameters()),
                    starbench::ParameterError);

    // The text of a matrix is read as the process reads it, with its message and place.
    const auto read = starbench::read_convolution_matrix("1 2 1; 2 4 2; 1 2 1");
    REQUIRE(std::holds_alternative<starbench::ConvolutionMatrix>(read));
    CHECK(std::get<starbench::ConvolutionMatrix>(read).weights ==
          std::vector<double>{1, 2, 1, 2, 4, 2, 1, 2, 1});
    const std::string wrong = "1 2 1\n2 4,2 2\n1 2 1";
    const auto refused = starbench::read_convolution_matrix(wrong);
    REQUIRE(std::holds_alternative<starbench::ConvolutionMatrixMistake>(refused));
    const auto problem = convolution().check_problem(matrix(wrong));
    REQUIRE(problem);
    REQUIRE(problem->position);
    CHECK(std::get<starbench::ConvolutionMatrixMistake>(refused).message == problem->message);
    CHECK(std::get<starbench::ConvolutionMatrixMistake>(refused).offset ==
          problem->position->offset);
}

TEST_CASE("convolution: shape 2 with aspect ratio 1 is Gaussian Blur bit for bit",
          "[convolution]") {
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    for (const double radius : {0.3, 1.0, 2.7, 13.0, 101.5}) {
        CAPTURE(radius);
        const Image original = starbench::test::varied_image(57, 43, 3, 7);
        Image blurred = original;
        ParameterSet gaussian = blur->default_parameters();
        gaussian.set("radius", radius);
        blur->apply(blurred, gaussian);
        Image convolved_image = original;
        convolution().apply(convolved_image, shape(radius, 2.0, 1.0, 45.0));
        CHECK(starbench::test::identical(convolved_image, blurred));
    }
    // Without Keep brightness, the sum of the weights times as bright; the same kernel the
    // general way agrees.
    const Image original = random_image(40, 30, 1, 3, true);
    Image dark = original;
    ParameterSet parameters = shape(1.5, 2.0);
    parameters.set("keep_brightness", false);
    convolution().apply(dark, parameters);
    const Kernel2d kernel = kernels::shape_kernel(1.5, 2.0, 1.0, 0.0, false);
    check_against_reference(plane_of(dark, 0), plane_of(original, 0),
                            Size{.width = 40, .height = 30}, kernel, 1e-7);
}

TEST_CASE("convolution: both ways against the direct sums in long double", "[convolution]") {
    struct Case {
        const char* name;
        Kernel2d kernel;
        Size size;
        bool with_nan;
    };
    std::vector<Case> cases;
    cases.push_back({"asymmetric", asymmetric_kernel(), {31, 23}, false});
    cases.push_back({"asymmetric with NaN", asymmetric_kernel(), {31, 23}, true});
    cases.push_back({"ellipse", kernels::shape_kernel(2.0, 1.5, 0.4, 30.0, true), {45, 37}, true});
    cases.push_back(
        {"flat top, dark", kernels::shape_kernel(3.0, 6.0, 0.7, 120.0, false), {40, 33}, true});
    cases.push_back(
        {"high-pass",
         kernels::matrix_kernel(
             std::get<kernels::Matrix>(kernels::parse_matrix("1 1 1\n1 -8 1\n1 1 1")), true),
         {29, 31},
         true});
    // Larger than the plane, and a plane one pixel wide.
    cases.push_back(
        {"larger than the plane", kernels::shape_kernel(4.0, 1.0, 1.0, 0.0, true), {9, 7}, true});
    cases.push_back(
        {"one pixel wide", kernels::shape_kernel(2.0, 3.0, 0.5, 10.0, true), {1, 40}, true});
    cases.push_back({"one pixel high, asymmetric", asymmetric_kernel(), {33, 1}, false});
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const Image image =
            random_image(c.size.width, c.size.height, 1, 11, c.with_nan, -0.2F, 1.3F);
        const std::vector<float> plane = plane_of(image, 0);
        {
            INFO("direct");
            check_against_reference(convolved(plane, c.size, c.kernel, ConvolutionWay::direct),
                                    plane, c.size, c.kernel, direct_allowance(c.kernel));
        }
        {
            INFO("tiled");
            check_against_reference(convolved(plane, c.size, c.kernel, ConvolutionWay::tiled),
                                    plane, c.size, c.kernel, tiled_allowance);
        }
    }
}

TEST_CASE("convolution: the process takes the tiled way for large kernels", "[convolution]") {
    const ParameterSet parameters = shape(8.0, 1.5, 0.8, 20.0);
    const Kernel2d kernel = kernels::shape_kernel(8.0, 1.5, 0.8, 20.0, true);
    const Size size{.width = 150, .height = 110};
    CHECK(starbench::detail::convolution_way(
              kernel, starbench::detail::PlaneSize{.width = size.width, .height = size.height}) ==
          ConvolutionWay::tiled);
    CHECK(starbench::detail::convolution_way(
              asymmetric_kernel(),
              starbench::detail::PlaneSize{.width = size.width, .height = size.height}) ==
          ConvolutionWay::direct);
    // The tiled way costs one transform per dense range of magnitudes (2^6 wide, not aligned
    // with these planes): a 31 x 31 kernel on 6000 x 4000 samples is tiled for one range and
    // summed directly for six.
    std::vector<float> spread(size.count());
    std::mt19937 generator(9);
    std::uniform_real_distribution<float> exponent(0.0F, 36.0F);
    for (float& v : spread) {
        v = std::exp2(-exponent(generator));
    }
    CHECK(starbench::detail::dense_magnitude_ranges(spread, ExecutionContext{}) >= 6);
    CHECK(starbench::detail::dense_magnitude_ranges(std::vector<float>(50, 0.0F),
                                                    ExecutionContext{}) == 1);
    CHECK(starbench::detail::dense_magnitude_ranges(std::vector<float>(50, 0.3F),
                                                    ExecutionContext{}) == 1);
    Kernel2d mean;
    mean.width = 31;
    mean.height = 31;
    mean.centre_x = 15;
    mean.centre_y = 15;
    mean.weights.assign(31 * 31, 1.0);
    const starbench::detail::PlaneSize large{.width = 6000, .height = 4000};
    CHECK(starbench::detail::convolution_way(mean, large, 1) == ConvolutionWay::tiled);
    CHECK(starbench::detail::convolution_way(mean, large, 6) == ConvolutionWay::direct);
    const Image original = random_image(size.width, size.height, 3, 5, true);
    Image image = original;
    convolution().apply(image, parameters);
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        check_against_reference(plane_of(image, c), plane_of(original, c), size, kernel,
                                tiled_allowance);
        // And within the bound of the direct sums of the same kernel.
        const std::vector<float> direct =
            convolved(plane_of(original, c), size, kernel, ConvolutionWay::direct);
        std::size_t far = 0;
        for (std::size_t i = 0; i < direct.size(); ++i) {
            const float got = image.plane(c)[i];
            if (std::isfinite(direct[i]) &&
                std::abs(got - direct[i]) > 2e-7F * std::max(1.0F, std::abs(direct[i]))) {
                ++far;
            }
        }
        CHECK(far == 0);
    }
}

TEST_CASE("convolution: kernels of at most 120 taps are summed directly on every plane",
          "[convolution]") {
    // taps_always_direct lets a run skip measuring the planes (dense_magnitude_ranges): for such
    // kernels convolution_way gives the direct way whatever the size and the ranges.
    REQUIRE(starbench::detail::taps_always_direct() == 120);
    const auto kernel_of = [](std::size_t width, std::size_t height, std::size_t taps) {
        Kernel2d kernel;
        kernel.width = width;
        kernel.height = height;
        kernel.centre_x = width / 2;
        kernel.centre_y = height / 2;
        kernel.weights.assign(width * height, 0.0);
        for (std::size_t t = 0; t < taps; ++t) {
            kernel.weights[t * (width * height) / taps] = 1.0 + static_cast<double>(t);
        }
        return kernel;
    };
    std::vector<Kernel2d> kernels;
    for (const auto& [width, height] :
         std::vector<std::pair<std::size_t, std::size_t>>{{1, 120},
                                                          {120, 1},
                                                          {11, 11},
                                                          {10, 12},
                                                          {12, 10},
                                                          {15, 8},
                                                          {31, 31},
                                                          {2049, 2049},
                                                          {2049, 1},
                                                          {1, 2049}}) {
        for (const std::size_t taps : {std::size_t{1}, std::size_t{60}, std::size_t{120}}) {
            if (taps <= width * height) {
                kernels.push_back(kernel_of(width, height, taps));
            }
        }
    }
    std::vector<starbench::detail::PlaneSize> sizes;
    for (const std::size_t width :
         {1U, 2U, 17U, 32U, 33U, 63U, 64U, 100U, 1000U, 6000U, 16384U, 1U << 20U}) {
        for (const std::size_t height : {1U, 5U, 32U, 64U, 999U, 4000U, 1U << 16U}) {
            sizes.push_back(starbench::detail::PlaneSize{.width = width, .height = height});
        }
    }
    std::size_t checked = 0;
    for (const Kernel2d& kernel : kernels) {
        for (const auto& size : sizes) {
            for (const std::size_t ranges : {0U, 1U, 2U, 6U, 40U}) {
                CAPTURE(kernel.width, kernel.height, size.width, size.height, ranges);
                CHECK(starbench::detail::convolution_way(kernel, size, ranges) ==
                      ConvolutionWay::direct);
                ++checked;
            }
        }
    }
    WARN(checked << " kernels, sizes and ranges took the direct way");
    // Beyond it the tiled way can be cheaper: a dense 15 x 15 kernel on a large plane of one
    // range.
    CHECK(starbench::detail::convolution_way(
              kernel_of(15, 15, 225), starbench::detail::PlaneSize{.width = 6000, .height = 4000},
              1) == ConvolutionWay::tiled);
}

TEST_CASE("convolution: the device takes images whose sides its positions hold", "[convolution]") {
    // The kernels of the device compute positions as 32-bit signed integers and mirror with a
    // period of twice a side: sides of up to 2^30 pixels; larger images are the CPU's.
    using starbench::detail::device_takes_image;
    CHECK(device_takes_image(std::size_t{1} << 30U, 1));
    CHECK(device_takes_image(1, std::size_t{1} << 30U));
    CHECK_FALSE(device_takes_image((std::size_t{1} << 30U) + 1, 1));
    CHECK_FALSE(device_takes_image(1, std::size_t{1} << 31U));
}

TEST_CASE("convolution: large tiles agree with the direct sums on any number of threads",
          "[convolution]") {
    // A kernel of more than 512 taps across needs tiles of at least 1024 x 1024, which are
    // computed one after another with their lines on the threads.
    const Size size{.width = 200, .height = 170};
    const Kernel2d kernel = kernels::shape_kernel(70.0, 2.0, 0.95, 20.0, true);
    REQUIRE(kernel.width > 512);
    const Image image = random_image(size.width, size.height, 1, 17, true);
    const std::vector<float> plane = plane_of(image, 0);
    const std::vector<float> one = convolved(plane, size, kernel, ConvolutionWay::tiled, 1);
    const std::vector<float> many = convolved(plane, size, kernel, ConvolutionWay::tiled, 5);
    CHECK(std::equal(one.begin(), one.end(), many.begin(), many.end(), [](float a, float b) {
        return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
    }));
    const std::vector<float> direct = convolved(plane, size, kernel, ConvolutionWay::direct);
    std::size_t far = 0;
    for (std::size_t i = 0; i < direct.size(); ++i) {
        if (std::isnan(plane[i])) {
            far += std::isnan(one[i]) ? 0U : 1U;
            continue;
        }
        // Weights of at least 0 divided by their sum: S = 1, M at most 1.3; the share of usable
        // samples is at least 0.9 here.
        far += std::abs(one[i] - direct[i]) >
                       1.2e-7F * std::abs(direct[i]) + static_cast<float>(4e-8 * 1.3 / 0.9)
                   ? 1U
                   : 0U;
    }
    CHECK(far == 0);
}

TEST_CASE("convolution: a sample a million times brighter keeps faint results exact",
          "[convolution]") {
    // The error of the transform is relative to the largest sample transformed together; the
    // ranges of magnitudes keep a bright block out of the results beyond its reach, which must
    // stay within the bound relative to their own neighbourhood.
    const Size size{.width = 300, .height = 260};
    std::vector<float> plane(size.count(), 1.0F);
    std::mt19937 generator(3);
    std::uniform_real_distribution<float> noise(0.5F, 1.5F);
    for (float& v : plane) {
        v = noise(generator);
    }
    for (std::size_t y = 10; y < 50; ++y) {
        for (std::size_t x = 10; x < 50; ++x) {
            plane[y * size.width + x] = 1e6F;
        }
    }
    plane[200 * size.width + 30] = 1e6F; // a lone one, added tap by tap
    const Kernel2d kernel = kernels::shape_kernel(3.0, 1.0, 1.0, 0.0, true);
    REQUIRE(starbench::detail::convolution_way(
                kernel, starbench::detail::PlaneSize{.width = size.width, .height = size.height}) ==
            ConvolutionWay::tiled);
    const std::vector<float> result = convolved(plane, size, kernel, ConvolutionWay::tiled);
    check_against_reference(result, plane, size, kernel, tiled_allowance);
    // Far from the bright samples the results are as good as their floats: within one unit in
    // the last place, which a bound relative to the tile's brightest sample (1e6 times 3.6e-10)
    // would not promise.
    const std::vector<double> input(plane.begin(), plane.end());
    const std::vector<long double> expected =
        starbench::test::general_convolution(input, size, reference_kernel(kernel), 1.0L);
    std::size_t checked = 0;
    for (std::size_t y = 100; y < 180; ++y) {
        for (std::size_t x = 100; x < 190; ++x) {
            const std::size_t i = y * size.width + x;
            const auto want = static_cast<float>(expected[i]);
            CHECK(std::abs(result[i] - want) <= std::abs(want) * 1.2e-7F);
            ++checked;
        }
    }
    CHECK(checked > 0);
}

TEST_CASE("convolution: level surfaces, high-passes and zeros", "[convolution]") {
    const Size size{.width = 200, .height = 150};
    const std::vector<float> level(size.count(), 0.37F);
    const Kernel2d big = kernels::shape_kernel(6.0, 1.2, 0.6, 75.0, true);
    const Kernel2d small = kernels::shape_kernel(1.0, 3.0, 0.5, 10.0, true);
    // A level surface stays level: exactly by the direct sums, within a unit of the float by the
    // transform.
    for (const float v : convolved(level, size, small, ConvolutionWay::direct)) {
        REQUIRE(v == 0.37F);
    }
    for (const float v : convolved(level, size, big, ConvolutionWay::tiled)) {
        REQUIRE(std::abs(v - 0.37F) <= 0.37F * 1.2e-7F);
    }
    // A high-pass gives 0 on it.
    const Kernel2d laplacian = kernels::matrix_kernel(
        std::get<kernels::Matrix>(kernels::parse_matrix("0 1 0\n1 -4 1\n0 1 0")), true);
    CHECK_FALSE(laplacian.divided_by_sum);
    for (const float v : convolved(level, size, laplacian, ConvolutionWay::direct)) {
        REQUIRE(v == 0.0F);
    }
    // Zeros beyond the reach of every other sample stay exactly 0, on both ways.
    std::vector<float> spot(size.count(), 0.0F);
    for (std::size_t y = 60; y < 90; ++y) {
        for (std::size_t x = 20; x < 50; ++x) {
            spot[y * size.width + x] = 0.8F;
        }
    }
    for (const ConvolutionWay way : {ConvolutionWay::direct, ConvolutionWay::tiled}) {
        const std::vector<float> result = convolved(spot, size, big, way);
        const auto reach = kernels::shape_reach(6.0, 1.2, 0.6, 75.0);
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const bool far = x >= 50 + reach.x || y >= 90 + reach.y || y + reach.y < 60;
                if (far) {
                    REQUIRE(result[y * size.width + x] == 0.0F);
                }
            }
        }
    }
}

TEST_CASE("convolution: a bright pixel turns into the kernel as written", "[convolution]") {
    // True convolution: the matrix appears as it is written, row 0 at the top.
    Image image(9, 7, 1);
    image.plane(0)[3 * 9 + 4] = 1.0F;
    ParameterSet parameters = matrix("1 2 3\n4 5 6\n7 8 9");
    parameters.set("keep_brightness", false);
    convolution().apply(image, parameters);
    for (std::size_t j = 0; j < 3; ++j) {
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(image.plane(0)[(2 + j) * 9 + 3 + i] == static_cast<float>(1 + 3 * j + i));
        }
    }
    CHECK(image.plane(0)[0] == 0.0F);
    // An asymmetric kernel with its centre off the middle, on both ways.
    const Kernel2d kernel = asymmetric_kernel();
    const Size size{.width = 11, .height = 9};
    std::vector<float> dot(size.count(), 0.0F);
    dot[4 * 11 + 5] = 1.0F;
    for (const ConvolutionWay way : {ConvolutionWay::direct, ConvolutionWay::tiled}) {
        const std::vector<float> result = convolved(dot, size, kernel, way);
        for (std::size_t j = 0; j < kernel.height; ++j) {
            for (std::size_t i = 0; i < kernel.width; ++i) {
                const std::size_t x = 5 + i - kernel.centre_x;
                const std::size_t y = 4 + j - kernel.centre_y;
                CHECK(std::abs(result[y * 11 + x] - static_cast<float>(kernel.at(i, j))) < 1e-6F);
            }
        }
    }
    // Rotation turns anticlockwise as shown: at 30 degrees the long axis runs to the upper
    // right (y down).
    Image star(41, 41, 1);
    star.plane(0)[20 * 41 + 20] = 1.0F;
    convolution().apply(star, shape(4.0, 2.0, 0.25, 30.0));
    const auto at = [&](int dx, int dy) {
        return star.plane(0)[static_cast<std::size_t>((20 + dy) * 41 + 20 + dx)];
    };
    CHECK(at(7, -4) > 10.0F * at(7, 4));
    CHECK(at(-7, 4) > 10.0F * at(-7, -4));
    CHECK(at(7, -4) == at(-7, 4));
}

TEST_CASE("convolution: samples without a value", "[convolution]") {
    const Size size{.width = 25, .height = 21};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    // A single usable sample among samples without a value: a kernel of weights of at least 0
    // gives it back, a high-pass gives 0, and one with Keep brightness off the sum of the
    // weights times it, as the reference does.
    std::vector<float> lone(size.count(), nan);
    lone[10 * 25 + 12] = 0.6F;
    lone[3 * 25 + 3] = inf;
    lone[3 * 25 + 4] = -inf;
    const Kernel2d smooth = kernels::shape_kernel(2.0, 1.5, 0.5, 40.0, true);
    const Kernel2d high = kernels::matrix_kernel(
        std::get<kernels::Matrix>(kernels::parse_matrix("-1 -1 -1\n-1 8 -1\n-1 -1 -1")), true);
    const Kernel2d dark = kernels::shape_kernel(2.0, 1.5, 0.5, 40.0, false);
    for (const ConvolutionWay way : {ConvolutionWay::direct, ConvolutionWay::tiled}) {
        CAPTURE(way == ConvolutionWay::tiled);
        const std::vector<float> a = convolved(lone, size, smooth, way);
        CHECK(std::abs(a[10 * 25 + 12] - 0.6F) < 1e-6F);
        CHECK(std::isnan(a[0]));
        CHECK(a[3 * 25 + 3] == inf);
        CHECK(a[3 * 25 + 4] == -inf);
        const std::vector<float> b = convolved(lone, size, high, way);
        CHECK(std::abs(b[10 * 25 + 12]) < 1e-6F);
        const std::vector<float> c = convolved(lone, size, dark, way);
        CHECK(std::abs(c[10 * 25 + 12] - 0.6F * static_cast<float>(total(dark))) <
              1e-5F * static_cast<float>(total(dark)));
    }
    // The rules against the reference on a field with holes, both kinds of kernel, both ways.
    Image holes = random_image(size.width, size.height, 1, 21, false, 0.1F, 1.0F);
    for (std::size_t i = 0; i < size.count(); i += 7) {
        holes.plane(0)[i] = i % 3 == 0 ? inf : nan;
    }
    const std::vector<float> plane = plane_of(holes, 0);
    for (const Kernel2d* kernel : {&smooth, &high, &dark}) {
        check_against_reference(convolved(plane, size, *kernel, ConvolutionWay::direct), plane,
                                size, *kernel, direct_allowance(*kernel));
        check_against_reference(convolved(plane, size, *kernel, ConvolutionWay::tiled), plane, size,
                                *kernel, tiled_allowance);
    }
}

TEST_CASE("convolution: a normalised result with little or no usable weight", "[convolution]") {
    // Next to samples without a value a kernel of weights of at least 0 divides by the weight of
    // the usable samples, which the tiled way finds as the sum of all weights less the transform
    // of the others: where that leaves little or nothing, the result is summed directly.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    // A small usable weight: the centre's 2^-60 on a sample of 2^-60, the weight 1 to its left
    // on a sample without a value, every other weight 2^-120 on 0. The exact result is about
    // 2^-60, and the allowance divided by the usable share about 4e-8 times 2^-60.
    const Size size{.width = 226, .height = 226};
    Image image(size.width, size.height, 1);
    image.at(100, 100) = 0x1p-60F;
    image.at(101, 100) = nan;
    image.at(150, 150) = 1.0F;
    Image weights(31, 31, 1);
    std::fill(weights.samples().begin(), weights.samples().end(), 0x1p-120F);
    weights.at(15, 15) = 0x1p-60F;
    weights.at(14, 15) = 1.0F;
    ParameterSet parameters = kernel_image("Weights");
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    const std::vector<Kernel2d> found = kernels::kernels_for(parameters, &weights, 1);
    REQUIRE(found.size() == 1);
    REQUIRE(starbench::detail::convolution_way(
                found[0], starbench::detail::PlaneSize{.width = size.width, .height = size.height},
                starbench::detail::dense_magnitude_ranges(image.plane(0), ExecutionContext{})) ==
            ConvolutionWay::tiled);
    Image result = image;
    convolution().apply(result, parameters, reading("Weights", weights));
    CHECK(std::abs(result.at(100, 100) - 0x1p-60F) <= 0x1p-60F * 1e-6F);
    check_against_reference(plane_of(result, 0), plane_of(image, 0), size, found[0],
                            tiled_allowance);
    // No usable weight: ones around a centre of 0, and one usable sample among samples without a
    // value. The reference and the direct sums give 0 there.
    Kernel2d ring;
    ring.width = 31;
    ring.height = 31;
    ring.centre_x = 15;
    ring.centre_y = 15;
    ring.weights.assign(31 * 31, 1.0 / 960.0);
    ring.weights[15 * 31 + 15] = 0.0;
    ring.divided_by_sum = true;
    const Size small{.width = 64, .height = 64};
    std::vector<float> lone(small.count(), nan);
    lone[30 * 64 + 30] = 1.0F;
    lone[50 * 64 + 10] = 0.5F;
    for (const ConvolutionWay way : {ConvolutionWay::direct, ConvolutionWay::tiled}) {
        CAPTURE(way == ConvolutionWay::tiled);
        const std::vector<float> got = convolved(lone, small, ring, way);
        CHECK(got[30 * 64 + 30] == 0.0F);
        check_against_reference(got, lone, small, ring,
                                way == ConvolutionWay::tiled ? tiled_allowance
                                                             : direct_allowance(ring));
    }
}

TEST_CASE("convolution: each kernel of a kernel image takes its own way", "[convolution]") {
    // A kernel image of two channels whose weights add up to 0: 1 and -1 side by side, summed
    // directly on every image (taps_always_direct), and 31 x 31 weights of 1 and -1 in a
    // checkerboard with 0 at the centre, which the tiled way computes for less on this image. On
    // a ramp of multiples of 2^-10 the direct sums of the second give 0 exactly away from the
    // borders and the transforms their rounding, so the bits show the way. Each channel's result
    // has the bits of its own way, whichever channel comes first.
    const Size size{.width = 400, .height = 300};
    const starbench::detail::PlaneSize plane_size{.width = size.width, .height = size.height};
    Image image(size.width, size.height, 2);
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                image.at(x, y, c) = 0.5F + static_cast<float>(x) / 1024.0F;
            }
        }
    }
    ParameterSet parameters = kernel_image("Weights");
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    parameters.set("keep_brightness", false);
    const auto same_bits = [](const std::vector<float>& a, const std::vector<float>& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](float x, float y) {
            return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
        });
    };
    for (const std::size_t small : {std::size_t{0}, std::size_t{1}}) {
        CAPTURE(small);
        const std::size_t dense = 1 - small;
        Image weights(31, 31, 2);
        weights.at(15, 15, small) = 1.0F;
        weights.at(14, 15, small) = -1.0F;
        for (std::size_t y = 0; y < 31; ++y) {
            for (std::size_t x = 0; x < 31; ++x) {
                weights.at(x, y, dense) = (x + y) % 2 == 0 ? 1.0F : -1.0F;
            }
        }
        weights.at(15, 15, dense) = 0.0F;
        const std::vector<Kernel2d> found = kernels::kernels_for(parameters, &weights, 2);
        REQUIRE(found.size() == 2);
        REQUIRE(starbench::detail::convolution_way(found[dense], plane_size,
                                                   starbench::detail::dense_magnitude_ranges(
                                                       image.plane(dense), ExecutionContext{})) ==
                ConvolutionWay::tiled);
        Image result = image;
        convolution().apply(result, parameters, reading("Weights", weights));
        for (const std::size_t c : {small, dense}) {
            CAPTURE(c);
            const std::vector<float> direct =
                convolved(plane_of(image, c), size, found[c], ConvolutionWay::direct);
            const std::vector<float> tiled =
                convolved(plane_of(image, c), size, found[c], ConvolutionWay::tiled);
            if (c == dense) {
                REQUIRE_FALSE(same_bits(direct, tiled));
            }
            CHECK(same_bits(plane_of(result, c), c == small ? direct : tiled));
        }
    }
}

TEST_CASE("convolution: Keep brightness divides weights whose sums pass the largest double",
          "[convolution]") {
    // Finite weights whose sum or sum of magnitudes is beyond the range of double are divided by
    // their sum all the same, and the decision whether that sum counts as 0 holds for them.
    Image level(5, 5, 1);
    std::fill(level.samples().begin(), level.samples().end(), 0.25F);
    for (const std::string text :
         {"1e308 1e308 1e308", "1e308 -1e308 1e308", "1.5e308 1.5e308 -1e308"}) {
        CAPTURE(text);
        const Kernel2d kernel = kernels::kernels_for(matrix(text), nullptr, 1).front();
        CHECK(kernel.divided_by_sum);
        CHECK(std::abs(total(kernel) - 1.0) < 1e-15);
        const auto parsed = kernels::parse_matrix(text);
        REQUIRE(std::holds_alternative<kernels::Matrix>(parsed));
        CHECK_FALSE(kernels::sum_counts_as_zero(std::get<kernels::Matrix>(parsed).weights));
        CHECK_FALSE(convolution().declaration().changes_flux_scale_with(matrix(text)));
        Image image = level;
        convolution().apply(image, matrix(text));
        for (const float v : image.samples()) {
            REQUIRE(std::abs(v - 0.25F) <= 0.25F * 2.4e-7F);
        }
    }
    // Their sum counts as 0 where it does for the same weights scaled down.
    CHECK(kernels::sum_counts_as_zero({1e308, -1e308, 1e308, -1e308}));
}

TEST_CASE("convolution: the order of the sums and the mirror rule", "[convolution]") {
    // 1 1 1 on 2^60, -2^60 and 1 (in the order of the taps): 1 at the middle in the order of the
    // taps, 0 in the other order.
    Image row(3, 1, 1);
    row.at(0, 0) = 1.0F;
    row.at(1, 0) = -0x1p60F;
    row.at(2, 0) = 0x1p60F;
    ParameterSet sums = matrix("1 1 1");
    sums.set("keep_brightness", false);
    Image summed = row;
    convolution().apply(summed, sums);
    CHECK(summed.at(1, 0) == 1.0F);
    // A tap three to the right of the centre on a row of three samples: mirrored twice at the
    // ends, a b c gives b a b, on both ways.
    Image abc(3, 1, 1);
    abc.at(0, 0) = 0.25F;
    abc.at(1, 0) = 0.5F;
    abc.at(2, 0) = 0.75F;
    Image mirrored = abc;
    convolution().apply(mirrored, matrix("1 0 0 0 0 0 0"));
    CHECK(plane_of(mirrored, 0) == std::vector<float>{0.5F, 0.25F, 0.5F});
    const Kernel2d far = kernels::kernels_for(matrix("1 0 0 0 0 0 0"), nullptr, 1).front();
    const std::vector<float> tiled =
        convolved(plane_of(abc, 0), Size{.width = 3, .height = 1}, far, ConvolutionWay::tiled);
    CHECK(std::abs(tiled[0] - 0.5F) < 1e-7F);
    CHECK(std::abs(tiled[1] - 0.25F) < 1e-7F);
    CHECK(std::abs(tiled[2] - 0.5F) < 1e-7F);
}

TEST_CASE("convolution: results", "[convolution]") {
    const Image original = random_image(20, 16, 3, 9, true);
    ParameterSet sobel = matrix("-1 0 1\n-2 0 2\n-1 0 1");
    Image computed = original;
    convolution().apply(computed, sobel);
    bool negative = false;
    for (const float v : computed.samples()) {
        negative = negative || v < 0.0F;
    }
    CHECK(negative);
    sobel.set("result", std::string("absolute"));
    Image absolute = original;
    convolution().apply(absolute, sobel);
    sobel.set("result", std::string("rescaled"));
    Image rescaled = original;
    convolution().apply(rescaled, sobel);
    float low = 1.0F;
    float high = 0.0F;
    for (std::size_t i = 0; i < computed.samples().size(); ++i) {
        const float in = original.samples()[i];
        if (!std::isfinite(in)) {
            CHECK(std::isnan(absolute.samples()[i]));
            CHECK(std::isnan(rescaled.samples()[i]));
            continue;
        }
        CHECK(absolute.samples()[i] == std::abs(computed.samples()[i]));
        low = std::min(low, rescaled.samples()[i]);
        high = std::max(high, rescaled.samples()[i]);
    }
    CHECK(low == 0.0F);
    CHECK(high == 1.0F);
    // An even result rescales to 0.
    Image level(8, 8, 1);
    std::fill(level.samples().begin(), level.samples().end(), 0.5F);
    convolution().apply(level, sobel);
    for (const float v : level.samples()) {
        CHECK(v == 0.0F);
    }
    // One range for all channels: the identity on 0 and 1 in one channel and on 2 and 4 in the
    // other gives 0 and 0.25, 0.5 and 1, not each channel stretched to 0 to 1 on its own.
    Image two(2, 1, 2);
    two.at(0, 0, 0) = 0.0F;
    two.at(1, 0, 0) = 1.0F;
    two.at(0, 0, 1) = 2.0F;
    two.at(1, 0, 1) = 4.0F;
    ParameterSet identity = matrix("1");
    identity.set("result", std::string("rescaled"));
    convolution().apply(two, identity);
    CHECK(plane_of(two, 0) == std::vector<float>{0.0F, 0.25F});
    CHECK(plane_of(two, 1) == std::vector<float>{0.5F, 1.0F});
}

TEST_CASE("convolution: kernel images", "[convolution]") {
    const Image image = random_image(30, 24, 3, 13);
    // A star of three channels on a sky, cut out off-centre.
    Image star(15, 13, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 13; ++y) {
            for (std::size_t x = 0; x < 15; ++x) {
                const double dx = static_cast<double>(x) - 9.0;
                const double dy = static_cast<double>(y) - 5.0;
                star.plane(c)[y * 15 + x] = static_cast<float>(
                    0.1 * static_cast<double>(c + 1) +
                    std::exp(-(dx * dx + dy * dy) / (2.0 * (1.0 + static_cast<double>(c)))));
            }
        }
    }
    ParameterSet parameters = kernel_image("Star");
    // The centroid of the bright part, the background subtracted, every channel normalised.
    {
        kernels::KernelImageFacts facts;
        const std::vector<Kernel2d> found = kernels::kernels_for(parameters, &star, 3, &facts);
        REQUIRE(found.size() == 3);
        CHECK(facts.centre_x == 9);
        CHECK(facts.centre_y == 5);
        REQUIRE(facts.background.size() == 3);
        CHECK(std::abs(facts.background[0] - 0.1) < 0.01);
        for (const Kernel2d& k : found) {
            CHECK(k.divided_by_sum);
            CHECK(std::abs(total(k) - 1.0) < 1e-12);
            CHECK(k.centre_x == 9);
        }
    }
    std::vector<std::string> messages;
    ExecutionContext context = reading("Star", star);
    context.messages = [&](std::string_view m) { messages.emplace_back(m); };
    Image convolved_image = image;
    convolution().apply(convolved_image, parameters, context);
    REQUIRE(messages.size() == 1);
    CHECK_THAT(messages[0], Catch::Matchers::ContainsSubstring("15 x 13"));
    CHECK_THAT(messages[0], Catch::Matchers::ContainsSubstring("(9, 5)"));
    const std::vector<Kernel2d> found = kernels::kernels_for(parameters, &star, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        check_against_reference(plane_of(convolved_image, c), plane_of(image, c),
                                Size{.width = 30, .height = 24}, found[c],
                                direct_allowance(found[c]));
    }
    // The middle pixel without a background: even sides lie half a pixel off.
    parameters.set("kernel_centre", std::string("image_centre"));
    parameters.set("remove_background", false);
    Image even(4, 6, 1);
    std::fill(even.samples().begin(), even.samples().end(), 1.0F);
    kernels::KernelImageFacts facts;
    const std::vector<Kernel2d> middle = kernels::kernels_for(parameters, &even, 3, &facts);
    CHECK(middle.size() == 1);
    CHECK(facts.centre_x == 2);
    CHECK(facts.centre_y == 3);
    CHECK(facts.background.empty());
    // A grey kernel serves a colour image.
    Image grey_result = image;
    convolution().apply(grey_result, parameters, reading("Star", even));
    // Refusals: channels, size, values, no centroid, a sum not above 0.
    const auto refused = [&](const Image& kernel, const ParameterSet& set, const char* words) {
        Image copy = image;
        CHECK_THROWS_WITH(convolution().apply(copy, set, reading("Star", kernel)),
                          Catch::Matchers::ContainsSubstring(words));
        CHECK(starbench::test::identical(copy, image));
    };
    refused(Image(5, 5, 2), parameters, "channels");
    const starbench::NamedImageSize two{.name = "Star", .size = {5, 5, 2}};
    CHECK(convolution().check_images(parameters, {30, 24, 3}, std::span(&two, 1)));
    const starbench::NamedImageSize huge{.name = "Star", .size = {2050, 5, 1}};
    CHECK(convolution().check_images(parameters, {30, 24, 3}, std::span(&huge, 1)));
    const starbench::NamedImageSize fits{.name = "Star", .size = {2049, 2049, 1}};
    CHECK_FALSE(convolution().check_images(parameters, {30, 24, 3}, std::span(&fits, 1)));
    Image holed = even;
    holed.plane(0)[3] = std::numeric_limits<float>::quiet_NaN();
    refused(holed, parameters, "without a value");
    ParameterSet centroid = parameters;
    centroid.set("kernel_centre", std::string("centroid"));
    centroid.set("remove_background", true);
    refused(even, centroid, "centroid");
    ParameterSet keep = parameters;
    Image negative(3, 3, 1);
    std::fill(negative.samples().begin(), negative.samples().end(), -1.0F);
    refused(negative, keep, "Keep brightness");
    keep.set("keep_brightness", false);
    Image fine = image;
    convolution().apply(fine, keep, reading("Star", negative));
    Image off(1, 1100, 1);
    off.plane(0)[1099] = 1.0F;
    refused(off, centroid, "1024");
    // Without a name the check asks for one.
    const auto problem = convolution().check(kernel_image(""));
    REQUIRE(problem);
    CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("kernel image"));
}

TEST_CASE("convolution: the magnitude and the rescaled result do not count as linear",
          "[convolution]") {
    const starbench::ProcessDeclaration& declaration = convolution().declaration();
    CHECK(declaration.keeps_linearity);
    const auto changes = declaration.changes_linearity_with;
    REQUIRE(changes);
    CHECK_FALSE(changes(convolution().default_parameters()));
    CHECK_FALSE(changes(matrix("0 -1 0\n-1 5 -1\n0 -1 0")));
    for (const char* result : {"absolute", "rescaled"}) {
        CAPTURE(result);
        ParameterSet edges = matrix("-1 0 1\n-2 0 2\n-1 0 1");
        edges.set("result", std::string(result));
        CHECK(changes(edges));
        ParameterSet image = kernel_image("Star");
        image.set("result", std::string(result));
        CHECK(changes(image));
        // A shape has no choice of the result: what the parameter holds does not count.
        ParameterSet round = convolution().default_parameters();
        round.set("result", std::string(result));
        CHECK_FALSE(changes(round));
        // keeps_linearity_with takes the declaration and the settings together.
        CHECK_FALSE(starbench::keeps_linearity_with(edges));
        CHECK_FALSE(starbench::keeps_linearity_with(image));
        CHECK(starbench::keeps_linearity_with(round));
    }
    CHECK(starbench::keeps_linearity_with(matrix("-1 0 1\n-2 0 2\n-1 0 1")));
    // A process without the callback says what its declaration says.
    const Process* blur = starbench::find_process("gaussian_blur");
    REQUIRE(blur != nullptr);
    CHECK(starbench::keeps_linearity_with(blur->default_parameters()));
    const Process* curves = starbench::find_process("curves");
    REQUIRE(curves != nullptr);
    CHECK_FALSE(starbench::keeps_linearity_with(curves->default_parameters()));
}

TEST_CASE("convolution: the flux calibration stays only where a unit keeps its meaning",
          "[convolution]") {
    const auto changes = convolution().declaration().changes_flux_scale_with;
    REQUIRE(changes);
    CHECK_FALSE(changes(convolution().default_parameters()));
    CHECK_FALSE(changes(matrix("1 2 1")));
    CHECK(changes(matrix("-1 0 1")));
    ParameterSet dark = convolution().default_parameters();
    dark.set("keep_brightness", false);
    CHECK(changes(dark));
    ParameterSet absolute = matrix("1 2 1");
    absolute.set("result", std::string("absolute"));
    CHECK(changes(absolute));
    CHECK_FALSE(changes(kernel_image("PSF")));
    // Applied: the keywords go with the settings that change the scale.
    Image image = random_image(12, 10, 1, 2);
    starbench::FluxScale scale;
    scale.channels.resize(1);
    scale.channels[0].zero_point = 20.0;
    scale.channels[0].pivot_wavelength = 550.0;
    scale.channels[0].passband = "invented";
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);
    Image kept = image;
    convolution().apply(kept, matrix("1 2 1"));
    CHECK(starbench::holds_flux_scale(kept.metadata()));
    Image removed = image;
    convolution().apply(removed, matrix("-1 0 1"));
    CHECK_FALSE(starbench::holds_flux_scale(removed.metadata()));
    // In a document, an adjustment layer whose settings change the scale removes it too.
    starbench::Document document(image);
    document.add_adjustment_layer(convolution(), matrix("1 2 1"), "Blur", 1);
    CHECK(starbench::holds_flux_scale(document.metadata()));
    document.add_adjustment_layer(convolution(), dark, "Brighter", 2);
    CHECK_FALSE(starbench::holds_flux_scale(document.metadata()));
    // Sharpening keeps it: a sum that does not count as 0, with negative weights.
    CHECK_FALSE(changes(matrix("-1 3 -1")));
}

TEST_CASE("convolution: a continued edit of an adjustment layer decides the flux calibration "
          "from the step's start",
          "[convolution]") {
    // One editing run of the parameters is one step, from the state before it to the last
    // parameters: whether the calibration holds follows the last parameters, whatever those in
    // between said.
    Image image = random_image(12, 10, 1, 2);
    starbench::FluxScale scale;
    scale.channels.resize(1);
    scale.channels[0].zero_point = 20.0;
    scale.channels[0].pivot_wavelength = 550.0;
    scale.channels[0].passband = "invented";
    scale.catalogue = "invented";
    starbench::write_flux_scale(image.metadata(), scale);
    using starbench::ParameterEdit;
    for (const auto& [between, last] : std::vector<std::pair<std::string, std::string>>{
             {"1 1 1", "-1 0 1"}, {"-1 0 1", "1 1 1"}, {"-1 0 1", "0 1 0"}, {"1 1 1", "1 4 1"}}) {
        CAPTURE(between, last);
        starbench::Document document(image);
        const starbench::LayerId id =
            document.add_adjustment_layer(convolution(), matrix("1 2 1"), "Blur", 1);
        REQUIRE(starbench::holds_flux_scale(document.metadata()));
        const std::size_t steps = document.history().size();
        document.set_adjustment_parameters(id, matrix(between), ParameterEdit::continue_step);
        CHECK(starbench::holds_flux_scale(document.metadata()) ==
              !convolution().declaration().changes_flux_scale_with(matrix(between)));
        document.set_adjustment_parameters(id, matrix(last), ParameterEdit::continue_step);
        CHECK(document.history().size() == steps + 1);
        CHECK(starbench::holds_flux_scale(document.metadata()) ==
              !convolution().declaration().changes_flux_scale_with(matrix(last)));
        // Undone, the header before the step; redone, the one of the last parameters.
        document.undo();
        CHECK(starbench::holds_flux_scale(document.metadata()));
        document.redo();
        CHECK(starbench::holds_flux_scale(document.metadata()) ==
              !convolution().declaration().changes_flux_scale_with(matrix(last)));
        // Back to the parameters before the run: the step goes, the header is the one before.
        starbench::Document again(image);
        const starbench::LayerId layer =
            again.add_adjustment_layer(convolution(), matrix("1 2 1"), "Blur", 1);
        again.set_adjustment_parameters(layer, matrix(between), ParameterEdit::continue_step);
        again.set_adjustment_parameters(layer, matrix(last), ParameterEdit::continue_step);
        again.set_adjustment_parameters(layer, matrix("1 2 1"), ParameterEdit::continue_step);
        CHECK(again.history().size() == steps);
        CHECK(starbench::holds_flux_scale(again.metadata()));
    }
}

TEST_CASE("convolution: threads, cancellation and progress", "[convolution]") {
    const Image original = starbench::test::varied_image(130, 90, 3, 4);
    const Image star = random_image(9, 7, 1, 5, false, 0.0F, 1.0F);
    // The results Absolute and Rescaled add a step over every channel after the convolution.
    ParameterSet absolute = matrix("-1 0 1\n-2 0 2\n-1 0 1");
    absolute.set("result", std::string("absolute"));
    ParameterSet rescaled = absolute;
    rescaled.set("result", std::string("rescaled"));
    for (const ParameterSet& parameters :
         {shape(2.0, 2.0), shape(1.2, 1.5, 0.5, 33.0), shape(9.0, 1.3, 0.7, 100.0),
          matrix("0 -1 0\n-1 5 -1\n0 -1 0"), kernel_image("Star"), absolute, rescaled}) {
        CAPTURE(parameters.to_text("kernel"));
        Image one = original;
        convolution().apply(one, parameters, reading("Star", star, 1));
        Image many = original;
        convolution().apply(many, parameters, reading("Star", star, 7));
        CHECK(starbench::test::identical(one, many));
        // Progress rises to 1.
        std::vector<double> fractions;
        ExecutionContext watched = reading("Star", star);
        watched.progress = [&](double f) { fractions.push_back(f); };
        Image again = original;
        convolution().apply(again, parameters, watched);
        REQUIRE_FALSE(fractions.empty());
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        CHECK(fractions.back() == 1.0);
        // A cancellation leaves the image as it was.
        std::atomic<bool> cancel{false};
        ExecutionContext cancelling = reading("Star", star);
        cancelling.cancel = &cancel;
        cancelling.progress = [&](double f) {
            if (f > 0.0) {
                cancel.store(true);
            }
        };
        Image cancelled = original;
        CHECK_THROWS_AS(convolution().apply(cancelled, parameters, cancelling),
                        starbench::ProcessCancelled);
        CHECK(starbench::test::identical(cancelled, original));
    }
}

TEST_CASE("convolution: the progress of the results Absolute and Rescaled does not go back",
          "[convolution]") {
    // More samples per channel than one block of the loops over a plane, so that each channel
    // reports more than once.
    const Image original = starbench::test::varied_image(320, 240, 3, 6);
    for (const char* result : {"absolute", "rescaled"}) {
        CAPTURE(result);
        ParameterSet parameters = matrix("-1 0 1\n-2 0 2\n-1 0 1");
        parameters.set("result", std::string(result));
        std::vector<double> fractions;
        ExecutionContext watched;
        watched.thread_limit = 1;
        watched.progress = [&](double f) { fractions.push_back(f); };
        Image image = original;
        convolution().apply(image, parameters, watched);
        REQUIRE_FALSE(fractions.empty());
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        CHECK(fractions.back() == 1.0);
    }
}

TEST_CASE("convolution: a reduced preview of a narrow small shape is not refused",
          "[convolution]") {
    const ParameterSet narrow = shape(0.5, 2.0, 0.1, 30.0);
    REQUIRE_FALSE(convolution().check(narrow));
    const ParameterSet reduced = starbench::reduced_parameters(narrow, 8.0);
    CHECK_FALSE(convolution().check(reduced));
    Image image = random_image(16, 12, 1, 8);
    convolution().apply(image, reduced);
}

TEST_CASE("convolution: a document keeps a step with a kernel image", "[convolution]") {
    const Image image = starbench::test::varied_image(29, 19, 3, 10);
    const Image star = random_image(7, 7, 1, 11);
    starbench::Document document(image);
    const ParameterSet parameters = kernel_image("Star");
    document.apply(convolution(), parameters, reading("Star", star));
    const auto& step = document.history().back();
    REQUIRE(step.process);
    // Nothing settled: the step keeps the name.
    CHECK(step.process->parameter_set(convolution()).text("kernel_image") == "Star");
    const Image result = *document.layer_at(0).pixels();
    Image expected = image;
    convolution().apply(expected, parameters, reading("Star", star));
    CHECK(same_samples(result, expected));
    document.undo();
    CHECK(same_samples(*document.layer_at(0).pixels(), image));
    document.redo();
    CHECK(same_samples(*document.layer_at(0).pixels(), result));
    // A kernel image is no adjustment layer; a matrix and a shape are.
    CHECK_THROWS_AS(document.add_adjustment_layer(convolution(), parameters, "PSF", 1),
                    ProcessError);
    document.add_adjustment_layer(convolution(), matrix("1 2 1\n2 4 2\n1 2 1"), "Matrix", 1);
    document.add_adjustment_layer(convolution(), shape(1.5, 1.5, 0.5, 20.0), "Shape", 2);
    CHECK(document.layer_count() == 3);
}
