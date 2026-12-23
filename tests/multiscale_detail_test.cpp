// SPDX-License-Identifier: GPL-3.0-or-later

// multiscale_detail. The declaration; neutral settings bit for bit; every scale removed gives the
// residual of the transform, and the details add up with the image; both transforms and all three
// colour modes against the reference written from the rule (multiscale_reference.h); continuity
// at amount 0; each scale changes the structure of its own size; NaN and infinities, images one
// pixel wide, one, two and four channels, the threads, cancellation and progress, an adjustment
// layer and a selection; Protect stars; a star of another colour than the sky with Colour, a
// brightness changed to exactly 0, the dark ring beside a saturated area. Then the regression
// tests on small made-up scenes with known truth, built here after the scenes of the study of the
// method (a star field with a nebula, a dark lane beside a star, empty sky with white and
// correlated noise, stars redder and bluer than the sky), with the measures of the study: the
// noise left on the sky (rho), the error everywhere and on the nebula, faint stars kept, no halo
// around bright stars, weak dark rings and little more sky noise when the small scales are
// boosted, a dark lane beside a star deepened as without the star, correlated noise held like
// white noise, the colour of stars kept by Colour. The hidden case "[multiscale_detail_values]"
// prints the measures.

#include "multiscale/median_wavelet.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/multiscale_detail.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::DetailColour;
using starbench::test::DetailScale;
using starbench::test::DetailSettings;
using starbench::test::Size;

namespace {

const Process& detail_process() {
    const Process* process = starbench::find_process("multiscale_detail");
    REQUIRE(process != nullptr);
    return *process;
}

/// The parameters of the settings (the scales given, the rest at 0).
ParameterSet parameters_of(const DetailSettings& settings) {
    ParameterSet set = detail_process().default_parameters();
    for (std::size_t i = 0; i < settings.scales.size(); ++i) {
        const DetailScale& scale = settings.scales[i];
        set.set(starbench::multiscale_detail_parameter(i, starbench::multiscale_detail_amount),
                scale.amount);
        set.set(starbench::multiscale_detail_parameter(i, starbench::multiscale_detail_threshold),
                scale.threshold);
        set.set(starbench::multiscale_detail_parameter(i, starbench::multiscale_detail_reduction),
                scale.reduction);
    }
    set.set("layers", std::string(settings.median_wavelet ? "median_wavelet" : "wavelet"));
    set.set("colour", std::string(settings.colour == DetailColour::each_channel ? "each_channel"
                                  : settings.colour == DetailColour::brightness ? "brightness"
                                                                                : "colour"));
    set.set("protect_stars", settings.protect_stars);
    set.set("blend", std::string(settings.hard_light ? "hard_light" : "add"));
    set.set("result", std::string(settings.details ? "details" : "image"));
    return set;
}

Image applied(const Image& input, const ParameterSet& parameters,
              const ExecutionContext& context = {}) {
    Image image = input;
    detail_process().apply(image, parameters, context);
    return image;
}

Image applied(const Image& input, const DetailSettings& settings) {
    return applied(input, parameters_of(settings));
}

/// A uniform number in (0, 1) from the generator's numbers, the same on every system.
double uniform(std::mt19937& generator) {
    return (static_cast<double>(generator()) + 0.5) / 4294967296.0;
}

/// Standard normal deviates, the same on every system (multiscale_reference.h).
std::vector<double> normal_field(std::size_t count, unsigned seed) {
    const std::vector<float> z =
        starbench::test::with_noise(std::vector<double>(count, 0.0), 1.0, seed);
    return std::vector<double>(z.begin(), z.end());
}

/// A sky with a nebula on its right part, stars of several widths and white noise, and with
/// holes NaN and infinities: the plane of the comparisons with the reference.
std::vector<float> test_plane(Size size, unsigned seed, double level, bool holes) {
    std::mt19937 random(seed);
    std::vector<starbench::test::Star> stars;
    const auto w = static_cast<double>(size.width);
    const auto h = static_cast<double>(size.height);
    for (int i = 0; i < 7; ++i) {
        stars.push_back({.x = uniform(random) * w,
                         .y = uniform(random) * h,
                         .peak = (i < 3 ? 0.4 : 0.04) * (0.5 + uniform(random)),
                         .width = 0.7 + 1.6 * uniform(random)});
    }
    std::vector<double> plane = starbench::test::star_field(size, level, stars);
    const std::vector<double> noise = normal_field(size.count(), seed + 1);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double dx = static_cast<double>(x) - 0.7 * w;
            const double dy = static_cast<double>(y) - 0.5 * h;
            const std::size_t i = y * size.width + x;
            plane[i] += 0.05 * std::exp(-(dx * dx + dy * dy) / (2.0 * 0.06 * w * w)) +
                        0.01 * std::sin(static_cast<double>(x) * 0.4) * std::exp(-dy * dy / 40.0) +
                        0.01 * noise[i];
        }
    }
    std::vector<float> result = starbench::test::as_floats(plane);
    if (holes) {
        for (std::size_t i = 5; i < result.size(); i += 97) {
            result[i] = std::numeric_limits<float>::quiet_NaN();
        }
        for (std::size_t i = 31; i < result.size(); i += 211) {
            result[i] = (i / 211) % 2 == 0 ? std::numeric_limits<float>::infinity()
                                           : -std::numeric_limits<float>::infinity();
        }
    }
    return result;
}

Image image_of(const std::vector<std::vector<float>>& planes, Size size) {
    Image image(size.width, size.height, planes.size());
    for (std::size_t c = 0; c < planes.size(); ++c) {
        std::copy(planes[c].begin(), planes[c].end(), image.plane(c).begin());
    }
    return image;
}

/// NaN, infinities and a negative NaN with a payload scattered over every channel (the largest
/// floats, which no sum of layers can hold, are left out).
void add_holes(Image& image) {
    constexpr std::array<std::uint32_t, 4> specials{0x7FC00000U, 0xFFC00001U, 0x7F800000U,
                                                    0xFF800000U};
    for (std::size_t i = 0; i < image.sample_count(); i += 23) {
        image.samples()[i] = std::bit_cast<float>(specials[(i / 23) % specials.size()]);
    }
}

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// The difference of a sample from the expected value, infinite where the sample is not finite
/// (std::max would pass over a NaN).
double finite_difference(double sample, double expected) {
    return std::isfinite(sample) ? std::abs(sample - expected)
                                 : std::numeric_limits<double>::infinity();
}

/// The largest difference of the samples from the expected ones where these are finite (where a
/// sample is not, infinite); at the others the sample must keep its bits.
double largest_difference(const Image& image, const std::vector<std::vector<double>>& expected,
                          const Image& input) {
    double largest = 0.0;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t i = 0; i < image.plane(c).size(); ++i) {
            const double e = expected[c][i];
            if (!std::isfinite(e) || !std::isfinite(input.plane(c)[i])) {
                if (!same_bits(image.plane(c)[i], input.plane(c)[i])) {
                    return std::numeric_limits<double>::infinity();
                }
                continue;
            }
            largest = std::max(largest, finite_difference(image.plane(c)[i], e));
        }
    }
    return largest;
}

/// Some settings of every kind on the scales up to 8 pixels.
DetailSettings mixed_settings(bool median_wavelet, DetailColour colour, bool protect) {
    DetailSettings settings;
    settings.median_wavelet = median_wavelet;
    settings.colour = colour;
    settings.protect_stars = protect;
    settings.scales = {{.amount = 0.8, .threshold = 3.0, .reduction = 0.7},
                       {.amount = -0.4, .threshold = 2.0, .reduction = 1.0},
                       {.amount = 1.5, .threshold = 1.0, .reduction = 0.0},
                       {.amount = 0.0, .threshold = 0.5, .reduction = 0.5}};
    return settings;
}

} // namespace

TEST_CASE("multiscale detail: declaration", "[multiscale_detail]") {
    const starbench::ProcessDeclaration& declaration = detail_process().declaration();
    CHECK(declaration.identifier == starbench::multiscale_detail_identifier);
    CHECK(declaration.label == "Multiscale Detail");
    CHECK(declaration.keeps_size);
    CHECK(declaration.keeps_linearity);
    CHECK(declaration.keeps_flux_scale);
    CHECK_FALSE(declaration.assumes_unit_range);
    CHECK_FALSE(declaration.pointwise);
    CHECK(declaration.reduced_preview == starbench::ReducedPreview::full);
    REQUIRE(declaration.gpu);
    CHECK(declaration.gpu->tolerance == 0.0);
    CHECK(declaration.parameters.size() == 5 + 3 * starbench::multiscale_detail_scale_count);
    const ParameterSet defaults = detail_process().default_parameters();
    CHECK(defaults.choice("layers") == "median_wavelet");
    CHECK(defaults.choice("colour") == "each_channel");
    CHECK(defaults.choice("result") == "image");
    CHECK_FALSE(defaults.boolean("protect_stars"));
    CHECK(defaults.choice("blend") == "add");
    CHECK(starbench::multiscale_detail_scales_used(defaults) == 0);
    for (std::size_t i = 0; i < starbench::multiscale_detail_scale_count; ++i) {
        CAPTURE(i);
        CHECK_FALSE(starbench::multiscale_detail_scale_changed(defaults, i));
        const std::string amount =
            starbench::multiscale_detail_parameter(i, starbench::multiscale_detail_amount);
        CHECK(amount == "scale_" + std::to_string(std::size_t{1} << i) + "_amount");
        const starbench::ParameterDeclaration* parameter = declaration.find_parameter(amount);
        REQUIRE(parameter != nullptr);
        CHECK(parameter->label == std::to_string(std::size_t{1} << i) + " px");
        CHECK(parameter->group == "Amount");
        ParameterSet changed = defaults;
        changed.set(amount, 0.5);
        CHECK(starbench::multiscale_detail_scale_changed(changed, i));
        CHECK(starbench::multiscale_detail_scales_used(changed) == i + 1);
        // A threshold alone changes nothing and computes nothing.
        ParameterSet threshold = defaults;
        threshold.set(
            starbench::multiscale_detail_parameter(i, starbench::multiscale_detail_threshold), 3.0);
        CHECK(starbench::multiscale_detail_scales_used(threshold) == 0);
    }
    CHECK(starbench::multiscale_detail_scale(7) == 128);
}

TEST_CASE("multiscale detail: a flat isolated layer is grey and preserves missing samples",
          "[multiscale_detail]") {
    const auto& preview = starbench::multiscale_detail_preview();
    CHECK(starbench::find_process(preview.declaration().identifier) == nullptr);
    auto parameters = preview.default_parameters();
    parameters.set("scale_1_amount", 1.0);
    parameters.set("result", std::string("details"));
    Image flat(32, 24, 3);
    flat.at(5, 6, 1) = std::numeric_limits<float>::quiet_NaN();
    flat.at(8, 9, 2) = std::numeric_limits<float>::infinity();
    Image result = flat;
    preview.apply(result, parameters);
    for (std::size_t i = 0; i < flat.sample_count(); ++i) {
        const float input = flat.samples()[i];
        REQUIRE(same_bits(result.samples()[i], std::isfinite(input) ? 0.5F : input));
    }
}

TEST_CASE("multiscale detail: neutral settings give the image bit for bit", "[multiscale_detail]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        CAPTURE(channels);
        Image input = starbench::test::varied_image(37, 23, channels, 3);
        starbench::test::add_special_values(input, 4);
        for (const char* colour : {"each_channel", "brightness", "colour"}) {
            for (const char* layers : {"median_wavelet", "wavelet"}) {
                CAPTURE(colour, layers);
                ParameterSet set = detail_process().default_parameters();
                set.set("colour", std::string(colour));
                set.set("layers", std::string(layers));
                set.set("protect_stars", true);
                // Thresholds alone change nothing either.
                for (std::size_t i = 0; i < starbench::multiscale_detail_scale_count; ++i) {
                    set.set(starbench::multiscale_detail_parameter(
                                i, starbench::multiscale_detail_threshold),
                            3.0);
                }
                CHECK(starbench::test::identical(applied(input, set), input));
                // The details are 0, and NaN and infinities keep their values.
                set.set("result", std::string("details"));
                const Image details = applied(input, set);
                for (std::size_t c = 0; c < channels; ++c) {
                    for (std::size_t i = 0; i < details.plane(c).size(); ++i) {
                        const float v = input.plane(c)[i];
                        CHECK(same_bits(details.plane(c)[i], std::isfinite(v) ? 0.0F : v));
                    }
                }
            }
        }
    }
}

TEST_CASE("multiscale detail: every scale removed leaves the residual, and the details add up",
          "[multiscale_detail]") {
    const Size size{.width = 61, .height = 43};
    const std::vector<float> plane = test_plane(size, 11, 0.2, true);
    const Image input = image_of({plane}, size);
    const std::vector<std::uint8_t> usable = [&] {
        std::vector<std::uint8_t> marks(plane.size());
        for (std::size_t i = 0; i < plane.size(); ++i) {
            marks[i] = std::isfinite(plane[i]) ? 1 : 0;
        }
        return marks;
    }();
    const starbench::detail::PlaneSize plane_size{.width = size.width, .height = size.height};
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        DetailSettings settings;
        settings.median_wavelet = median_wavelet;
        settings.scales.assign(8, DetailScale{.amount = -1.0, .threshold = 3.0, .reduction = 1.0});
        const Image removed = applied(input, settings);
        settings.details = true;
        const Image details = applied(input, settings);
        std::vector<double> residual(plane.size());
        if (median_wavelet) {
            const auto layers = starbench::detail::median_decompose(
                plane, plane_size, starbench::detail::MedianDecomposition::median_wavelet, 8,
                usable, {}, starbench::detail::MedianDiscs::one);
            residual = layers.residual;
        } else {
            const auto layers = starbench::detail::starlet_decompose(plane, plane_size, 8, usable);
            residual.assign(layers.residual.begin(), layers.residual.end());
        }
        double largest = 0.0;
        double added = 0.0;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            if (!std::isfinite(plane[i])) {
                CHECK(same_bits(removed.plane(0)[i], plane[i]));
                CHECK(same_bits(details.plane(0)[i], plane[i]));
                continue;
            }
            largest = std::max(largest, finite_difference(removed.plane(0)[i], residual[i]));
            // The image plus its details is the result.
            added = std::max(added, finite_difference(static_cast<double>(plane[i]) +
                                                          static_cast<double>(details.plane(0)[i]),
                                                      removed.plane(0)[i]));
        }
        // Samples up to about 0.6; eight layers summed in float.
        CHECK(largest <= 2e-6);
        CHECK(added <= 2e-7);
    }
}

TEST_CASE("multiscale detail: both transforms and every colour mode match the reference",
          "[multiscale_detail]") {
    const Size size{.width = 64, .height = 50};
    const std::vector<std::vector<float>> planes{test_plane(size, 21, 0.25, true),
                                                 test_plane(size, 22, 0.2, false),
                                                 test_plane(size, 23, 0.15, false)};
    const Image input = image_of(planes, size);
    for (const bool median_wavelet : {true, false}) {
        for (const DetailColour colour :
             {DetailColour::each_channel, DetailColour::brightness, DetailColour::colour}) {
            for (const bool protect : {false, true}) {
                CAPTURE(median_wavelet, static_cast<int>(colour), protect);
                DetailSettings settings = mixed_settings(median_wavelet, colour, protect);
                const auto expected =
                    starbench::test::reference_multiscale_detail(planes, size, settings);
                // The engine stores its planes as floats; samples up to about 0.7.
                CHECK(largest_difference(applied(input, settings), expected, input) <= 2e-5);
                // The details: the result minus the image, 0 where a pixel takes no part.
                std::vector<std::vector<double>> details = expected;
                for (std::size_t c = 0; c < planes.size(); ++c) {
                    for (std::size_t i = 0; i < size.count(); ++i) {
                        if (std::isfinite(planes[c][i])) {
                            details[c][i] -= static_cast<double>(planes[c][i]);
                        }
                    }
                }
                settings.details = true;
                CHECK(largest_difference(applied(input, settings), details, input) <= 2e-5);
            }
        }
    }
    // Brightness near black, where its guard blends the two changes: a sky at about one to
    // four widths of the noise of I1, apart from the nebula and the stars.
    const std::vector<std::vector<float>> dark{test_plane(size, 24, 0.022, true),
                                               test_plane(size, 25, 0.015, false),
                                               test_plane(size, 26, 0.009, false)};
    const Image dark_input = image_of(dark, size);
    std::vector<double> brightness(size.count());
    for (std::size_t i = 0; i < size.count(); ++i) {
        brightness[i] = (static_cast<double>(dark[0][i]) + dark[1][i] + dark[2][i]) / 3.0;
    }
    const double sigma = starbench::test::reference_neighbour_noise(brightness, size, 0).sigma;
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        const DetailSettings settings =
            mixed_settings(median_wavelet, DetailColour::brightness, false);
        const auto expected = starbench::test::reference_multiscale_detail(dark, size, settings);
        CHECK(largest_difference(applied(dark_input, settings), expected, dark_input) <= 2e-5);
        std::size_t blended = 0;
        for (std::size_t i = 0; i < size.count(); ++i) {
            const double changed = (expected[0][i] + expected[1][i] + expected[2][i]) / 3.0;
            if (std::isfinite(brightness[i]) && std::isfinite(changed) &&
                starbench::test::reference_guard_branch(brightness[i], changed, sigma) ==
                    starbench::test::GuardBranch::blend) {
                ++blended;
            }
        }
        CAPTURE(sigma, blended);
        CHECK(blended >= 300);
    }
}

TEST_CASE("multiscale detail: the noise-level factor and an image of one channel match the "
          "reference",
          "[multiscale_detail]") {
    // Large enough for the fit of the noise level (two bins of 2000 samples and more): linear
    // data whose noise grows with the light.
    const Size size{.width = 256, .height = 200};
    std::vector<double> truth(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double dx = static_cast<double>(x) - 170.0;
            const double dy = static_cast<double>(y) - 100.0;
            truth[y * size.width + x] = 0.02 + 0.08 * std::exp(-(dx * dx + dy * dy) / 3000.0);
        }
    }
    const std::vector<double> z = normal_field(size.count(), 5);
    std::vector<float> plane(size.count());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = static_cast<float>(truth[i] + std::sqrt(1e-6 + 1.5e-4 * truth[i]) * z[i]);
    }
    const std::vector<double> factor = starbench::test::reference_noise_level(
        std::vector<double>(plane.begin(), plane.end()), size);
    CHECK(*std::max_element(factor.begin(), factor.end()) > 1.5);
    const Image input = image_of({plane}, size);
    for (const bool median_wavelet : {false, true}) {
        CAPTURE(median_wavelet);
        DetailSettings settings;
        settings.median_wavelet = median_wavelet;
        settings.scales = {{.amount = 1.0, .threshold = 3.0, .reduction = 1.0},
                           {.amount = 0.0, .threshold = 2.0, .reduction = 0.7}};
        const auto expected = starbench::test::reference_multiscale_detail({plane}, size, settings);
        CHECK(largest_difference(applied(input, settings), expected, input) <= 2e-6);
    }
}

TEST_CASE("multiscale detail: continuous at amount 0", "[multiscale_detail]") {
    const Size size{.width = 64, .height = 48};
    const Image input = image_of({test_plane(size, 31, 0.2, false)}, size);
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        DetailSettings settings;
        settings.median_wavelet = median_wavelet;
        settings.scales = {{.amount = 0.0, .threshold = 2.0, .reduction = 0.8},
                           {.amount = 0.0, .threshold = 2.0, .reduction = 0.5}};
        const Image at_zero = applied(input, settings);
        for (const double amount : {1e-4, -1e-4}) {
            CAPTURE(amount);
            for (DetailScale& scale : settings.scales) {
                scale.amount = amount;
            }
            const Image near = applied(input, settings);
            double largest = 0.0;
            for (std::size_t i = 0; i < near.plane(0).size(); ++i) {
                largest =
                    std::max(largest, finite_difference(near.plane(0)[i], at_zero.plane(0)[i]));
            }
            // The details of two scales are below 0.5: the change is at most about 2e-4 times
            // that, besides the rounding.
            CHECK(largest <= 1e-4);
        }
    }
}

TEST_CASE("multiscale detail: each scale changes the structure of its own size",
          "[multiscale_detail]") {
    // White noise holds structure of every size. The change of boosting one scale, taken apart
    // again by the starlet transform, lies in that scale and its neighbours.
    const Size size{.width = 160, .height = 160};
    const std::vector<double> z = normal_field(size.count(), 41);
    std::vector<float> plane(size.count());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = static_cast<float>(0.5 + 0.01 * z[i]);
    }
    const Image input = image_of({plane}, size);
    const starbench::detail::PlaneSize plane_size{.width = size.width, .height = size.height};
    for (const bool median_wavelet : {true, false}) {
        for (std::size_t j = 0; j < 6; ++j) {
            CAPTURE(median_wavelet, j);
            DetailSettings settings;
            settings.median_wavelet = median_wavelet;
            settings.details = true;
            settings.scales.assign(j + 1, DetailScale{});
            settings.scales[j].amount = 1.0;
            const Image change = applied(input, settings);
            // At threshold 0 the change is the layer itself: on white noise of 0.01 its noise is
            // 0.01 e_j, which the median-wavelet layers share; the larger layers hold fewer
            // independent samples of this plane. Reached: 0.99 to 1.07, 0.90 and 0.93 at 32 px.
            double squares = 0.0;
            for (const float v : change.plane(0)) {
                squares += static_cast<double>(v) * static_cast<double>(v);
            }
            const double width = std::sqrt(squares / static_cast<double>(size.count())) /
                                 (0.01 * starbench::detail::starlet_noise_factor(j));
            CAPTURE(width);
            CHECK(std::abs(width - 1.0) < (j < 4 ? 0.1 : 0.15));
            const auto layers = starbench::detail::starlet_decompose(
                std::span<const float>(change.plane(0).data(), change.plane(0).size()), plane_size,
                8, {});
            std::vector<double> energy;
            double total = 0.0;
            for (const auto& layer : layers.details) {
                double sum = 0.0;
                for (const float v : layer) {
                    sum += static_cast<double>(v) * static_cast<double>(v);
                }
                energy.push_back(sum);
                total += sum;
            }
            double near = 0.0;
            for (std::size_t k = j == 0 ? 0 : j - 1; k <= std::min<std::size_t>(j + 1, 7); ++k) {
                near += energy[k];
            }
            CAPTURE(energy);
            CHECK(total > 0.0);
            CHECK(near >= 0.85 * total);
            CHECK(energy[j] >= 0.4 * total);
        }
    }
}

TEST_CASE("multiscale detail: a boost digs a dark ring beside a saturated area",
          "[multiscale_detail]") {
    // A flat square of 5 x 5 at 1 on a black plane without noise, the layer of 1 pixel boosted by
    // 1 at threshold 0. The median of a disc at the middle of the square's edge is still the
    // square's value (13 of the 21 samples of the disc of radius 2 lie inside), so the medians
    // keep the square in the smoothing, but for its corners: the median-wavelet layer digs
    // nearly the ring of the starlet. The first pixel beside the middle of an edge loses 9/32 of
    // the square's height with median-wavelet layers, 5/16 with the starlet (the B3 weights 4/16
    // and 1/16 that reach into the square), while the noise of the plane is 0.
    const Size size{.width = 33, .height = 33};
    std::vector<float> plane(size.count(), 0.0F);
    for (std::size_t y = 14; y <= 18; ++y) {
        for (std::size_t x = 14; x <= 18; ++x) {
            plane[y * size.width + x] = 1.0F;
        }
    }
    const Image input = image_of({plane}, size);
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        DetailSettings settings;
        settings.median_wavelet = median_wavelet;
        settings.details = true;
        settings.scales = {{.amount = 1.0}};
        const Image change = applied(input, settings);
        const float beside = change.plane(0)[16 * size.width + 19];
        CAPTURE(beside);
        CHECK(std::abs(static_cast<double>(beside) + (median_wavelet ? 9.0 / 32.0 : 5.0 / 16.0)) <
              1e-6);
    }
}

TEST_CASE("multiscale detail: NaN, infinities, narrow images and channel counts",
          "[multiscale_detail]") {
    DetailSettings settings = mixed_settings(true, DetailColour::each_channel, false);
    settings.scales.resize(8, DetailScale{.amount = 0.5, .threshold = 2.0, .reduction = 0.5});
    for (const auto& [width, height] :
         {std::pair<std::size_t, std::size_t>{1, 1}, {1, 90}, {90, 1}, {2, 3}, {40, 30}}) {
        for (const std::size_t channels :
             {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
            for (const DetailColour colour :
                 {DetailColour::each_channel, DetailColour::brightness, DetailColour::colour}) {
                for (const bool median_wavelet : {true, false}) {
                    CAPTURE(width, height, channels, static_cast<int>(colour), median_wavelet);
                    Image input = starbench::test::varied_image(width, height, channels, 7);
                    add_holes(input);
                    settings.colour = colour;
                    settings.median_wavelet = median_wavelet;
                    settings.protect_stars = channels == 2;
                    for (const bool details : {false, true}) {
                        CAPTURE(details);
                        settings.details = details;
                        const Image result = applied(input, settings);
                        for (std::size_t c = 0; c < channels; ++c) {
                            for (std::size_t i = 0; i < result.plane(c).size(); ++i) {
                                const float v = input.plane(c)[i];
                                if (std::isfinite(v)) {
                                    CHECK(std::isfinite(result.plane(c)[i]));
                                } else {
                                    CHECK(same_bits(result.plane(c)[i], v));
                                }
                            }
                        }
                        // Something changes, but with Colour an image of one channel.
                        if (width * height > 100 && !details &&
                            (channels != 1 || colour != DetailColour::colour)) {
                            CHECK_FALSE(starbench::test::identical(result, input));
                        }
                        if (channels != 2 && channels != 4) {
                            continue;
                        }
                        // Two and four channels are treated channel by channel, whatever Colour
                        // says: each as the same plane alone.
                        DetailSettings alone = settings;
                        alone.colour = DetailColour::each_channel;
                        for (std::size_t c = 0; c < channels; ++c) {
                            CAPTURE(c);
                            const std::vector<float> plane(input.plane(c).begin(),
                                                           input.plane(c).end());
                            const Image single = applied(
                                image_of({plane}, Size{.width = width, .height = height}), alone);
                            CHECK(std::equal(single.plane(0).begin(), single.plane(0).end(),
                                             result.plane(c).begin(), result.plane(c).end(),
                                             same_bits));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("multiscale detail: one channel with Colour stays as it is and says so",
          "[multiscale_detail]") {
    const Image input = starbench::test::varied_image(30, 20, 1, 9);
    DetailSettings settings = mixed_settings(true, DetailColour::colour, false);
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view message) { cautions.emplace_back(message); };
    CHECK(starbench::test::identical(applied(input, parameters_of(settings), context), input));
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions.front(), ContainsSubstring("one channel"));
    // Each channel and Brightness change it, without a caution.
    cautions.clear();
    settings.colour = DetailColour::brightness;
    CHECK_FALSE(
        starbench::test::identical(applied(input, parameters_of(settings), context), input));
    CHECK(cautions.empty());
}

TEST_CASE("multiscale detail: Colour and Protect stars keep a star below its surroundings",
          "[multiscale_detail]") {
    // A blue pixel on black: its colour planes stand below their surroundings, I2 = -1/2 and
    // I3 = -1/4. The model of the compact sources takes it, so that the boost of the rest leaves
    // it nearly as it is, as Each channel does; a red one stands above in I2 and below in I3.
    // Without the sources below their surroundings the boost doubled its colour, (-1/3, -1/3,
    // 5/3). What is left (0.4 % of the pixel) is the floor of the estimate of the model, the
    // smallest sample of the plane smoothed at 1 and 2 pixels, which the smoothing of the pixel
    // raises above 0 everywhere on a plane this small.
    const Size size{.width = 9, .height = 9};
    for (const std::size_t channel : {std::size_t{2}, std::size_t{0}}) {
        std::vector<std::vector<float>> planes(3, std::vector<float>(size.count(), 0.0F));
        planes[channel][40] = 1.0F;
        const Image input = image_of(planes, size);
        for (const bool median_wavelet : {true, false}) {
            for (const DetailColour colour : {DetailColour::colour, DetailColour::each_channel}) {
                CAPTURE(channel, median_wavelet, static_cast<int>(colour));
                DetailSettings settings;
                settings.median_wavelet = median_wavelet;
                settings.colour = colour;
                settings.protect_stars = true;
                settings.scales = {{.amount = 1.0}};
                const Image result = applied(input, settings);
                double largest = 0.0;
                for (std::size_t c = 0; c < 3; ++c) {
                    for (std::size_t i = 0; i < size.count(); ++i) {
                        largest =
                            std::max(largest, std::abs(static_cast<double>(result.plane(c)[i]) -
                                                       static_cast<double>(input.plane(c)[i])));
                    }
                }
                CAPTURE(result.plane(0)[40], result.plane(1)[40], result.plane(2)[40]);
                CHECK(largest <= 0.01);
            }
        }
    }
}

TEST_CASE("multiscale detail: Brightness changed to exactly 0 adds the change",
          "[multiscale_detail]") {
    // The brightness of the first pixel is 5/24; the smoothing of the plane, (5/24 + 5/8) / 2,
    // gives the layer of 1 pixel -5/24, and a boost by 1 at threshold 0 adds it once more: the
    // brightness changes to exactly 0. There the change is added to all three channels,
    // (1/2 - 5/24, 1/8 - 5/24, -5/24), as where it falls below 0; the ratio to the brightness of
    // what the rounding of the brightness to a float left made the pixel almost black.
    const Size size{.width = 2, .height = 1};
    const Image input = image_of({{0.5F, 0.625F}, {0.125F, 0.625F}, {0.0F, 0.625F}}, size);
    DetailSettings settings;
    settings.median_wavelet = false;
    settings.colour = DetailColour::brightness;
    settings.scales = {{.amount = 1.0}};
    const Image result = applied(input, settings);
    CAPTURE(result.plane(0)[0], result.plane(1)[0], result.plane(2)[0]);
    CHECK(std::abs(static_cast<double>(result.plane(0)[0]) - 7.0 / 24.0) < 1e-6);
    CHECK(std::abs(static_cast<double>(result.plane(1)[0]) + 1.0 / 12.0) < 1e-6);
    CHECK(std::abs(static_cast<double>(result.plane(2)[0]) + 5.0 / 24.0) < 1e-6);
}

TEST_CASE("multiscale detail: Brightness that the float plane loses to the change adds it",
          "[multiscale_detail]") {
    // The brightness of the first pixel is 1/4 + 2^-25 / 3, which rounds to 1/4 on the plane
    // the process decomposes; the second pixel's is 3/4. As above the change of the first is
    // (1/4 - 3/4) / 2 = -1/4: the plane's brightness changes to exactly 0, and the change is
    // added to all three channels. The brightness of the channels in double precision stays
    // above 0 (2^-25 / 3), so a guard that read it alone would take the ratio and make the pixel
    // almost black (red about 2e-8 instead of 1/4).
    const Size size{.width = 2, .height = 1};
    const float faint = std::ldexp(1.0F, -25);
    const std::vector<std::vector<float>> planes{{0.5F, 0.75F}, {0.25F, 0.75F}, {faint, 0.75F}};
    const Image input = image_of(planes, size);
    DetailSettings settings;
    settings.median_wavelet = false;
    settings.colour = DetailColour::brightness;
    settings.scales = {{.amount = 1.0}};
    const Image result = applied(input, settings);
    CAPTURE(result.plane(0)[0], result.plane(1)[0], result.plane(2)[0]);
    CHECK(std::abs(static_cast<double>(result.plane(0)[0]) - 0.25) < 1e-6);
    CHECK(std::abs(static_cast<double>(result.plane(1)[0])) < 1e-6);
    CHECK(std::abs(static_cast<double>(result.plane(2)[0]) + 0.25) < 1e-6);
    // The reference tells the plane's condition from the ordinary guard of the sharpenings.
    const std::vector<std::vector<double>> expected =
        starbench::test::reference_multiscale_detail(planes, size, settings);
    CHECK(largest_difference(result, expected, input) < 1e-6);
    const double i1 = (0.5 + 0.25 + static_cast<double>(faint)) / 3.0;
    CHECK(starbench::test::reference_guard_branch(i1, i1 - 0.25, 0.0) ==
          starbench::test::GuardBranch::ratio);
    CHECK(starbench::test::reference_guard_branch(i1, i1 - 0.25, 0.0, false) ==
          starbench::test::GuardBranch::addition);
}

TEST_CASE("multiscale detail: Brightness beside a border of black matches the reference",
          "[multiscale_detail][brightness_guard]") {
    // The sky noise of the brightness leaves the black out (neighbour_noise.h): of the small
    // image that leaves the checkerboard, whose noise puts its brightness (0.125 and 0.375)
    // below the guard's lower limit, so that the change is added. A measurement that took the
    // black would find no noise and scale the channels by the ratio instead: red at (10, 2),
    // 0.75 with its brightness raised by 1/8, becomes 7/8 by the addition and 1 by the ratio.
    // The large image is measured on the whole plane, as the brightness of an image flat almost
    // everywhere is.
    DetailSettings settings;
    settings.colour = DetailColour::brightness;
    settings.scales = {{.amount = 1.0}};
    for (const bool large : {false, true}) {
        const Size size =
            large ? starbench::test::large_border_size : starbench::test::small_border_size;
        const std::vector<std::vector<float>> planes =
            large ? starbench::test::large_border_image() : starbench::test::small_border_image();
        const Image input = image_of(planes, size);
        for (const bool median_wavelet : {false, true}) {
            CAPTURE(large, median_wavelet);
            settings.median_wavelet = median_wavelet;
            const Image result = applied(input, settings);
            const auto expected =
                starbench::test::reference_multiscale_detail(planes, size, settings);
            CHECK(largest_difference(result, expected, input) <= 2e-5);
            if (!large && !median_wavelet) {
                const std::size_t i = 2 * size.width + 10;
                CHECK(std::abs(static_cast<double>(result.plane(0)[i]) - 0.875) < 1e-6);
                CHECK(std::abs(expected[0][i] - 0.875) < 1e-6);
            }
        }
    }
}

TEST_CASE("multiscale detail: Hard light protects a star on a dark lane and a bright band",
          "[multiscale_detail]") {
    // The Coarse preset. Compare with the same sky without the star, so that a change
    // of the sky underneath the star does not count towards its flux.
    const Size size{.width = 257, .height = 129};
    DetailSettings settings;
    settings.hard_light = true;
    settings.protect_stars = true;
    settings.scales.resize(7);
    settings.scales[5] = settings.scales[6] = DetailScale{.amount = 3.0, .threshold = 3.0};
    const auto noise = normal_field(size.count(), 42);
    const std::array<double, 3> colour{1.0, 0.8, 0.6};
    for (const auto& [sky, band] :
         {std::pair{0.4, 0.05}, std::pair{0.8, 0.05}, std::pair{0.2, 0.45}, std::pair{0.2, 0.65}}) {
        const auto radius_squared = [&](std::size_t i) {
            const double x = static_cast<double>(i % size.width) - 128.0;
            const double y = static_cast<double>(i / size.width) - 64.0;
            return x * x + y * y;
        };
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            Image background(size.width, size.height, channels);
            Image input(size.width, size.height, channels);
            for (std::size_t i = 0; i < size.count(); ++i) {
                const double x = static_cast<double>(i % size.width) - 128.0;
                const double level = (std::abs(x) < 20.0 ? band : sky) + 0.0005 * noise[i];
                const double star = 0.3 * std::exp(-radius_squared(i) / (2.0 * 1.6 * 1.6));
                for (std::size_t c = 0; c < channels; ++c) {
                    background.plane(c)[i] = static_cast<float>(colour[c] * level);
                    input.plane(c)[i] = static_cast<float>(colour[c] * (level + star));
                }
            }
            for (const auto mode : {DetailColour::each_channel, DetailColour::brightness}) {
                if (channels == 1 && mode == DetailColour::brightness) {
                    continue;
                }
                settings.colour = mode;
                const Image result = applied(input, settings);
                const Image without = applied(background, settings);
                const double centre = without.plane(0)[size.count() / 2];
                CAPTURE(sky, band, channels, static_cast<int>(mode), centre);
                CHECK(std::abs(centre - band) > 0.01);
                const auto [low, high] = std::ranges::minmax(result.samples());
                CHECK(low >= 0.0F);
                CHECK(high <= 1.0F);
                if (band == 0.65) {
                    // There is no room for all the light. The largest channel reaches
                    // white and the others keep their proportions.
                    REQUIRE(centre + 0.3 > 1.0);
                    for (std::size_t c = 0; c < channels; ++c) {
                        CHECK(std::abs(result.plane(c)[size.count() / 2] - colour[c]) < 1e-6);
                    }
                    continue;
                }
                for (std::size_t c = 0; c < channels; ++c) {
                    double before = 0.0;
                    double after = 0.0;
                    for (std::size_t i = 0; i < size.count(); ++i) {
                        if (radius_squared(i) < 64.0) {
                            before += input.plane(c)[i] - background.plane(c)[i];
                            after += result.plane(c)[i] - without.plane(c)[i];
                        }
                    }
                    CAPTURE(c, before, after);
                    CHECK(std::abs(after / before - 1.0) < 0.02);
                }
            }
        }
    }
}

TEST_CASE("multiscale detail: Hard light matches the reference", "[multiscale_detail]") {
    const Size size{.width = 64, .height = 50};
    // A brighter and a darker nebula, and the guard's range near black; with samples below 0.
    for (const double level : {0.45, 0.02}) {
        // Not seed 82: there a median-wavelet layer of the noise reduction sits on one of the
        // method's hard decisions, and a rounding of the input by 3e-8 moves the reference itself
        // by 2.6e-4 at that sample, with Blend Add as well.
        const std::vector<std::vector<float>> planes{test_plane(size, 21, level, true),
                                                     test_plane(size, 22, 0.7 * level, false),
                                                     test_plane(size, 23, 0.4 * level, false)};
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            const std::vector<std::vector<float>> taken(
                planes.begin(), planes.begin() + static_cast<std::ptrdiff_t>(channels));
            const Image input = image_of(taken, size);
            for (const DetailColour colour :
                 {DetailColour::each_channel, DetailColour::brightness, DetailColour::colour}) {
                for (const bool protect : {false, true}) {
                    for (const bool details : {false, true}) {
                        CAPTURE(level, channels, static_cast<int>(colour), protect, details);
                        DetailSettings settings = mixed_settings(!protect, colour, protect);
                        settings.scales[0].amount = 4.0;
                        settings.hard_light = true;
                        settings.details = details;
                        const auto expected =
                            starbench::test::reference_multiscale_detail(taken, size, settings);
                        CHECK(largest_difference(applied(input, settings), expected, input) <=
                              2e-5);
                    }
                }
            }
            // Colour does without Hard light.
            DetailSettings settings = mixed_settings(true, DetailColour::colour, false);
            const Image plain = applied(input, settings);
            settings.hard_light = true;
            CHECK(starbench::test::identical(applied(input, settings), plain));
        }
    }
}

TEST_CASE("multiscale detail: with Each channel Hard light leaves the noise reduction to each",
          "[multiscale_detail]") {
    // Independent noise in every channel: a reduction with a tiny boost beside it takes the
    // colour noise as it does without the boost, which a change of the brightness could not.
    const Size size{.width = 64, .height = 50};
    const Image input =
        image_of({test_plane(size, 84, 0.3, false), test_plane(size, 85, 0.3, false),
                  test_plane(size, 86, 0.3, false)},
                 size);
    DetailSettings settings;
    settings.hard_light = true;
    settings.scales = {{.amount = 0.0, .threshold = 3.0, .reduction = 1.0}, {}, {}, {}};
    const Image reduced = applied(input, settings);
    settings.scales[3].amount = 1e-6;
    const Image both = applied(input, settings);
    double difference = 0.0;
    double removed = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < size.count(); ++i) {
            const double value = both.plane(c)[i];
            difference =
                std::max(difference, std::abs(value - static_cast<double>(reduced.plane(c)[i])));
            removed = std::max(removed, std::abs(value - static_cast<double>(input.plane(c)[i])));
        }
    }
    CHECK(difference <= 1e-5);
    CHECK(removed >= 1e-2);
}

TEST_CASE("multiscale detail: Hard light keeps a noisy dark sky within 0 to 1",
          "[multiscale_detail]") {
    // Coloured noise at the lower limits of the brightness guard, cut to 0 to 1.
    const Size size{.width = 64, .height = 50};
    std::vector<std::vector<float>> planes{test_plane(size, 87, 0.06, false),
                                           test_plane(size, 88, 0.02, false),
                                           test_plane(size, 89, 0.01, false)};
    for (auto& plane : planes) {
        for (float& v : plane) {
            v = std::clamp(v, 0.0F, 1.0F);
        }
    }
    const Image input = image_of(planes, size);
    DetailSettings settings;
    settings.median_wavelet = false;
    settings.hard_light = true;
    settings.scales.assign(3, DetailScale{.amount = 5.0});
    for (const DetailColour colour : {DetailColour::each_channel, DetailColour::brightness}) {
        settings.colour = colour;
        const Image result = applied(input, settings);
        const auto [lowest, highest] =
            std::minmax_element(result.samples().begin(), result.samples().end());
        CHECK(*lowest >= 0.0F);
        CHECK(*highest <= 1.0F);
        CHECK_FALSE(starbench::test::identical(result, input));
    }
}

TEST_CASE("multiscale detail: Hard light stays within 0 to 1 and keeps the hue",
          "[multiscale_detail]") {
    // A coloured star on a smooth coloured nebula, without noise, so that the ratio acts
    // everywhere. The wavelet layers dig a ring beside the star.
    const Size size{.width = 60, .height = 48};
    std::vector<std::vector<float>> planes(3, std::vector<float>(size.count()));
    const std::array<double, 3> nebula{0.5, 0.2, 0.3};
    const std::array<double, 3> star{0.45, 0.3, 0.05};
    for (std::size_t i = 0; i < size.count(); ++i) {
        const double x = static_cast<double>(i % size.width);
        const double y = static_cast<double>(i / size.width);
        const double wave = 0.7 + 0.3 * std::sin(x * 0.12) * std::cos(y * 0.1);
        const double r2 = (x - 30.0) * (x - 30.0) + (y - 24.0) * (y - 24.0);
        for (std::size_t c = 0; c < 3; ++c) {
            planes[c][i] = static_cast<float>(nebula[c] * wave + star[c] * std::exp(-r2 / 4.0));
        }
    }
    const Image input = image_of(planes, size);
    DetailSettings settings;
    settings.median_wavelet = false;
    settings.scales.assign(4, DetailScale{.amount = 5.0});
    double add_highest = 0.0;
    double add_lowest = 0.0;
    for (const bool hard_light : {false, true}) {
        settings.hard_light = hard_light;
        settings.colour = DetailColour::brightness;
        const Image result = applied(input, settings);
        double highest = 0.0;
        double lowest = 1.0;
        double hue = 0.0;
        double changed = 0.0;
        for (std::size_t i = 0; i < size.count(); ++i) {
            for (std::size_t c = 0; c < 3; ++c) {
                const double v = result.plane(c)[i];
                highest = std::max(highest, v);
                lowest = std::min(lowest, v);
                changed = std::max(changed, std::abs(v - static_cast<double>(planes[c][i])));
                // The channels keep their ratios.
                hue = std::max(hue, std::abs(v * static_cast<double>(planes[0][i]) -
                                             static_cast<double>(result.plane(0)[i]) *
                                                 static_cast<double>(planes[c][i])));
            }
        }
        CAPTURE(hard_light, highest, lowest, hue, changed);
        CHECK(changed > 0.05);
        if (hard_light) {
            CHECK(highest <= 1.0 + 1e-6);
            CHECK(lowest >= -1e-6);
            CHECK(hue <= 1e-6);
        } else {
            add_highest = highest;
            add_lowest = lowest;
        }
    }
    // The same amounts added leave the range at both ends.
    CHECK(add_highest > 1.0);
    CHECK(add_lowest < 0.0);
}

TEST_CASE("multiscale detail: Hard light changes strengthening alone and ends linear data",
          "[multiscale_detail]") {
    const Size size{.width = 48, .height = 40};
    const Image input = image_of({test_plane(size, 91, 0.3, true)}, size);
    // Weakening and noise reduction are what they are with Add, bit for bit.
    DetailSettings settings;
    settings.scales = {{.amount = 0.0, .threshold = 3.0, .reduction = 1.0},
                       {.amount = -0.5, .threshold = 2.0, .reduction = 0.5}};
    const Image added = applied(input, settings);
    settings.hard_light = true;
    CHECK(starbench::test::identical(applied(input, settings), added));
    CHECK(starbench::keeps_linearity_with(parameters_of(settings)));
    settings.scales[1].amount = 0.5;
    CHECK_FALSE(starbench::keeps_linearity_with(parameters_of(settings)));
    REQUIRE(detail_process().declaration().changes_flux_scale_with);
    CHECK(detail_process().declaration().changes_flux_scale_with(parameters_of(settings)));
    settings.colour = DetailColour::colour;
    CHECK(starbench::keeps_linearity_with(parameters_of(settings)));
    settings.colour = DetailColour::each_channel;
    settings.hard_light = false;
    CHECK(starbench::keeps_linearity_with(parameters_of(settings)));
}

TEST_CASE("multiscale detail: threads, progress and cancellation", "[multiscale_detail]") {
    const Size size{.width = 203, .height = 151};
    const Image input = image_of({test_plane(size, 51, 0.3, true), test_plane(size, 52, 0.2, false),
                                  test_plane(size, 53, 0.1, true)},
                                 size);
    for (const DetailColour colour :
         {DetailColour::each_channel, DetailColour::brightness, DetailColour::colour}) {
        for (const bool median_wavelet : {true, false}) {
            CAPTURE(static_cast<int>(colour), median_wavelet);
            DetailSettings settings = mixed_settings(median_wavelet, colour, true);
            settings.scales.push_back({.amount = 0.5, .threshold = 1.0, .reduction = 0.3});
            const ParameterSet parameters = parameters_of(settings);
            ExecutionContext one;
            one.thread_limit = 1;
            ExecutionContext many;
            many.thread_limit = 7;
            std::vector<double> fractions;
            many.progress = [&](double f) { fractions.push_back(f); };
            CHECK(starbench::test::identical(applied(input, parameters, one),
                                             applied(input, parameters, many)));
            REQUIRE_FALSE(fractions.empty());
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK(fractions.back() == 1.0);
            // A cancellation midway leaves the image as it was.
            std::atomic<bool> cancel{false};
            ExecutionContext cancelled;
            cancelled.cancel = &cancel;
            cancelled.progress = [&](double f) {
                if (f > 0.4) {
                    cancel = true;
                }
            };
            Image image = input;
            CHECK_THROWS_AS(detail_process().apply(image, parameters, cancelled),
                            starbench::ProcessCancelled);
            CHECK(starbench::test::identical(image, input));
        }
    }
}

TEST_CASE("multiscale detail: as an adjustment layer and through a selection",
          "[multiscale_detail]") {
    const Size size{.width = 48, .height = 40};
    const Image input =
        image_of({test_plane(size, 61, 0.3, false), test_plane(size, 62, 0.2, false),
                  test_plane(size, 63, 0.1, false)},
                 size);
    const ParameterSet parameters =
        parameters_of(mixed_settings(true, DetailColour::each_channel, false));
    const Image expected = applied(input, parameters);
    {
        starbench::Document document(input);
        document.add_adjustment_layer(detail_process(), parameters, "Detail", 1);
        CHECK(starbench::test::identical(document.flattened_image(), expected));
    }
    {
        // Half the weight on the left half: original + (processed - original) w.
        starbench::Document document(input);
        Image weights(size.width, size.height, 1);
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                weights.plane(0)[y * size.width + x] = x < size.width / 2 ? 0.5F : 1.0F;
            }
        }
        document.set_selection(weights);
        document.apply(detail_process(), parameters);
        const Image result = document.flattened_image();
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < size.count(); ++i) {
                const double w = (i % size.width) < size.width / 2 ? 0.5 : 1.0;
                const double mixed =
                    input.plane(c)[i] + (expected.plane(c)[i] - input.plane(c)[i]) * w;
                CHECK(std::abs(static_cast<double>(result.plane(c)[i]) - mixed) <= 1e-6);
            }
        }
    }
}

// ------------------------------------------------------------------------------- the scenes

namespace {

constexpr double scene_fwhm = 3.0;
constexpr double scene_beta = 4.0;

double moffat_alpha(double fwhm) {
    return fwhm / (2.0 * std::sqrt(std::pow(2.0, 1.0 / scene_beta) - 1.0));
}

/// A Moffat star of the scenes, within reach pixels of its centre.
void add_star(std::vector<double>& plane, Size size, double x, double y, double peak,
              double fwhm = scene_fwhm, long reach = 25) {
    const double a = moffat_alpha(fwhm);
    const auto cx = static_cast<long>(x);
    const auto cy = static_cast<long>(y);
    for (long py = std::max(0L, cy - reach);
         py < std::min(static_cast<long>(size.height), cy + reach + 2); ++py) {
        for (long px = std::max(0L, cx - reach);
             px < std::min(static_cast<long>(size.width), cx + reach + 2); ++px) {
            const double dx = static_cast<double>(px) - x;
            const double dy = static_cast<double>(py) - y;
            plane[static_cast<std::size_t>(py) * size.width + static_cast<std::size_t>(px)] +=
                peak * std::pow(1.0 + (dx * dx + dy * dy) / (a * a), -scene_beta);
        }
    }
}

double star_flux(double peak, double fwhm = scene_fwhm) {
    const double a = moffat_alpha(fwhm);
    return peak * std::numbers::pi * a * a / (scene_beta - 1.0);
}

struct PlantedStar {
    double x = 0.0;
    double y = 0.0;
    double peak = 0.0;
    bool on_nebula = false;
};

struct Lane {
    double y = 0.0;
    double fwhm = 0.0;
    double star_x = 0.0;
};

/// A scene with known truth: the noisy image and the same without the planted bright stars, with
/// the same noise.
struct Scene {
    Size size;
    double sigma = 0.0;
    std::vector<double> truth;
    std::vector<double> truth_smooth;
    std::vector<float> noisy;
    std::vector<float> noisy_nostars;
    std::vector<PlantedStar> bright;
    std::vector<PlantedStar> faint;
    std::vector<Lane> lanes;
    std::vector<std::uint8_t> sky;
    std::vector<std::uint8_t> nebula;
    std::vector<std::uint8_t> inner;
};

/// Positions at least apart from each other and from those taken, where ok holds.
template <typename Ok>
std::vector<std::pair<double, double>>
isolated(std::mt19937& random, std::size_t count, Size size, double apart, double border,
         std::vector<std::pair<double, double>>& taken, const Ok& ok) {
    std::vector<std::pair<double, double>> found;
    for (int attempt = 0; attempt < 100000 && found.size() < count; ++attempt) {
        const double x = border + uniform(random) * (static_cast<double>(size.width) - 2 * border);
        const double y = border + uniform(random) * (static_cast<double>(size.height) - 2 * border);
        if (!ok(x, y)) {
            continue;
        }
        bool free = true;
        for (const auto& [tx, ty] : taken) {
            free = free && std::hypot(tx - x, ty - y) >= apart;
        }
        if (free) {
            found.emplace_back(x, y);
            taken.emplace_back(x, y);
        }
    }
    return found;
}

/// The noise of the scenes: read noise and photon noise, sigma_sky 0.002 at the sky of 0.02, or
/// white noise of sigma alone; blurred by a Gaussian of width blur and scaled back to sigma.
std::vector<double> scene_noise(Size size, unsigned seed, double blur) {
    std::vector<double> z = normal_field(size.count(), seed);
    if (blur > 0.0) {
        const std::vector<double> weights = starbench::test::gaussian_weights(blur);
        z = starbench::test::separable_convolution(z, size, weights, {});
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

void finish_scene(Scene& scene, const std::vector<double>& truth_nostars, double read, double gain,
                  unsigned seed, double blur) {
    const std::vector<double> z = scene_noise(scene.size, seed, blur);
    scene.noisy.resize(z.size());
    scene.noisy_nostars.resize(z.size());
    for (std::size_t i = 0; i < z.size(); ++i) {
        const auto noisy = [&](double t) {
            return static_cast<float>(t + std::sqrt(read * read + gain * std::max(t, 0.0)) * z[i]);
        };
        scene.noisy[i] = noisy(scene.truth[i]);
        scene.noisy_nostars[i] = noisy(truth_nostars[i]);
    }
    scene.inner.assign(scene.size.count(), 0);
    for (std::size_t y = 16; y + 16 < scene.size.height; ++y) {
        for (std::size_t x = 16; x + 16 < scene.size.width; ++x) {
            scene.inner[y * scene.size.width + x] = 1;
        }
    }
}

/// Marks the samples near a star of peak above half the noise: radius 4 + 2 log10(peak / sigma).
void mark_near(std::vector<std::uint8_t>& near, Size size, double x, double y, double peak,
               double sigma, double extra = 0.0) {
    if (peak <= 0.5 * sigma) {
        return;
    }
    const double r = 4.0 + 2.0 * std::log10(std::max(peak / sigma, 1.0)) + extra;
    for (std::size_t py = 0; py < size.height; ++py) {
        for (std::size_t px = 0; px < size.width; ++px) {
            if (std::hypot(static_cast<double>(px) - x, static_cast<double>(py) - y) < r) {
                near[py * size.width + px] = 1;
            }
        }
    }
}

/// The star field with a nebula on its right part, after the study's starfield_nebula: sky 0.02,
/// sigma_sky 0.002, bright stars of 100 to 1000 sigma on the clear sky and on the nebula, faint
/// ones of 3 to 10 sigma, field stars of 0.5 to 300 sigma.
Scene star_field_scene(unsigned seed, double blur = 0.0) {
    Scene scene;
    scene.size = Size{.width = 256, .height = 256};
    const Size size = scene.size;
    const double sky = 0.02;
    const double read = 0.001;
    scene.sigma = 0.002;
    const double gain = (scene.sigma * scene.sigma - read * read) / sky;
    std::mt19937 random(2026);
    const auto n = static_cast<double>(size.width);
    // The nebula: noise blurred at widths of 0.7 to 45 pixels, summed with weights that rise
    // with the width (a spectrum falling as a power of the frequency), through an exponential,
    // under an envelope that leaves the left 40 % clear; 0.03 at the 95th percentile.
    std::vector<double> texture(size.count(), 0.0);
    double width = 0.7;
    for (unsigned k = 0; k < 7; ++k, width *= 2.0) {
        const std::vector<double> part = scene_noise(size, 500 + k, width);
        for (std::size_t i = 0; i < texture.size(); ++i) {
            texture[i] += std::pow(width, 0.6) * part[i];
        }
    }
    double mean = 0.0;
    for (const double v : texture) {
        mean += v / static_cast<double>(texture.size());
    }
    double squares = 0.0;
    for (const double v : texture) {
        squares += (v - mean) * (v - mean) / static_cast<double>(texture.size());
    }
    std::vector<double> nebula(size.count());
    for (std::size_t i = 0; i < nebula.size(); ++i) {
        nebula[i] = std::exp(1.2 * (texture[i] - mean) / std::sqrt(squares));
    }
    std::vector<double> sorted = nebula;
    std::sort(sorted.begin(), sorted.end());
    const double top = sorted[static_cast<std::size_t>(0.95 * static_cast<double>(sorted.size()))];
    std::vector<double> envelope(size.count());
    for (std::size_t py = 0; py < size.height; ++py) {
        for (std::size_t px = 0; px < size.width; ++px) {
            const double e = std::clamp((static_cast<double>(px) - 0.4 * n) / (0.2 * n), 0.0, 1.0);
            envelope[py * size.width + px] = e;
            nebula[py * size.width + px] *= 0.03 * e / top;
        }
    }
    std::vector<std::pair<double, double>> taken;
    const auto bright_sky = isolated(random, 4, size, 55.0, 28.0, taken,
                                     [&](double x, double) { return x < 0.35 * n; });
    const auto bright_nebula =
        isolated(random, 4, size, 55.0, 28.0, taken, [&](double x, double y) {
            return nebula[static_cast<std::size_t>(y) * size.width + static_cast<std::size_t>(x)] >
                   4.0 * scene.sigma;
        });
    for (const auto& [x, y] : bright_sky) {
        scene.bright.push_back(
            {.x = x, .y = y, .peak = 100.0 * std::pow(10.0, uniform(random)) * scene.sigma});
    }
    for (const auto& [x, y] : bright_nebula) {
        scene.bright.push_back({.x = x,
                                .y = y,
                                .peak = 100.0 * std::pow(10.0, uniform(random)) * scene.sigma,
                                .on_nebula = true});
    }
    // The faint stars 18 pixels clear of the bright ones and of each other.
    std::vector<std::pair<double, double>> faint_taken = taken;
    const auto faint =
        isolated(random, 40, size, 18.0, 12.0, faint_taken, [](double, double) { return true; });
    for (const auto& [x, y] : faint) {
        scene.faint.push_back(
            {.x = x, .y = y, .peak = (3.0 + 7.0 * uniform(random)) * scene.sigma});
    }
    std::vector<PlantedStar> field;
    while (field.size() < 150) {
        const double x = 5.0 + uniform(random) * (n - 10.0);
        const double y = 5.0 + uniform(random) * (n - 10.0);
        bool free = true;
        for (const auto& [tx, ty] : faint_taken) {
            free = free && std::hypot(tx - x, ty - y) >= 12.0;
        }
        if (free) {
            field.push_back(
                {.x = x, .y = y, .peak = 0.5 * std::pow(600.0, uniform(random)) * scene.sigma});
        }
    }
    scene.truth_smooth.resize(size.count());
    for (std::size_t i = 0; i < size.count(); ++i) {
        scene.truth_smooth[i] = sky + nebula[i];
    }
    std::vector<double> nostars = scene.truth_smooth;
    for (const PlantedStar& star : scene.faint) {
        add_star(nostars, size, star.x, star.y, star.peak);
    }
    for (const PlantedStar& star : field) {
        add_star(nostars, size, star.x, star.y, star.peak);
    }
    scene.truth = nostars;
    for (const PlantedStar& star : scene.bright) {
        add_star(scene.truth, size, star.x, star.y, star.peak);
    }
    std::vector<std::uint8_t> near(size.count(), 0);
    for (const auto* stars : {&scene.bright, &scene.faint, &field}) {
        for (const PlantedStar& star : *stars) {
            mark_near(near, size, star.x, star.y, star.peak, scene.sigma);
        }
    }
    finish_scene(scene, nostars, read, gain, seed, blur);
    scene.sky.assign(size.count(), 0);
    scene.nebula.assign(size.count(), 0);
    for (std::size_t i = 0; i < size.count(); ++i) {
        const bool clear = near[i] == 0 && scene.inner[i] != 0;
        scene.sky[i] = clear && envelope[i] == 0.0 ? 1 : 0;
        scene.nebula[i] = clear && nebula[i] > 3.0 * scene.sigma ? 1 : 0;
    }
    return scene;
}

/// Dark lanes beside bright stars, on a flat sky and on a broad nebula, after the study's
/// dark_features: sky 0.05, white noise 0.001, stars of peak 0.5 and FWHM 4.
Scene dark_lane_scene(unsigned seed) {
    Scene scene;
    scene.size = Size{.width = 192, .height = 256};
    const Size size = scene.size;
    scene.sigma = 0.001;
    // The nebula over the lower part; the upper 80 rows are clear sky.
    std::vector<double> base(size.count());
    for (std::size_t py = 0; py < size.height; ++py) {
        for (std::size_t px = 0; px < size.width; ++px) {
            const double dx = static_cast<double>(px) - 96.0;
            const double dy = static_cast<double>(py) - 215.0;
            base[py * size.width + px] =
                0.05 + 0.08 * std::exp(-(dx * dx / (2.0 * 60.0 * 60.0) + dy * dy / 800.0));
        }
    }
    // Lanes of FWHM 12 at 40 pixels and of FWHM 4 at 20 pixels below a star, on the sky and on
    // the nebula.
    struct Planted {
        double star_x, star_y, offset, fwhm, depth;
    };
    const std::vector<Planted> planted{{60.0, 110.0, 40.0, 12.0, 0.02},
                                       {140.0, 120.0, 20.0, 4.0, 0.015},
                                       {60.0, 180.0, 40.0, 12.0, 0.02},
                                       {140.0, 190.0, 20.0, 4.0, 0.015}};
    for (const Planted& lane : planted) {
        const double y = lane.star_y + lane.offset;
        const double s = lane.fwhm / 2.3548;
        for (std::size_t py = 0; py < size.height; ++py) {
            for (std::size_t px = 0; px < size.width; ++px) {
                const double ramp =
                    std::clamp(std::min(static_cast<double>(px) - (lane.star_x - 50.0),
                                        lane.star_x + 50.0 - static_cast<double>(px)) /
                                   10.0,
                               0.0, 1.0);
                const double d = static_cast<double>(py) - y;
                base[py * size.width + px] -= lane.depth * std::exp(-0.5 * d * d / (s * s)) * ramp;
            }
        }
        scene.lanes.push_back({.y = y, .fwhm = lane.fwhm, .star_x = lane.star_x});
        scene.bright.push_back(
            {.x = lane.star_x, .y = lane.star_y, .peak = 0.5, .on_nebula = lane.star_y > 150.0});
    }
    scene.truth = base;
    for (const PlantedStar& star : scene.bright) {
        add_star(scene.truth, size, star.x, star.y, star.peak, 4.0, 40);
    }
    scene.truth_smooth = base;
    finish_scene(scene, base, scene.sigma, 0.0, seed, 0.0);
    // The sky: the clear upper rows.
    scene.sky.assign(size.count(), 0);
    for (std::size_t i = 0; i < size.count(); ++i) {
        scene.sky[i] = scene.inner[i] != 0 && i / size.width < 80 ? 1 : 0;
    }
    scene.nebula.assign(size.count(), 0);
    return scene;
}

/// Empty sky of 0.02 with white noise of 0.002, or blurred by 0.6 pixels.
Scene empty_scene(unsigned seed, double blur) {
    Scene scene;
    scene.size = Size{.width = 256, .height = 256};
    scene.sigma = 0.002;
    scene.truth.assign(scene.size.count(), 0.02);
    scene.truth_smooth = scene.truth;
    finish_scene(scene, scene.truth, scene.sigma, 0.0, seed, blur);
    scene.sky = scene.inner;
    scene.nebula.assign(scene.size.count(), 0);
    return scene;
}

std::vector<double> run(const std::vector<float>& plane, Size size,
                        const DetailSettings& settings) {
    const Image result = applied(image_of({plane}, size), settings);
    return std::vector<double>(result.plane(0).begin(), result.plane(0).end());
}

double masked_rms(const std::vector<double>& a, const std::vector<double>& b,
                  const std::vector<std::uint8_t>& mask) {
    double squares = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (mask[i] != 0) {
            squares += (a[i] - b[i]) * (a[i] - b[i]);
            ++count;
        }
    }
    return std::sqrt(squares / static_cast<double>(count));
}

double median_of(std::vector<double> values) {
    return values.empty() ? std::numeric_limits<double>::quiet_NaN()
                          : starbench::test::median(std::move(values));
}

/// The sum of f over the samples within radius of the star's rounded centre (inside the plane).
template <typename F> void around(Size size, double x, double y, double radius, const F& f) {
    const auto cx = static_cast<long>(std::lround(x));
    const auto cy = static_cast<long>(std::lround(y));
    const auto r = static_cast<long>(std::ceil(radius));
    for (long dy = -r; dy <= r; ++dy) {
        for (long dx = -r; dx <= r; ++dx) {
            const long px = cx + dx;
            const long py = cy + dy;
            const double d = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
            if (px < 0 || py < 0 || px >= static_cast<long>(size.width) ||
                py >= static_cast<long>(size.height) || d > radius) {
                continue;
            }
            f(static_cast<std::size_t>(py) * size.width + static_cast<std::size_t>(px), d);
        }
    }
}

struct DenoiseMeasures {
    double rho = 0.0; // noise left on the sky, in sigma
    double z1 = 0.0;  // rms error without a border of 16 pixels, in sigma
    double z2 = 0.0;  // rms error on the nebula, in sigma
    double z3p = 0.0; // faint stars: peak kept
    double z3f = 0.0; // faint stars: flux within 4 pixels kept
    double z4 = 0.0;  // bright stars: flux of the error 3 to 10 pixels out, of the star's flux
};

DenoiseMeasures denoise_measures(const Scene& scene, const std::vector<double>& result) {
    DenoiseMeasures m;
    m.rho = masked_rms(result, scene.truth, scene.sky) / scene.sigma;
    m.z1 = masked_rms(result, scene.truth, scene.inner) / scene.sigma;
    m.z2 = masked_rms(result, scene.truth, scene.nebula) / scene.sigma;
    std::vector<double> peaks;
    std::vector<double> fluxes;
    for (const PlantedStar& star : scene.faint) {
        std::vector<double> alone(scene.size.count(), 0.0);
        add_star(alone, scene.size, star.x, star.y, star.peak, scene_fwhm, 8);
        double kept = 0.0;
        double planted = 0.0;
        double highest = -1.0;
        std::size_t at = 0;
        around(scene.size, star.x, star.y, 8.0, [&](std::size_t i, double d) {
            if (alone[i] > highest) {
                highest = alone[i];
                at = i;
            }
            if (d <= 4.0) {
                kept += result[i] - (scene.truth[i] - alone[i]);
                planted += alone[i];
            }
        });
        peaks.push_back((result[at] - (scene.truth[at] - alone[at])) / alone[at]);
        fluxes.push_back(kept / planted);
    }
    m.z3p = median_of(peaks);
    m.z3f = median_of(fluxes);
    std::vector<double> halo;
    for (const PlantedStar& star : scene.bright) {
        double sum = 0.0;
        around(scene.size, star.x, star.y, 10.0, [&](std::size_t i, double d) {
            if (d >= 3.0) {
                sum += result[i] - scene.truth[i];
            }
        });
        halo.push_back(sum / star_flux(star.peak));
    }
    m.z4 = median_of(halo);
    return m;
}

struct BoostMeasures {
    double gain = 0.0;        // G: contrast gain of the scales boosted on the nebula
    double ring_sky = 0.0;    // Z5: deepest ring about a bright star on the sky, worst, sigma
    double ring_nebula = 0.0; // the same on the nebula
    double sky_noise = 0.0;   // Z6: sky noise after the boost over before
    double flux = 0.0;        // flux within 8 pixels after over before, median
    double lanes = 0.0;       // Z7: deepening of a lane beside a star over without, worst
};

/// The noise of the sum of the starlet layers of the scales (0-based) for white noise of
/// standard deviation 1: the root of the sum of the squares of the summed impulse response, the
/// layers' own responses with their covariances (neighbouring layers are correlated), from the
/// one-dimensional responses of c_0, c_1, ... (the B3 filter at spacings 1, 2, 4, ...).
double band_noise_factor(const std::vector<std::size_t>& scales) {
    const std::size_t last = *std::max_element(scales.begin(), scales.end());
    std::vector<std::vector<double>> smoothed{{1.0}};
    for (std::size_t j = 0; j <= last; ++j) {
        const std::size_t spacing = std::size_t{1} << j;
        const std::array<double, 5> b3{1.0 / 16.0, 4.0 / 16.0, 6.0 / 16.0, 4.0 / 16.0, 1.0 / 16.0};
        const std::vector<double>& before = smoothed.back();
        std::vector<double> after(before.size() + 4 * spacing, 0.0);
        for (std::size_t i = 0; i < before.size(); ++i) {
            for (std::size_t k = 0; k < b3.size(); ++k) {
                after[i + k * spacing] += before[i] * b3.at(k);
            }
        }
        smoothed.push_back(std::move(after));
    }
    // The response of the band in two dimensions, centred in a square as wide as c_(last + 1).
    const std::size_t n = smoothed.back().size();
    std::vector<double> response(n * n, 0.0);
    const auto add = [&](const std::vector<double>& c, double sign) {
        const std::size_t shift = (n - c.size()) / 2;
        for (std::size_t y = 0; y < c.size(); ++y) {
            for (std::size_t x = 0; x < c.size(); ++x) {
                response[(y + shift) * n + x + shift] += sign * c[y] * c[x];
            }
        }
    };
    for (const std::size_t j : scales) {
        add(smoothed[j], 1.0);
        add(smoothed[j + 1], -1.0);
    }
    double squares = 0.0;
    for (const double v : response) {
        squares += v * v;
    }
    return std::sqrt(squares);
}

BoostMeasures boost_measures(const Scene& scene, const DetailSettings& settings,
                             std::vector<std::size_t> scales) {
    const Size size = scene.size;
    const std::vector<double> result = run(scene.noisy, size, settings);
    const std::vector<double> without = run(scene.noisy_nostars, size, settings);
    BoostMeasures m;
    // G against the band of the scales of the smooth truth, where it exceeds its noise.
    const std::size_t layers = scales.back() + 1;
    const std::vector<float> smooth = starbench::test::as_floats(scene.truth_smooth);
    const starbench::detail::PlaneSize plane_size{.width = size.width, .height = size.height};
    const auto bands = starbench::detail::starlet_decompose(smooth, plane_size, layers, {});
    const double band_noise = scene.sigma * band_noise_factor(scales);
    double along = 0.0;
    double squares = 0.0;
    for (std::size_t i = 0; i < size.count(); ++i) {
        double band = 0.0;
        for (const std::size_t j : scales) {
            band += static_cast<double>(bands.details[j][i]);
        }
        if (scene.nebula[i] != 0 && std::abs(band) > band_noise) {
            along += (result[i] - static_cast<double>(scene.noisy[i])) * band;
            squares += band * band;
        }
    }
    m.gain = squares > 0.0 ? 1.0 + along / squares : std::numeric_limits<double>::quiet_NaN();
    std::vector<double> input(scene.noisy.begin(), scene.noisy.end());
    m.sky_noise =
        masked_rms(result, scene.truth, scene.sky) / masked_rms(input, scene.truth, scene.sky);
    // Rings: result - result without the stars, 1-pixel rings up to 2.5 times twice the largest
    // scale and 6 more.
    const double reach =
        std::min(2.5 * 2.0 * static_cast<double>(std::size_t{1} << scales.back()) + 6.0, 100.0);
    std::vector<double> fluxes;
    for (const PlantedStar& star : scene.bright) {
        std::vector<double> sums(static_cast<std::size_t>(reach) + 1, 0.0);
        std::vector<double> counts(sums.size(), 0.0);
        around(size, star.x, star.y, reach + 0.5, [&](std::size_t i, double d) {
            const auto ring = static_cast<std::size_t>(std::lround(d));
            if (ring >= 1 && ring < sums.size()) {
                sums[ring] += result[i] - without[i];
                counts[ring] += 1.0;
            }
        });
        double deepest = 0.0;
        for (std::size_t r = 1; r < sums.size(); ++r) {
            if (counts[r] > 0.0) {
                deepest = std::min(deepest, sums[r] / counts[r]);
            }
        }
        double& worst = star.on_nebula ? m.ring_nebula : m.ring_sky;
        worst = std::min(worst, deepest / scene.sigma);
        // The flux within 8 pixels over the median of the ring of 12 to 16 pixels.
        const auto flux_of = [&](const std::vector<double>& plane) {
            std::vector<double> ring;
            around(size, star.x, star.y, 16.0, [&](std::size_t i, double d) {
                if (d >= 12.0) {
                    ring.push_back(plane[i]);
                }
            });
            const double level = median_of(ring);
            double sum = 0.0;
            around(size, star.x, star.y, 8.0,
                   [&](std::size_t i, double /*d*/) { sum += plane[i] - level; });
            return sum;
        };
        fluxes.push_back(flux_of(result) / flux_of(input));
    }
    m.flux = median_of(fluxes);
    // Lanes: the deepening at the lane within 40 pixels of the star, with over without the star.
    m.lanes = std::numeric_limits<double>::infinity();
    const std::vector<double> input_without(scene.noisy_nostars.begin(), scene.noisy_nostars.end());
    for (const Lane& lane : scene.lanes) {
        double with_star = 0.0;
        double without_star = 0.0;
        double count = 0.0;
        for (std::size_t py = 0; py < size.height; ++py) {
            for (std::size_t px = 0; px < size.width; ++px) {
                if (std::abs(static_cast<double>(py) - lane.y) <= std::max(1.0, 0.25 * lane.fwhm) &&
                    std::abs(static_cast<double>(px) - lane.star_x) <= 40.0) {
                    const std::size_t i = py * size.width + px;
                    with_star += result[i] - input[i];
                    without_star += without[i] - input_without[i];
                    count += 1.0;
                }
            }
        }
        if (without_star / count < -0.2 * scene.sigma) {
            m.lanes = std::min(m.lanes, with_star / without_star);
        }
    }
    return m;
}

DetailSettings denoise_settings(bool median_wavelet, double factor) {
    DetailSettings settings;
    settings.median_wavelet = median_wavelet;
    settings.scales = {{.threshold = 3.0 * factor, .reduction = 1.0},
                       {.threshold = 2.0 * factor, .reduction = 0.7},
                       {.threshold = 1.0 * factor, .reduction = 0.5},
                       {.threshold = 0.5 * factor, .reduction = 0.3}};
    return settings;
}

DetailSettings boost_settings(bool median_wavelet, std::vector<std::size_t> scales, double amount,
                              double threshold, bool protect = false) {
    DetailSettings settings;
    settings.median_wavelet = median_wavelet;
    settings.protect_stars = protect;
    settings.scales.assign(scales.back() + 1, DetailScale{.threshold = threshold});
    for (const std::size_t j : scales) {
        settings.scales[j].amount = amount;
    }
    return settings;
}

/// The noise power kept of empty sky with a threshold of 3 and full reduction on every scale.
double kept_noise(const Scene& scene, bool median_wavelet) {
    DetailSettings settings;
    settings.median_wavelet = median_wavelet;
    settings.scales.assign(8, DetailScale{.threshold = 3.0, .reduction = 1.0});
    const std::vector<double> result = run(scene.noisy, scene.size, settings);
    const std::vector<double> input(scene.noisy.begin(), scene.noisy.end());
    return std::pow(masked_rms(result, scene.truth, scene.inner), 2) /
           std::pow(masked_rms(input, scene.truth, scene.inner), 2);
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

// The regression tests hold the values reached on these scenes with some room; the targets of the
// method are named beside them.

TEST_CASE("multiscale detail: denoising keeps faint stars and the nebula", "[multiscale_detail]") {
    // Thresholds 3, 2, 1 and 0.5 and reductions 1, 0.7, 0.5 and 0.3 on the scales of 1 to 8
    // pixels.
    const Scene scene = star_field_scene(1000);
    const std::vector<double> input(scene.noisy.begin(), scene.noisy.end());
    const DenoiseMeasures before = denoise_measures(scene, input);
    CHECK(before.rho > 0.9);
    CHECK(before.rho < 1.1);
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        const DenoiseMeasures m = denoise_measures(
            scene, run(scene.noisy, scene.size, denoise_settings(median_wavelet, 1.0)));
        CAPTURE(m.rho, m.z1, m.z2, m.z3p, m.z3f, m.z4);
        // Reached: rho 0.14, Z1 0.52, Z2 0.53, Z3p 0.97, Z3f 0.99 to 1.0, Z4 -0.3 to -0.6 %.
        CHECK(m.rho < 0.17);
        CHECK(m.z1 < 0.56);
        CHECK(m.z2 < 0.58);
        // Faint stars keep at least 95 % of their peak and flux (Z3), bright ones get no halo
        // of more than 1 % of their flux (Z4).
        CHECK(m.z3p > 0.95);
        CHECK(m.z3f > 0.95);
        CHECK(std::abs(m.z4) < 0.01);
    }
}

TEST_CASE("multiscale detail: boosting 1 and 2 pixels draws weak rings and little noise",
          "[multiscale_detail]") {
    // The gain is measured where the band of the boosted scales of the truth stands out of the
    // band's noise, which holds the covariance of neighbouring layers: for 1 and 2 pixels 0.978
    // of the noise of a sample, not the 0.913 of the layers' noises added in squares.
    for (std::size_t j = 0; j < 6; ++j) {
        CHECK(std::abs(band_noise_factor({j}) - starbench::detail::starlet_noise_factor(j)) <
              1e-12);
    }
    CHECK(std::abs(band_noise_factor({0, 1}) - 0.978) < 0.001);
    const Scene field = star_field_scene(1000);
    const Scene lanes = dark_lane_scene(3000);
    {
        // Decision limits at a contrast gain of 1.5: rings within 1 sigma (Z5), the sky noise up
        // by at most 5 % (Z6). Median-wavelet, threshold 3, amount 2.5. Reached: G 1.57, rings
        // -0.01 and -0.10 sigma, sky noise x1.009, lanes 0.98, star flux x2.8.
        const DetailSettings settings = boost_settings(true, {0, 1}, 2.5, 3.0);
        const BoostMeasures m = boost_measures(field, settings, {0, 1});
        const BoostMeasures dark = boost_measures(lanes, settings, {0, 1});
        CAPTURE(m.gain, m.ring_sky, m.ring_nebula, m.flux, dark.sky_noise, dark.lanes);
        CHECK(m.gain > 1.5);
        CHECK(m.ring_sky > -0.25);
        CHECK(m.ring_nebula > -0.25);
        CHECK(dark.sky_noise < 1.03);
        CHECK(dark.lanes > 0.93);
        // Bright stars get brighter: the medians keep their cores in these scales.
        CHECK(m.flux > 2.0);
    }
    {
        // At a gain of 2 the sky noise at most x2.04; threshold 3 and amount 4.5 also keep the
        // rings within 1 sigma. Reached: G 2.02, rings -0.03 and -0.32 sigma, sky noise x1.017.
        const DetailSettings settings = boost_settings(true, {0, 1}, 4.5, 3.0);
        const BoostMeasures m = boost_measures(field, settings, {0, 1});
        const BoostMeasures dark = boost_measures(lanes, settings, {0, 1});
        CAPTURE(m.gain, m.ring_sky, m.ring_nebula, dark.sky_noise);
        CHECK(m.gain > 1.98);
        CHECK(m.ring_sky > -0.6);
        CHECK(m.ring_nebula > -0.6);
        CHECK(dark.sky_noise < 1.05);
    }
    {
        // Protect stars: the stars keep their light, without rings, and the gain is small at
        // threshold 3. Reached: flux x1.000, G 1.08.
        const DetailSettings settings = boost_settings(true, {0, 1}, 3.0, 3.0, true);
        const BoostMeasures m = boost_measures(field, settings, {0, 1});
        const BoostMeasures dark = boost_measures(lanes, settings, {0, 1});
        CAPTURE(m.gain, m.ring_sky, m.ring_nebula, m.flux, dark.sky_noise, dark.lanes);
        CHECK(m.flux > 0.98);
        CHECK(m.flux < 1.02);
        CHECK(m.ring_sky > -0.1);
        CHECK(m.ring_nebula > -0.1);
        CHECK(dark.sky_noise < 1.03);
        CHECK(dark.lanes > 0.93);
        CHECK(m.gain > 1.03);
        // Off, the switch gives the same bits as before it was there: the default.
        DetailSettings off = settings;
        off.protect_stars = false;
        ParameterSet without = parameters_of(off);
        ParameterSet defaults = detail_process().default_parameters();
        for (const starbench::ParameterDeclaration& parameter :
             detail_process().declaration().parameters) {
            if (parameter.identifier != "protect_stars") {
                defaults.set(parameter.identifier, without.value(parameter.identifier));
            }
        }
        const Image input = image_of({field.noisy}, field.size);
        CHECK(starbench::test::identical(applied(input, without), applied(input, defaults)));
    }
    {
        // The starlet draws rings around bright stars. Reached: -8.3 sigma.
        const BoostMeasures m =
            boost_measures(field, boost_settings(false, {0, 1}, 1.0, 3.0), {0, 1});
        CHECK(m.ring_sky < -3.0);
    }
}

TEST_CASE("multiscale detail: boosting larger scales and the dark lanes beside stars",
          "[multiscale_detail]") {
    const Scene field = star_field_scene(1000);
    const Scene lanes = dark_lane_scene(3000);
    for (const std::vector<std::size_t>& scales :
         {std::vector<std::size_t>{2, 3}, std::vector<std::size_t>{4, 5}}) {
        CAPTURE(scales);
        // Median-wavelet, threshold 3, amount 1. Reached: G 1.7 and 2.0, rings -0.09 sigma at
        // worst, sky noise x1.000, lanes 1.00 to 1.02: a dark lane beside a star is deepened as
        // without the star (Z7, at least 90 %).
        const DetailSettings settings = boost_settings(true, scales, 1.0, 3.0);
        const BoostMeasures m = boost_measures(field, settings, scales);
        const BoostMeasures dark = boost_measures(lanes, settings, scales);
        CAPTURE(m.gain, m.ring_sky, m.ring_nebula, dark.sky_noise, dark.lanes, dark.ring_sky);
        CHECK(m.gain > 1.5);
        CHECK(m.ring_sky > -0.5);
        CHECK(m.ring_nebula > -0.5);
        CHECK(dark.ring_sky > -0.5);
        CHECK(dark.lanes > 0.95);
        CHECK(dark.sky_noise < 1.02);
    }
}

TEST_CASE("multiscale detail: how much more is kept of correlated noise than of white noise",
          "[multiscale_detail]") {
    // Threshold 3 and full reduction on every scale of empty sky. The noise of each scale comes
    // from differences of neighbours and so follows correlated noise. Reached: white 0.0046 and
    // 0.0031 of the noise power kept, correlated 0.0105 and 0.0092 (median-wavelet, starlet). The
    // target of the method, at most twice the power of white noise (Z8), is missed here by the
    // noise that the model of compact sources keeps (ratios 2.3 and 3.0; 2.4 and 3.1 while the
    // model reckoned in sigma_0 / e_0, a part of the sample noise where the noise is correlated).
    // The test holds what is reached, not the target.
    const Scene white = empty_scene(4000, 0.0);
    const Scene correlated = empty_scene(4100, 0.6);
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        const double kept_white = kept_noise(white, median_wavelet);
        const double kept_correlated = kept_noise(correlated, median_wavelet);
        CAPTURE(kept_white, kept_correlated);
        CHECK(kept_white < 0.006);
        CHECK(kept_correlated < 0.013);
        CHECK(kept_correlated / kept_white < (median_wavelet ? 2.6 : 3.5));
    }
}

TEST_CASE("multiscale detail: the model of correlated noise matches the reference",
          "[multiscale_detail]") {
    // Noise blurred by a Gaussian of width 1, as registration and stacking blur it: the model of
    // compact sources reckons its profile floor and blend in the noise of one sample as measured
    // (multiscale/compact_sources.h), not in sigma_0 / e_0, which is about half of it here.
    const Size size{.width = 80, .height = 64};
    std::mt19937 random(31);
    std::vector<starbench::test::Star> stars;
    for (int i = 0; i < 8; ++i) {
        stars.push_back({.x = 4.0 + uniform(random) * 72.0,
                         .y = 4.0 + uniform(random) * 56.0,
                         .peak = (i < 3 ? 0.3 : 0.03) * (0.5 + uniform(random)),
                         .width = 0.8 + 1.2 * uniform(random)});
    }
    std::vector<double> truth = starbench::test::star_field(size, 0.02, stars);
    const std::vector<double> z = scene_noise(size, 32, 1.0);
    std::vector<float> plane(size.count());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = static_cast<float>(truth[i] + 0.004 * z[i]);
    }
    const Image input = image_of({plane}, size);
    for (const bool median_wavelet : {true, false}) {
        for (const bool protect : {false, true}) {
            CAPTURE(median_wavelet, protect);
            const DetailSettings settings =
                mixed_settings(median_wavelet, DetailColour::each_channel, protect);
            const auto expected =
                starbench::test::reference_multiscale_detail({plane}, size, settings);
            CHECK(largest_difference(applied(input, settings), expected, input) <= 2e-6);
        }
    }
}

namespace {

/// A star field in colour on a grey sky of 0.02 with white noise of 0.002 in each channel: bright
/// stars of 30 to 300 noise widths, in turn redder, bluer, greener and more magenta than the sky,
/// so that each colour plane holds stars above and below its surroundings; and the same without
/// the stars, with the same noise.
struct ColourScene {
    Size size;
    double sigma = 0.002;
    std::vector<PlantedStar> stars;
    std::array<std::array<double, 3>, 4> colours{};
    std::array<std::vector<double>, 3> truth;
    std::array<std::vector<float>, 3> noisy;
    std::array<std::vector<float>, 3> noisy_nostars;
};

ColourScene colour_star_scene(unsigned seed) {
    ColourScene scene;
    scene.size = Size{.width = 192, .height = 192};
    const Size size = scene.size;
    scene.colours = {{{1.4, 0.9, 0.6}, {0.6, 0.9, 1.4}, {0.8, 1.3, 0.8}, {1.2, 0.7, 1.2}}};
    std::mt19937 random(seed);
    std::vector<std::pair<double, double>> taken;
    for (const auto& [x, y] :
         isolated(random, 16, size, 34.0, 18.0, taken, [](double, double) { return true; })) {
        scene.stars.push_back(
            {.x = x, .y = y, .peak = 30.0 * std::pow(10.0, uniform(random)) * scene.sigma});
    }
    for (std::size_t c = 0; c < 3; ++c) {
        scene.truth.at(c).assign(size.count(), 0.02);
        for (std::size_t k = 0; k < scene.stars.size(); ++k) {
            const PlantedStar& star = scene.stars[k];
            add_star(scene.truth.at(c), size, star.x, star.y,
                     star.peak * scene.colours.at(k % 4).at(c));
        }
        const std::vector<double> z =
            normal_field(size.count(), seed + 1 + static_cast<unsigned>(c));
        scene.noisy.at(c).resize(size.count());
        scene.noisy_nostars.at(c).resize(size.count());
        for (std::size_t i = 0; i < size.count(); ++i) {
            scene.noisy.at(c)[i] = static_cast<float>(scene.truth.at(c)[i] + scene.sigma * z[i]);
            scene.noisy_nostars.at(c)[i] = static_cast<float>(0.02 + scene.sigma * z[i]);
        }
    }
    return scene;
}

/// The colour planes I2 (k = 0) and I3 (k = 1) of the three planes of an image.
std::vector<double> colour_plane(const Image& image, std::size_t k) {
    std::vector<double> plane(image.plane(0).size());
    for (std::size_t i = 0; i < plane.size(); ++i) {
        const auto r = static_cast<double>(image.plane(0)[i]);
        const auto g = static_cast<double>(image.plane(1)[i]);
        const auto b = static_cast<double>(image.plane(2)[i]);
        plane[i] = k == 0 ? (r - b) / 2.0 : (2.0 * g - r - b) / 4.0;
    }
    return plane;
}

/// For each star and each colour plane in which it stands out by at least a fifth of its peak,
/// above or below the sky, with star the result minus the result without the stars and wanted
/// the same of the reference: the star's colour within 4 pixels over that wanted, and its halo,
/// the sum of star - wanted from 4 to 10 pixels out over the colour wanted within 4 pixels.
struct ColourKept {
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    double halo = 0.0;
    std::size_t above = 0;
    std::size_t below = 0;
};

ColourKept colour_kept(const ColourScene& scene, const Image& result, const Image& without,
                       const Image& reference, const Image& reference_without) {
    ColourKept kept;
    for (std::size_t k = 0; k < 2; ++k) {
        const std::vector<double> got = colour_plane(result, k);
        const std::vector<double> got_without = colour_plane(without, k);
        const std::vector<double> wanted = colour_plane(reference, k);
        const std::vector<double> wanted_without = colour_plane(reference_without, k);
        for (std::size_t s = 0; s < scene.stars.size(); ++s) {
            const std::array<double, 3>& colour = scene.colours.at(s % 4);
            const double share = k == 0 ? (colour[0] - colour[2]) / 2.0
                                        : (2.0 * colour[1] - colour[0] - colour[2]) / 4.0;
            if (std::abs(share) < 0.2) {
                continue;
            }
            (share > 0.0 ? kept.above : kept.below) += 1;
            const PlantedStar& star = scene.stars[s];
            double inside = 0.0;
            double inside_wanted = 0.0;
            double halo = 0.0;
            around(scene.size, star.x, star.y, 10.0, [&](std::size_t i, double d) {
                const double from_star = got[i] - got_without[i];
                const double from_wanted = wanted[i] - wanted_without[i];
                if (d <= 4.0) {
                    inside += from_star;
                    inside_wanted += from_wanted;
                } else {
                    halo += from_star - from_wanted;
                }
            });
            kept.lowest = std::min(kept.lowest, inside / inside_wanted);
            kept.highest = std::max(kept.highest, inside / inside_wanted);
            kept.halo = std::max(kept.halo, std::abs(halo / inside_wanted));
        }
    }
    return kept;
}

} // namespace

TEST_CASE("multiscale detail: Colour keeps the colour of stars redder and bluer than the sky",
          "[multiscale_detail]") {
    const ColourScene scene = colour_star_scene(5000);
    const Image input = image_of({scene.noisy[0], scene.noisy[1], scene.noisy[2]}, scene.size);
    const Image input_without = image_of(
        {scene.noisy_nostars[0], scene.noisy_nostars[1], scene.noisy_nostars[2]}, scene.size);
    const Image truth = image_of({starbench::test::as_floats(scene.truth[0]),
                                  starbench::test::as_floats(scene.truth[1]),
                                  starbench::test::as_floats(scene.truth[2])},
                                 scene.size);
    const Image sky = image_of({std::vector<float>(scene.size.count(), 0.02F),
                                std::vector<float>(scene.size.count(), 0.02F),
                                std::vector<float>(scene.size.count(), 0.02F)},
                               scene.size);
    for (const bool median_wavelet : {true, false}) {
        CAPTURE(median_wavelet);
        {
            // Protect stars and a boost of the colour at 1 and 2 pixels: the stars keep their
            // colour, those below their surroundings in a colour plane too. Reached: 0.996 to
            // 1.001; without the sources below their surroundings the colour of such a star was
            // boosted up to 2.5 times.
            DetailSettings settings = boost_settings(median_wavelet, {0, 1}, 2.0, 3.0, true);
            settings.colour = DetailColour::colour;
            const ColourKept kept =
                colour_kept(scene, applied(input, settings), applied(input_without, settings),
                            input, input_without);
            CAPTURE(kept.lowest, kept.highest, kept.halo, kept.above, kept.below);
            CHECK(kept.above >= 6);
            CHECK(kept.below >= 6);
            CHECK(kept.lowest > 0.97);
            CHECK(kept.highest < 1.03);
            CHECK(kept.halo < 0.03);
        }
        {
            // A noise reduction of the colour: the stars keep their colour and get no coloured
            // halo. Reached: colour kept 0.98 to 1.02, the faint wings beyond 4 pixels lose up to
            // 4 % of the colour within 4 pixels, as each channel on its own loses up to 3 %.
            // Without the sources below their surroundings such a star kept 0.74 of its colour,
            // and the halos reached 8 % (24 % with Wavelet).
            DetailSettings settings = denoise_settings(median_wavelet, 1.0);
            settings.colour = DetailColour::colour;
            const ColourKept kept = colour_kept(scene, applied(input, settings),
                                                applied(input_without, settings), truth, sky);
            CAPTURE(kept.lowest, kept.highest, kept.halo);
            CHECK(kept.lowest > 0.97);
            CHECK(kept.highest < 1.03);
            CHECK(kept.halo < 0.05);
        }
    }
}

TEST_CASE("multiscale detail: measures of the scenes", "[.][multiscale_detail_values]") {
    const auto start = std::chrono::steady_clock::now();
    const Scene field = star_field_scene(1000);
    const Scene lanes = dark_lane_scene(3000);
    const Scene white = empty_scene(4000, 0.0);
    const Scene correlated = empty_scene(4100, 0.6);
    std::printf("scenes made in %.2f s\n", seconds_since(start));
    for (const bool median_wavelet : {true, false}) {
        for (const double factor : {0.5, 1.0, 1.5}) {
            const auto t = std::chrono::steady_clock::now();
            const DenoiseMeasures m = denoise_measures(
                field, run(field.noisy, field.size, denoise_settings(median_wavelet, factor)));
            std::printf("denoise %s x%.1f: rho %.3f Z1 %.3f Z2 %.3f Z3p %.3f Z3f %.3f Z4 %.5f "
                        "(%.2f s)\n",
                        median_wavelet ? "mw" : "starlet", factor, m.rho, m.z1, m.z2, m.z3p, m.z3f,
                        m.z4, seconds_since(t));
        }
    }
    const std::vector<std::vector<std::size_t>> tasks{{0, 1}, {2, 3}, {4, 5}};
    for (const auto& scales : tasks) {
        for (const bool median_wavelet : {true, false}) {
            for (const bool protect : {false, true}) {
                for (const double threshold : {1.0, 3.0}) {
                    for (const double amount : {0.5, 1.0, 2.0, 3.0, 5.0}) {
                        const auto t = std::chrono::steady_clock::now();
                        const DetailSettings settings =
                            boost_settings(median_wavelet, scales, amount, threshold, protect);
                        const BoostMeasures m = boost_measures(field, settings, scales);
                        const BoostMeasures d = boost_measures(lanes, settings, scales);
                        std::printf("boost %zu-%zu %s%s t%.0f a%.1f: G %.3f Z5 %.3f/%.3f Z6 %.3f "
                                    "(field %.3f) Z7 %.3f flux8 %.3f (%.2f s)\n",
                                    scales.front(), scales.back(),
                                    median_wavelet ? "mw" : "starlet", protect ? " protect" : "",
                                    threshold, amount, m.gain, m.ring_sky, m.ring_nebula,
                                    d.sky_noise, m.sky_noise, d.lanes, m.flux, seconds_since(t));
                    }
                }
            }
        }
    }
    for (const bool median_wavelet : {true, false}) {
        std::printf("Z8 %s: white %.4f correlated %.4f\n", median_wavelet ? "mw" : "starlet",
                    kept_noise(white, median_wavelet), kept_noise(correlated, median_wavelet));
    }
    std::printf("total %.2f s\n", seconds_since(start));
}
