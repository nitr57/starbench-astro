// SPDX-License-Identifier: GPL-3.0-or-later

// dark_structure_enhancement. Both transforms against their definition computed here with a plain
// median of every window; the properties a user relies on: no dark ring around a star while a
// lane of the same width is deepened, the noise of a flat field nearly untouched, no sample
// brighter or below 0, colours kept, the borders, special values, the caution for a linear image
// and the threads. The hidden case "[dark_structure_study]" is the study of
// docs/developer/recorded-figures.md: made-up scenes against the plain starlet form, printed as a
// table. The reduced preview against the block means of the exact result is bounded at the end; the
// hidden cases "[dark_structure_preview_study]" and "[dark_structure_preview_time]" print its
// numbers.

#include "multiscale/median_transform.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"
#include "statistics_range.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::PlaneSize;

namespace {

const Process& enhancement() {
    const Process* process = starbench::find_process("dark_structure_enhancement");
    REQUIRE(process != nullptr);
    return *process;
}

/// Position i of a line of n samples reflected with the edge sample repeated, period 2n.
std::size_t reflect(long i, std::size_t n) {
    const long period = 2 * static_cast<long>(n);
    long m = i % period;
    if (m < 0) {
        m += period;
    }
    return m >= static_cast<long>(n) ? static_cast<std::size_t>(period - 1 - m)
                                     : static_cast<std::size_t>(m);
}

double plain_median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2.0;
}

/// One scale of the median transform as its definition reads (median_transform.h), for planes
/// of finite samples: the mean of the medians of the discs dx^2 + dy^2 <= r^2 and <= r^2 + r.
std::vector<double> plain_scale(const std::vector<double>& plane, PlaneSize size, long radius) {
    std::vector<double> result(plane.size());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            std::vector<double> inner;
            std::vector<double> outer;
            for (long dy = -radius; dy <= radius; ++dy) {
                for (long dx = -radius; dx <= radius; ++dx) {
                    const long d2 = dx * dx + dy * dy;
                    if (d2 > radius * radius + radius) {
                        continue;
                    }
                    const double v =
                        plane[reflect(static_cast<long>(y) + dy, size.height) * size.width +
                              reflect(static_cast<long>(x) + dx, size.width)];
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

/// The result for a plane of finite samples with Noise threshold 0, from the definition at the
/// top of dark_structure_enhancement.cpp, with a plain median of every window. The median-wavelet
/// transform takes its smoothing and the noise of its median residual from the engine
/// (smooth_plane, clipped_background), whose own tests cover them.
std::vector<float> expected_plane(std::span<const float> plane, PlaneSize size, bool hybrid,
                                  double amount, double smallest, double largest,
                                  double protection) {
    std::vector<double> finer(plane.begin(), plane.end());
    std::vector<float> darkening(plane.size(), 0.0F);
    for (std::size_t i = 0;; ++i) {
        const auto scale = static_cast<long>(std::size_t{1} << (hybrid ? i + 1 : i));
        const double s = std::log2(static_cast<double>(scale));
        if (s > std::log2(largest) + 1.0 - 1e-9 || scale > 256) {
            break;
        }
        const double weight = std::clamp(s - std::log2(smallest) + 1.0, 0.0, 1.0) *
                              std::clamp(std::log2(largest) - s + 1.0, 0.0, 1.0);
        std::vector<double> coarser = plain_scale(finer, size, scale);
        std::vector<std::uint8_t> bright(plane.size(), 0);
        if (hybrid) {
            std::vector<float> residual(plane.size());
            for (std::size_t k = 0; k < plane.size(); ++k) {
                residual[k] = static_cast<float>(finer[k] - coarser[k]);
            }
            const auto noise = starbench::detail::clipped_background(
                residual, 3.0, std::numeric_limits<float>::max(), {});
            const double limit = noise ? 3.0 * noise->noise : 0.0;
            std::vector<float> kept(plane.size());
            for (std::size_t k = 0; k < plane.size(); ++k) {
                const double m = finer[k] - coarser[k];
                bright[k] = m > limit ? 1 : 0;
                kept[k] = static_cast<float>(std::abs(m) > limit ? finer[k] - m : finer[k]);
            }
            std::vector<float> denominators;
            starbench::detail::smooth_plane(kept, kept, size, starbench::detail::starlet_kernel(i),
                                            {}, denominators, {});
            coarser.assign(kept.begin(), kept.end());
        }
        for (std::size_t k = 0; k < plane.size(); ++k) {
            const double w = finer[k] - coarser[k];
            if (weight > 0.0 && w < 0.0 && bright[k] == 0) {
                darkening[k] =
                    static_cast<float>(static_cast<double>(darkening[k]) - amount * weight * w);
            }
        }
        finer = coarser;
    }
    std::vector<float> result(plane.size());
    for (std::size_t k = 0; k < plane.size(); ++k) {
        const double p = plane[k];
        const double d = darkening[k];
        result[k] = p > 0.0 && p <= 1.0 && d > 0.0
                        ? static_cast<float>(p * ((p + protection) / (p + protection + d)))
                        : plane[k];
    }
    return result;
}

/// A Moffat star (beta 3) of the given peak and FWHM at (cx, cy), added to the plane.
void add_star(std::vector<float>& plane, PlaneSize size, double cx, double cy, double peak,
              double fwhm) {
    const double alpha = fwhm / (2.0 * std::sqrt(std::pow(2.0, 1.0 / 3.0) - 1.0));
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double d = std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy);
            const double u = d / alpha;
            plane[y * size.width + x] =
                static_cast<float>(plane[y * size.width + x] + peak * std::pow(1.0 + u * u, -3.0));
        }
    }
}

double gaussian(double d, double fwhm) {
    const double s = fwhm / 2.3548;
    return std::exp(-0.5 * d * d / (s * s));
}

Image mono(const std::vector<float>& plane, PlaneSize size) {
    Image image(size.width, size.height, 1);
    std::copy(plane.begin(), plane.end(), image.plane(0).begin());
    return image;
}

Image applied(const Image& input, const ParameterSet& parameters,
              const ExecutionContext& context = {}) {
    Image image = input;
    enhancement().apply(image, parameters, context);
    return image;
}

/// White Gaussian noise of standard deviation sigma about level.
std::vector<float> noise_plane(PlaneSize size, double level, double sigma, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> gaussian_noise(level, sigma);
    std::vector<float> plane(size.count());
    for (float& v : plane) {
        v = static_cast<float>(gaussian_noise(random));
    }
    return plane;
}

} // namespace

TEST_CASE("dark_structure_enhancement declares its parameters", "[dark_structure_enhancement]") {
    const auto& declaration = enhancement().declaration();
    CHECK(declaration.label == "Dark Structure Enhancement");
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK_FALSE(declaration.keeps_flux_scale);
    CHECK(declaration.assumes_unit_range);
    CHECK(declaration.reduced_preview == starbench::ReducedPreview::scaled);
    CHECK(declaration.find_parameter("smallest_scale")->scaling == starbench::PixelScaling::length);
    CHECK(declaration.find_parameter("largest_scale")->scaling == starbench::PixelScaling::length);
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.defaults_incomplete);
    CHECK(declaration.credits.empty());
    const ParameterSet defaults = enhancement().default_parameters();
    CHECK(defaults.real("amount") == 1.0);
    CHECK(defaults.choice("layers") == "median_wavelet");
    CHECK(defaults.integer("smallest_scale") == 4);
    CHECK(defaults.integer("largest_scale") == 64);
    CHECK(defaults.real("noise_threshold") == 3.0);
    CHECK(defaults.real("shadow_protection") == 0.1);
    CHECK(defaults.choice("result") == "enhanced");
    CHECK(enhancement().check(defaults) == std::nullopt);

    ParameterSet reversed = defaults;
    reversed.set("smallest_scale", std::int64_t{32});
    reversed.set("largest_scale", std::int64_t{8});
    const std::optional<std::string> problem = enhancement().check(reversed);
    REQUIRE(problem);
    CHECK_THAT(*problem, ContainsSubstring("must not be above the largest scale"));
}

TEST_CASE("dark_structure_enhancement matches the definition", "[dark_structure_enhancement]") {
    // A plane with a lane, a dark spot, a star and noise, against a plain median of every window;
    // Noise threshold 0 so that no threshold enters. Bit for bit.
    const PlaneSize size{.width = 37, .height = 29};
    std::vector<float> plane = noise_plane(size, 0.3, 0.02, 3);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double lane = gaussian(static_cast<double>(y) - 9.3, 3.0);
            const double spot = gaussian(
                std::hypot(static_cast<double>(x) - 25.0, static_cast<double>(y) - 20.0), 5.0);
            plane[y * size.width + x] =
                static_cast<float>(plane[y * size.width + x] * (1.0 - 0.4 * lane - 0.3 * spot));
        }
    }
    add_star(plane, size, 8.4, 21.7, 0.6, 3.0);
    for (const char* layers : {"median", "median_wavelet"}) {
        for (const auto& [amount, smallest, largest, protection] :
             std::vector<std::tuple<double, std::int64_t, std::int64_t, double>>{
                 {1.5, 4, 64, 0.1}, {2.5, 1, 8, 0.0}, {0.7, 3, 12, 0.3}, {1.0, 16, 16, 0.05}}) {
            CAPTURE(layers, amount, smallest, largest, protection);
            ParameterSet set = enhancement().default_parameters();
            set.set("layers", std::string(layers));
            set.set("amount", amount);
            set.set("smallest_scale", smallest);
            set.set("largest_scale", largest);
            set.set("shadow_protection", protection);
            set.set("noise_threshold", 0.0);
            const Image result = applied(mono(plane, size), set);
            const std::vector<float> expected = expected_plane(
                plane, size, std::string_view(layers) == "median_wavelet", amount,
                static_cast<double>(smallest), static_cast<double>(largest), protection);
            std::size_t differing = 0;
            std::size_t changed = 0;
            for (std::size_t i = 0; i < plane.size(); ++i) {
                differing += std::bit_cast<std::uint32_t>(result.plane(0)[i]) !=
                                     std::bit_cast<std::uint32_t>(expected[i])
                                 ? 1U
                                 : 0U;
                changed += result.plane(0)[i] != plane[i] ? 1U : 0U;
            }
            CHECK(differing == 0);
            CHECK(changed > 0);
        }
    }
}

TEST_CASE("dark_structure_enhancement leaves no dark ring around a star but deepens a lane",
          "[dark_structure_enhancement]") {
    // A star of FWHM 4 on a flat sky of 0.1, and far from it a lane of the same width (FWHM 4)
    // in a bright band: the lane is deepened, the sky around the star not, or by far less than
    // the plain starlet form would (several hundredths; the study in
    // docs/developer/recorded-figures.md).
    const PlaneSize size{.width = 400, .height = 160};
    std::vector<float> plane(size.count(), 0.1F);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 250; x < size.width; ++x) {
            const double lane = gaussian(static_cast<double>(x) - 320.0, 4.0);
            plane[y * size.width + x] = static_cast<float>(0.1 + 0.4 * (1.0 - 0.5 * lane));
        }
    }
    add_star(plane, size, 70.3, 79.6, 0.85, 4.0);
    const Image input = mono(plane, size);
    for (const char* layers : {"median", "median_wavelet"}) {
        CAPTURE(layers);
        ParameterSet set = enhancement().default_parameters();
        set.set("layers", std::string(layers));
        const Image result = applied(input, set);
        double ring = 0.0;
        double lane_in = 0.0;
        double lane_out = 0.0;
        std::size_t lane_count = 0;
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const std::size_t i = y * size.width + x;
                const double in = input.plane(0)[i];
                const double out = result.plane(0)[i];
                CHECK(out <= in);
                if (std::hypot(static_cast<double>(x) - 70.3, static_cast<double>(y) - 79.6) <
                    40.0) {
                    ring = std::max(ring, in - out);
                }
                if (x >= 318 && x <= 322 && y >= 20 && y < 140) {
                    lane_in += in;
                    lane_out += out;
                    ++lane_count;
                }
            }
        }
        const double depth = 0.5 - lane_in / static_cast<double>(lane_count);
        const double added = (lane_in - lane_out) / static_cast<double>(lane_count);
        CAPTURE(depth, added, ring);
        // The bound: with medians alone nothing within 40 pixels of the star is darkened by
        // more than 1e-6 (measured: 0); with the median-wavelet layers by less than 5e-5
        // (measured: 1e-5), a two-hundredth of a noise width of 0.01.
        CHECK(ring <= (std::string_view(layers) == "median" ? 1e-6 : 5e-5));
        // The lane lies 0.2 below its surroundings of 0.5 at its middle; at the default Amount
        // of 1.5 more than half its depth is added (measured: 0.74 with medians, 0.69 with
        // median-wavelet layers), less than the Amount itself.
        CHECK(added > 0.5 * depth);
        CHECK(added < 1.5 * depth);
    }
}

TEST_CASE("dark_structure_enhancement leaves the noise of a flat field nearly as it is",
          "[dark_structure_enhancement]") {
    const PlaneSize size{.width = 512, .height = 512};
    const double sigma = 0.01;
    for (unsigned seed : {1U, 2U}) {
        const std::vector<float> plane = noise_plane(size, 0.15, sigma, seed);
        const Image input = mono(plane, size);
        const Image result = applied(input, enhancement().default_parameters());
        double squares = 0.0;
        double sum = 0.0;
        for (std::size_t i = 0; i < plane.size(); ++i) {
            const double change =
                static_cast<double>(input.plane(0)[i]) - static_cast<double>(result.plane(0)[i]);
            CHECK(change >= 0.0);
            squares += change * change;
            sum += change;
        }
        const double n = static_cast<double>(plane.size());
        // The darkening of a field of pure noise: its root mean square below 2 % of the noise
        // and its mean below 0.2 % (measured: 1.3 % and 0.1 %).
        CHECK(std::sqrt(squares / n) < 0.02 * sigma);
        CHECK(sum / n < 0.002 * sigma);
    }
}

TEST_CASE("dark_structure_enhancement leaves a sample above 1 as it is",
          "[dark_structure_enhancement]") {
    // A sample above 1 in a darker hollow: both medians of radius 1 at the centre are 2, so the
    // darkening is 1.3125, which would take 1.125 to about 0.54; it stays 1.125. Its neighbours
    // at 2 stay too, while the sky around may darken.
    const PlaneSize size{.width = 9, .height = 9};
    std::vector<float> plane(size.count(), 0.2F);
    for (std::size_t y = 3; y < 6; ++y) {
        for (std::size_t x = 3; x < 6; ++x) {
            plane[y * size.width + x] = 2.0F;
        }
    }
    const std::size_t centre = 4 * size.width + 4;
    plane[centre] = 1.125F;
    ParameterSet set = enhancement().default_parameters();
    set.set("layers", std::string("median"));
    set.set("smallest_scale", std::int64_t{1});
    set.set("largest_scale", std::int64_t{1});
    set.set("noise_threshold", 0.0);
    set.set("amount", 1.5);
    set.set("shadow_protection", 0.1);
    ExecutionContext context;
    context.composite = true; // the samples above 1 are meant
    const Image result = applied(mono(plane, size), set, context);
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (plane[i] > 1.0F) {
            CHECK(result.plane(0)[i] == plane[i]);
        }
    }
    // The mask shows that nothing is taken there.
    ParameterSet masked = set;
    masked.set("result", std::string("structure_mask"));
    CHECK(applied(mono(plane, size), masked, context).plane(0)[centre] == 0.0F);

    // In colour the pixel stays whole when any of its samples is above 1, so that its colour is
    // kept: only red is above 1 here, and the luminance is below 1.
    Image colour(size.width, size.height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(plane.begin(), plane.end(), colour.plane(c).begin());
    }
    colour.plane(0)[centre] = 1.125F;
    colour.plane(1)[centre] = 0.6F;
    colour.plane(2)[centre] = 0.6F;
    const Image coloured = applied(colour, set, context);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(coloured.plane(c)[centre] == colour.plane(c)[centre]);
    }
}

TEST_CASE("dark_structure_enhancement never brightens and never goes below 0",
          "[dark_structure_enhancement]") {
    for (std::size_t channels : {1U, 2U, 3U, 4U}) {
        CAPTURE(channels);
        Image input = starbench::test::varied_image(83, 61, channels, 9);
        starbench::test::add_special_values(input, 9);
        for (const double amount : {1.0, 4.0}) {
            for (const double protection : {0.0, 0.1}) {
                ParameterSet set = enhancement().default_parameters();
                set.set("amount", amount);
                set.set("shadow_protection", protection);
                set.set("noise_threshold", 0.0);
                set.set("smallest_scale", std::int64_t{1});
                set.set("largest_scale", std::int64_t{32});
                ExecutionContext context;
                context.composite = true; // the varied image is not scaled to 0..1
                const Image result = applied(input, set, context);
                for (std::size_t c = 0; c < channels; ++c) {
                    for (std::size_t i = 0; i < input.plane_size(); ++i) {
                        const float in = input.plane(c)[i];
                        const float out = result.plane(c)[i];
                        if (!std::isfinite(in)) {
                            CHECK(std::bit_cast<std::uint32_t>(out) ==
                                  std::bit_cast<std::uint32_t>(in));
                            continue;
                        }
                        CHECK(out <= in);
                        CHECK(std::isfinite(out));
                        if (channels != 3 && in > 1.0F) {
                            CHECK(out == in);
                        }
                        if (in >= 0.0F) {
                            CHECK(out >= 0.0F);
                        } else {
                            CHECK(std::bit_cast<std::uint32_t>(out) ==
                                  std::bit_cast<std::uint32_t>(in));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("dark_structure_enhancement keeps colours and gives the structure mask",
          "[dark_structure_enhancement]") {
    const PlaneSize size{.width = 96, .height = 80};
    Image input(size.width, size.height, 3);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            const double lane = 1.0 - 0.5 * gaussian(static_cast<double>(y) - 40.0, 5.0);
            const std::size_t i = y * size.width + x;
            input.plane(0)[i] = static_cast<float>(0.6 * lane);
            input.plane(1)[i] = static_cast<float>(0.4 * lane);
            input.plane(2)[i] = static_cast<float>(0.2 * lane);
        }
    }
    const Image result = applied(input, enhancement().default_parameters());
    ParameterSet mask_set = enhancement().default_parameters();
    mask_set.set("result", std::string("structure_mask"));
    const Image mask = applied(input, mask_set);
    double darkest = 1.0;
    for (std::size_t i = 0; i < input.plane_size(); ++i) {
        const double ratio = static_cast<double>(result.plane(0)[i]) / input.plane(0)[i];
        CHECK_THAT(static_cast<double>(result.plane(1)[i]) / input.plane(1)[i],
                   WithinRel(ratio, 1e-6));
        CHECK_THAT(static_cast<double>(result.plane(2)[i]) / input.plane(2)[i],
                   WithinRel(ratio, 1e-6));
        // The mask is the share taken, the same in every channel.
        CHECK_THAT(static_cast<double>(mask.plane(0)[i]), WithinAbs(1.0 - ratio, 1e-6));
        CHECK(mask.plane(1)[i] == mask.plane(0)[i]);
        CHECK(mask.plane(2)[i] == mask.plane(0)[i]);
        CHECK(mask.plane(0)[i] >= 0.0F);
        CHECK(mask.plane(0)[i] < 1.0F);
        darkest = std::min(darkest, ratio);
    }
    // The lane is darkened, the flat parts far from it not.
    CHECK(darkest < 0.85);
    CHECK(mask.plane(0)[5 * size.width + 50] == 0.0F);
    CHECK(result.plane(0)[5 * size.width + 50] == input.plane(0)[5 * size.width + 50]);
}

TEST_CASE("dark_structure_enhancement treats the borders like the middle",
          "[dark_structure_enhancement]") {
    // A lane across the whole image, darkened alike at the borders and in the middle; a flat
    // image stays as it is, bit for bit.
    const PlaneSize size{.width = 120, .height = 90};
    std::vector<float> plane(size.count());
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            plane[y * size.width + x] = static_cast<float>(
                0.5 * (1.0 - 0.4 * gaussian(static_cast<double>(x) - 60.0, 6.0)));
        }
    }
    const Image result = applied(mono(plane, size), enhancement().default_parameters());
    const double middle = result.plane(0)[45 * size.width + 60];
    CHECK(middle < plane[45 * size.width + 60] - 0.02);
    for (std::size_t y : {0U, 1U, 88U, 89U}) {
        CHECK_THAT(static_cast<double>(result.plane(0)[y * size.width + 60]),
                   WithinAbs(middle, 1e-6));
    }

    Image flat(70, 50, 3);
    for (float& sample : flat.samples()) {
        sample = 0.4F;
    }
    CHECK(starbench::test::identical(applied(flat, enhancement().default_parameters()), flat));
}

TEST_CASE("dark_structure_enhancement keeps special values out of the medians",
          "[dark_structure_enhancement]") {
    // A NaN and an infinity in a noisy lane: they keep their values, and the lane around them
    // is darkened as without them, nearly. (Without noise, rows of equal samples make the
    // medians next to a missing sample jump from one row's value to the next.)
    const PlaneSize size{.width = 80, .height = 60};
    std::vector<float> plane = noise_plane(size, 0.0, 0.005, 8);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            plane[y * size.width + x] += static_cast<float>(
                0.5 * (1.0 - 0.4 * gaussian(static_cast<double>(y) - 30.0, 6.0)));
        }
    }
    const Image clean = applied(mono(plane, size), enhancement().default_parameters());
    plane[30 * size.width + 40] = std::numeric_limits<float>::quiet_NaN();
    plane[30 * size.width + 20] = std::numeric_limits<float>::infinity();
    const Image result = applied(mono(plane, size), enhancement().default_parameters());
    CHECK(std::isnan(result.plane(0)[30 * size.width + 40]));
    CHECK(result.plane(0)[30 * size.width + 20] == std::numeric_limits<float>::infinity());
    // Next to a missing sample a median moves by a rank, which on the steep sides of the lane
    // can be a few hundredths; the darkening there changes by up to a quarter (measured: 0.02 of
    // 0.1). Further away the result is that without the special values, nearly.
    double largest_near = 0.0;
    for (std::size_t i = 0; i < plane.size(); ++i) {
        if (!std::isfinite(plane[i])) {
            continue;
        }
        CHECK(std::isfinite(result.plane(0)[i]));
        CHECK(result.plane(0)[i] <= plane[i]);
        const double x = static_cast<double>(i % size.width);
        const double y = static_cast<double>(i / size.width);
        const double away =
            std::min(std::hypot(x - 40.0, y - 30.0), std::hypot(x - 20.0, y - 30.0));
        const double difference = std::abs(static_cast<double>(result.plane(0)[i]) -
                                           static_cast<double>(clean.plane(0)[i]));
        if (away > 8.0) {
            CHECK(difference < 0.005);
        } else {
            largest_near = std::max(largest_near, difference);
        }
    }
    CHECK(largest_near < 0.03);
}

TEST_CASE("dark_structure_enhancement cautions on a linear image", "[dark_structure_enhancement]") {
    const PlaneSize size{.width = 64, .height = 48};
    std::vector<std::string> cautions;
    ExecutionContext context;
    context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
    (void)applied(mono(noise_plane(size, 0.005, 0.001, 4), size),
                  enhancement().default_parameters(), context);
    REQUIRE(cautions.size() == 1);
    CHECK_THAT(cautions[0], ContainsSubstring("looks linear"));
    cautions.clear();
    (void)applied(mono(noise_plane(size, 0.2, 0.01, 4), size), enhancement().default_parameters(),
                  context);
    CHECK(cautions.empty());
}

TEST_CASE("dark_structure_enhancement gives the same result with any number of threads",
          "[dark_structure_enhancement]") {
    const PlaneSize size{.width = 301, .height = 207};
    std::vector<float> plane = noise_plane(size, 0.3, 0.01, 6);
    add_star(plane, size, 100.2, 80.7, 0.7, 3.5);
    Image input(size.width, size.height, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < plane.size(); ++i) {
            input.plane(c)[i] = plane[i] * (1.0F - 0.2F * static_cast<float>(c));
        }
    }
    ParameterSet set = enhancement().default_parameters();
    set.set("largest_scale", std::int64_t{128});
    ExecutionContext one;
    one.thread_limit = 1;
    ExecutionContext many;
    many.thread_limit = 7;
    CHECK(starbench::test::identical(applied(input, set, one), applied(input, set, many)));
}

namespace pinned {

// Results of the code from before the median decompositions moved into
// multiscale/median_wavelet.cpp, kept bit for bit: noise thresholds, samples without a value,
// the marks of bright samples (every median-wavelet case changes where they are all 0), samples
// from 2^-60 to 1e20 with a subnormal one, and both decompositions.

/// A scene built from the bits of std::mt19937 with additions, products and divisions only, so
/// that it is the same on every platform: a sky of 0.1 to 0.2 (or, with extreme, of about 2^-60)
/// with noise of 1% of it, a dark lane, stars of profile peak / (1 + r^2 / w^2)^2 (with extreme,
/// peaks of 1 over the tiny sky, and a sample of 1e20, a subnormal one and 0), and with holes NaN
/// and infinities.
Image pinned_scene(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                   bool holes, bool extreme) {
    std::mt19937 random(seed);
    const auto unit = [&] { return static_cast<double>(random() >> 8) * 0x1p-24; };
    struct Spot {
        double x;
        double y;
        double peak;
        double width;
    };
    std::vector<Spot> stars;
    for (std::size_t i = 0; i < 3 + width * height / 400; ++i) {
        const double x = unit() * static_cast<double>(width);
        const double y = unit() * static_cast<double>(height);
        const double peak = extreme ? 1.0 : 0.1 + 1.2 * unit();
        stars.push_back(Spot{.x = x, .y = y, .peak = peak, .width = 0.8 + 3.0 * unit()});
    }
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const auto fx = static_cast<double>(x);
                const auto fy = static_cast<double>(y);
                double sky = extreme ? 0x1p-60 : 0.1 + 0.1 * fx / static_cast<double>(width);
                const double lane = fx - 0.4 * static_cast<double>(width) - 0.3 * fy;
                sky -= sky * 0.3 / (1.0 + lane * lane / 4.0);
                double value = sky * (1.0 + 0.02 * (unit() - 0.5));
                for (const Spot& star : stars) {
                    const double r2 = (fx - star.x) * (fx - star.x) + (fy - star.y) * (fy - star.y);
                    const double q = 1.0 + r2 / (star.width * star.width);
                    value += star.peak * (1.0 - 0.2 * static_cast<double>(c)) / (q * q);
                }
                image.at(x, y, c) = static_cast<float>(value);
            }
        }
        if (extreme) {
            image.at(3, 3, c) = 1e20F;
            image.at(10, 5, c) = 1e-40F;
            image.at(20, 20, c) = 0.0F;
        }
        if (holes) {
            for (std::size_t i = 5 + 7 * c; i < image.plane_size(); i += 97) {
                image.plane(c)[i] = std::numeric_limits<float>::quiet_NaN();
            }
            for (std::size_t i = 31 + 11 * c; i < image.plane_size(); i += 211) {
                image.plane(c)[i] = (i / 211) % 2 == 0 ? std::numeric_limits<float>::infinity()
                                                       : -std::numeric_limits<float>::infinity();
            }
        }
    }
    return image;
}

/// FNV-1a over the bits of every sample, any NaN counted as one.
std::uint64_t pinned_hash(const Image& image) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const float sample : image.samples()) {
        const std::uint32_t bits =
            std::isnan(sample) ? 0x7FC00000U : std::bit_cast<std::uint32_t>(sample);
        for (int k = 0; k < 4; ++k) {
            hash ^= (bits >> (8 * k)) & 0xFFU;
            hash *= 0x100000001b3ULL;
        }
    }
    return hash;
}

struct PinnedCase {
    const char* name;
    std::size_t width;
    std::size_t height;
    std::size_t channels;
    unsigned seed;
    bool holes;
    bool extreme;
    const char* layers;
    std::int64_t smallest;
    std::int64_t largest;
    double threshold;
    double amount;
    double shadow;
    const char* result;
    std::uint64_t input;
    std::uint64_t output;
};

std::vector<PinnedCase> pinned_cases() {
    return {
        {"stars", 64, 48, 1, 1, false, false, "median_wavelet", 4, 64, 3.0, 1.0, 0.1, "enhanced",
         0x20ad66a52ec6e88aULL, 0xd14ef0598b8a90dfULL},
        {"stars_median", 64, 48, 1, 1, false, false, "median", 4, 64, 3.0, 1.0, 0.1, "enhanced",
         0x20ad66a52ec6e88aULL, 0xecff8e0484422968ULL},
        {"stars_no_threshold", 64, 48, 1, 1, false, false, "median_wavelet", 2, 32, 0.0, 1.0, 0.1,
         "enhanced", 0x20ad66a52ec6e88aULL, 0x5fbae16001f77c66ULL},
        {"stars_mask", 64, 48, 1, 1, false, false, "median_wavelet", 2, 16, 1.0, 1.0, 0.1,
         "structure_mask", 0x20ad66a52ec6e88aULL, 0x3ccea0edb41be117ULL},
        {"stars_strong", 64, 48, 1, 2, false, false, "median_wavelet", 2, 256, 0.5, 5.0, 0.0,
         "enhanced", 0xdcd8f3361d987278ULL, 0x13ca2c00635b967cULL},
        {"holes", 40, 30, 3, 3, true, false, "median_wavelet", 2, 64, 3.0, 1.0, 0.1, "enhanced",
         0x9bbbb648669dec83ULL, 0x4b9b9521d68ae7beULL},
        {"holes_median", 40, 30, 3, 3, true, false, "median", 1, 256, 2.0, 3.0, 0.1, "enhanced",
         0x9bbbb648669dec83ULL, 0x519f6c59350074b4ULL},
        {"extreme", 33, 29, 1, 4, false, true, "median_wavelet", 2, 64, 3.0, 1.0, 0.0, "enhanced",
         0x9c447a3c6c79475fULL, 0xf86fb591180d889eULL},
        {"extreme_median", 33, 29, 1, 4, false, true, "median", 1, 64, 1.0, 1.0, 0.0,
         "structure_mask", 0x9c447a3c6c79475fULL, 0x3af7fcc997314e14ULL},
    };
}

} // namespace pinned

TEST_CASE("dark_structure_enhancement keeps the results it gave before its decompositions moved",
          "[dark_structure_enhancement]") {
    for (const pinned::PinnedCase& pinned : pinned::pinned_cases()) {
        INFO(pinned.name);
        const Image input = pinned::pinned_scene(pinned.width, pinned.height, pinned.channels,
                                                 pinned.seed, pinned.holes, pinned.extreme);
        REQUIRE(pinned::pinned_hash(input) == pinned.input);
        ParameterSet parameters = enhancement().default_parameters();
        parameters.set("layers", std::string(pinned.layers));
        parameters.set("smallest_scale", pinned.smallest);
        parameters.set("largest_scale", pinned.largest);
        parameters.set("noise_threshold", pinned.threshold);
        parameters.set("amount", pinned.amount);
        parameters.set("shadow_protection", pinned.shadow);
        parameters.set("result", std::string(pinned.result));
        CHECK(pinned::pinned_hash(applied(input, parameters, ExecutionContext{})) == pinned.output);
    }
}

namespace study {

using starbench::Image;
using starbench::ParameterSet;

constexpr std::size_t side = 1024;
constexpr double sky = 0.1;
constexpr double sigma = 0.01;

struct Scene {
    std::vector<double> model;          // without noise
    std::vector<double> plain;          // the model without the dark structure (for depths)
    std::vector<std::uint8_t> region_a; // lanes / bays / annuli / everything
    std::vector<std::uint8_t> region_b; // bright parts / edge sky side
};

double gauss(double d, double fwhm) {
    const double s = fwhm / 2.3548;
    return std::exp(-0.5 * d * d / (s * s));
}

Scene galaxy() {
    Scene scene{std::vector<double>(side * side), std::vector<double>(side * side),
                std::vector<std::uint8_t>(side * side), std::vector<std::uint8_t>(side * side)};
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const double dx = static_cast<double>(x) - 512.0;
            const double dy = static_cast<double>(y) - 512.0;
            const double re = std::sqrt(dx * dx + (dy / 0.35) * (dy / 0.35));
            const double r = std::sqrt(dx * dx + dy * dy);
            const double disc = 0.55 * std::exp(-re / 60.0);
            const double bulge = 0.3 * std::exp(-r / 10.0);
            // Two lanes: a narrow one (FWHM 5) and a broad one (FWHM 14).
            const double lane = 1.0 - 0.4 * gauss(dy - 7.0, 5.0) - 0.3 * gauss(dy + 18.0, 14.0);
            const double plain = sky + disc + bulge;
            const double value = sky + disc * lane + bulge;
            const std::size_t i = y * side + x;
            scene.model[i] = value;
            scene.plain[i] = plain;
            const bool inner = std::abs(dx) < 150.0;
            scene.region_a[i] =
                inner && (plain - value) > 0.5 * 0.4 * disc * 1.0 && std::abs(dy - 7.0) < 2.5 ? 1
                : inner && std::abs(dy + 18.0) < 5.0 && (plain - value) > 0.02                ? 2
                                                                                              : 0;
            scene.region_b[i] = r < 12.0 && std::abs(dy - 7.0) > 6.0 && std::abs(dy + 18.0) > 14.0
                                    ? 1
                                : r > 420.0 ? 2
                                            : 0;
        }
    }
    return scene;
}

Scene nebula() {
    Scene scene{std::vector<double>(side * side), std::vector<double>(side * side),
                std::vector<std::uint8_t>(side * side), std::vector<std::uint8_t>(side * side)};
    // Bays: half discs of dark sky reaching into the nebula from the edge at x = 512.
    const std::array<double, 3> bay_y{200.0, 500.0, 800.0};
    const std::array<double, 3> bay_r{6.0, 12.0, 24.0};
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const double fx = static_cast<double>(x);
            const double fy = static_cast<double>(y);
            const double edge = 0.5 * (1.0 + std::tanh((512.0 - fx) / 3.0));
            double bay = 0.0;
            for (std::size_t b = 0; b < 3; ++b) {
                const double d = std::hypot(fx - 512.0, fy - bay_y[b]);
                bay = std::max(bay, 0.5 * (1.0 + std::tanh((bay_r[b] - d) / 2.0)));
            }
            const double nebula = 0.4 * (1.0 + 0.1 * std::sin(fy / 37.0));
            const double plain = sky + nebula * edge;
            const double value = sky + nebula * edge * (1.0 - 0.8 * bay);
            const std::size_t i = y * side + x;
            scene.model[i] = value;
            scene.plain[i] = plain;
            scene.region_a[i] =
                (plain - value) > 0.5 * 0.8 * nebula * edge && (plain - value) > 0.05 ? 1 : 0;
            const bool away = std::abs(fy - 200.0) > 60.0 && std::abs(fy - 500.0) > 60.0 &&
                              std::abs(fy - 800.0) > 60.0 && fy > 60.0 && fy < 964.0;
            scene.region_b[i] = away && fx > 512.0 + 6.0 && fx < 512.0 + 40.0   ? 1
                                : away && fx < 512.0 - 6.0 && fx > 512.0 - 40.0 ? 2
                                                                                : 0;
        }
    }
    return scene;
}

Scene stars() {
    Scene scene{std::vector<double>(side * side, sky), std::vector<double>(side * side, sky),
                std::vector<std::uint8_t>(side * side), std::vector<std::uint8_t>(side * side)};
    std::mt19937 random(7);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    for (std::size_t gy = 0; gy < 10; ++gy) {
        for (std::size_t gx = 0; gx < 10; ++gx) {
            const double cx = 62.0 + 100.0 * static_cast<double>(gx) + unit(random);
            const double cy = 62.0 + 100.0 * static_cast<double>(gy) + unit(random);
            const double fwhm = 2.0 + 5.0 * unit(random);
            // Peaks from 0.05 to 1.4 above the sky; the brightest are flat at 1 (clipped).
            const double peak = 0.05 * std::pow(28.0, unit(random));
            for (long y = static_cast<long>(cy) - 48; y <= static_cast<long>(cy) + 48; ++y) {
                for (long x = static_cast<long>(cx) - 48; x <= static_cast<long>(cx) + 48; ++x) {
                    const double d =
                        std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy);
                    // A Moffat profile, beta 3: wings like a real star.
                    const double alpha = fwhm / (2.0 * std::sqrt(std::pow(2.0, 1.0 / 3.0) - 1.0));
                    const double value = peak * std::pow(1.0 + (d / alpha) * (d / alpha), -3.0);
                    const std::size_t i =
                        static_cast<std::size_t>(y) * side + static_cast<std::size_t>(x);
                    scene.model[i] = std::min(scene.model[i] + value, 1.0);
                    scene.plain[i] = scene.model[i];
                    if (d > 1.5 * fwhm && d < 45.0) {
                        scene.region_a[i] = 1;
                    }
                    if (d < fwhm) {
                        scene.region_b[i] = 1;
                    }
                }
            }
        }
    }
    return scene;
}

Scene flat() {
    Scene scene{std::vector<double>(side * side, 0.15), std::vector<double>(side * side, 0.15),
                std::vector<std::uint8_t>(side * side, 1), std::vector<std::uint8_t>(side * side)};
    return scene;
}

Image noisy(const Scene& scene, unsigned seed, double noise) {
    Image image(side, side, 1);
    std::mt19937 random(seed);
    std::normal_distribution<double> gaussian(0.0, noise);
    const auto plane = image.plane(0);
    for (std::size_t i = 0; i < side * side; ++i) {
        plane[i] = static_cast<float>(scene.model[i] + gaussian(random));
    }
    return image;
}

/// The plain starlet form: L + amount * sum of the negative starlet coefficients of layers first
/// .. last (0-based), at least 0; with garrote and protection when careful.
Image starlet_form(const Image& input, std::size_t first, std::size_t last, double amount,
                   bool careful, double threshold, double protection) {
    const starbench::detail::PlaneSize size{.width = side, .height = side};
    const auto layers = starbench::detail::starlet_decompose(input.plane(0), size, last + 1, {});
    std::vector<double> d(side * side, 0.0);
    for (std::size_t j = first; j <= last; ++j) {
        const auto& w = layers.details[j];
        double t = 0.0;
        if (careful) {
            std::vector<float> copy(w.begin(), w.end());
            const auto bg = starbench::detail::clipped_background(
                copy, 3.0, std::numeric_limits<float>::max(), {});
            t = bg ? threshold * bg->noise : 0.0;
        }
        for (std::size_t i = 0; i < d.size(); ++i) {
            const double v = w[i];
            if (v < -t) {
                d[i] += careful ? -(v - t * t / v) : -v;
            }
        }
    }
    Image output(side, side, 1);
    for (std::size_t i = 0; i < d.size(); ++i) {
        const double l = input.plane(0)[i];
        const double dk = amount * d[i];
        double result = l;
        if (careful) {
            result = l > 0.0 && dk > 0.0 ? l * (l + protection) / (l + protection + dk) : l;
        } else {
            result = std::max(l - dk, 0.0);
            result = std::min(result, l);
        }
        output.plane(0)[i] = static_cast<float>(result);
    }
    return output;
}

struct Row {
    std::string method;
    double lane_narrow = 0, lane_broad = 0, core = 0, galaxy_sky = 0;
    double bays = 0, edge_sky = 0, edge_bright = 0;
    double ring_mean = 0, ring_max = 0, ring_max_clean = 0, star_core = 0;
    double flat_rms = 0, flat_mean = 0, flat_max = 0;
};

double mean_over(const std::vector<double>& values, const std::vector<std::uint8_t>& region,
                 std::uint8_t which) {
    double sum = 0.0;
    std::size_t n = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (region[i] == which) {
            sum += values[i];
            ++n;
        }
    }
    return n == 0 ? 0.0 : sum / static_cast<double>(n);
}

double max_over(const std::vector<double>& values, const std::vector<std::uint8_t>& region,
                std::uint8_t which) {
    double best = 0.0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (region[i] == which) {
            best = std::max(best, values[i]);
        }
    }
    return best;
}

std::vector<double> darkening(const Image& in, const Image& out) {
    std::vector<double> d(side * side);
    for (std::size_t i = 0; i < d.size(); ++i) {
        d[i] = static_cast<double>(in.plane(0)[i]) - static_cast<double>(out.plane(0)[i]);
    }
    return d;
}

} // namespace study

TEST_CASE("dark structure: study", "[.][dark_structure_study]") {
    using namespace study;
    const starbench::Process* process = starbench::find_process("dark_structure_enhancement");
    REQUIRE(process != nullptr);
    const Scene scenes[4] = {galaxy(), nebula(), stars(), flat()};
    // Depths of the lanes and bays in the model.
    std::vector<double> depth_g(side * side);
    std::vector<double> depth_n(side * side);
    for (std::size_t i = 0; i < side * side; ++i) {
        depth_g[i] = scenes[0].plain[i] - scenes[0].model[i];
        depth_n[i] = scenes[1].plain[i] - scenes[1].model[i];
    }
    const double narrow_depth = mean_over(depth_g, scenes[0].region_a, 1);
    const double broad_depth = mean_over(depth_g, scenes[0].region_a, 2);
    const double bay_depth = mean_over(depth_n, scenes[1].region_a, 1);
    std::fflush(stdout);
    std::printf("depths: narrow %.4f broad %.4f bays %.4f\n", narrow_depth, broad_depth, bay_depth);

    struct Method {
        std::string name;
        std::function<Image(const Image&)> run;
    };
    const auto median = [&](double amount, std::int64_t lo, std::int64_t hi, double k, double b,
                            const char* layers = "median") {
        return [=](const Image& in) {
            ParameterSet p = process->default_parameters();
            p.set("layers", std::string(layers));
            p.set("amount", amount);
            p.set("smallest_scale", lo);
            p.set("largest_scale", hi);
            p.set("noise_threshold", k);
            p.set("shadow_protection", b);
            Image out = in;
            process->apply(out, p);
            return out;
        };
    };
    const std::string env = starbench::test::environment("DSE_METHODS");
    const char* mw = "median_wavelet";
    std::vector<Method> methods{
        {"starlet plain 2..64",
         [](const Image& in) { return starlet_form(in, 1, 5, 1.0, false, 0, 0); }},
        {"starlet garrote+prot",
         [](const Image& in) { return starlet_form(in, 1, 5, 1.0, true, 3.0, 0.1); }},
        {"median a1", median(1.0, 4, 64, 3.0, 0.1)},
        {"mw a1 (4..64 k3 b0.1)", median(1.0, 4, 64, 3.0, 0.1, mw)},
        {"mw a1.5", median(1.5, 4, 64, 3.0, 0.1, mw)},
        {"mw a2", median(2.0, 4, 64, 3.0, 0.1, mw)},
        {"mw a1.5 k2", median(1.5, 4, 64, 2.0, 0.1, mw)},
        {"mw a1.5 k4", median(1.5, 4, 64, 4.0, 0.1, mw)},
        {"mw a1.5 b0", median(1.5, 4, 64, 3.0, 0.0, mw)},
        {"mw a1.5 b0.2", median(1.5, 4, 64, 3.0, 0.2, mw)},
        {"mw a1.5 2..64", median(1.5, 2, 64, 3.0, 0.1, mw)},
        {"mw a1.5 8..64", median(1.5, 8, 64, 3.0, 0.1, mw)},
        {"mw a1.5 4..32", median(1.5, 4, 32, 3.0, 0.1, mw)},
        {"mw a1.5 4..128", median(1.5, 4, 128, 3.0, 0.1, mw)},
    };
    std::printf("%-28s %7s %7s %7s %7s | %7s %7s %7s | %7s %7s %7s %7s | %7s %7s %7s\n", "method",
                "narrow", "broad", "core", "gsky", "bays", "edge-s", "edge-b", "ringav", "ringmx",
                "ringcl", "star", "frms", "fmean", "fmax");
    for (const Method& method : methods) {
        Row row;
        const int seeds = 3;
        for (int seed = 1; seed <= seeds; ++seed) {
            const Image g = noisy(scenes[0], static_cast<unsigned>(seed), sigma);
            const auto dg = darkening(g, method.run(g));
            row.lane_narrow += mean_over(dg, scenes[0].region_a, 1) / narrow_depth / seeds;
            row.lane_broad += mean_over(dg, scenes[0].region_a, 2) / broad_depth / seeds;
            std::vector<double> rel(dg.size());
            for (std::size_t i = 0; i < rel.size(); ++i) {
                rel[i] = dg[i] / scenes[0].model[i];
            }
            row.core += mean_over(rel, scenes[0].region_b, 1) / seeds;
            row.galaxy_sky += mean_over(dg, scenes[0].region_b, 2) / sigma / seeds;
            const Image n = noisy(scenes[1], static_cast<unsigned>(seed + 10), sigma);
            const auto dn = darkening(n, method.run(n));
            row.bays += mean_over(dn, scenes[1].region_a, 1) / bay_depth / seeds;
            row.edge_sky += mean_over(dn, scenes[1].region_b, 1) / sigma / seeds;
            row.edge_bright += mean_over(dn, scenes[1].region_b, 2) / sigma / seeds;
            const Image s = noisy(scenes[2], static_cast<unsigned>(seed + 20), sigma);
            const auto ds = darkening(s, method.run(s));
            row.ring_mean += mean_over(ds, scenes[2].region_a, 1) / sigma / seeds;
            row.ring_max = std::max(row.ring_max, max_over(ds, scenes[2].region_a, 1) / sigma);
            std::vector<double> star_rel(ds.size());
            for (std::size_t i = 0; i < ds.size(); ++i) {
                star_rel[i] = ds[i] / scenes[2].model[i];
            }
            row.star_core += mean_over(star_rel, scenes[2].region_b, 1) / seeds;
            const Image f = noisy(scenes[3], static_cast<unsigned>(seed + 30), sigma);
            const auto df = darkening(f, method.run(f));
            double sq = 0.0;
            for (double v : df) {
                sq += v * v;
            }
            row.flat_rms += std::sqrt(sq / static_cast<double>(df.size())) / sigma / seeds;
            row.flat_mean += mean_over(df, scenes[3].region_a, 1) / sigma / seeds;
            row.flat_max = std::max(row.flat_max, max_over(df, scenes[3].region_a, 1) / sigma);
        }
        const Image clean = noisy(scenes[2], 1, 0.0);
        const auto dc = darkening(clean, method.run(clean));
        row.ring_max_clean = max_over(dc, scenes[2].region_a, 1) / sigma;
        std::printf("%-28s %7.3f %7.3f %7.4f %7.4f | %7.3f %7.4f %7.4f | %7.4f %7.3f %7.4f %7.4f | "
                    "%7.4f %7.4f %7.3f\n",
                    method.name.c_str(), row.lane_narrow, row.lane_broad, row.core, row.galaxy_sky,
                    row.bays, row.edge_sky, row.edge_bright, row.ring_mean, row.ring_max,
                    row.ring_max_clean, row.star_core, row.flat_rms, row.flat_mean, row.flat_max);
        std::fflush(stdout);
    }
}

// --- The reduced preview -------------------------------------------------------------------------
//
// The quick pass of a preview (ReducedPreview::scaled) applies the process with its scales divided
// by the stride k (reduced_parameters) to the means of the blocks of k x k pixels of the image.
// What it should show is the exact result as a view shows it at that zoom: the means of the same
// blocks of the exact result. Made-up scenes (lanes, dark spots, stars, a flat noisy field) give
// the difference between the two, in levels of an 8-bit screen.

namespace preview {

using starbench::ParameterSet;

/// The means of the blocks of stride x stride pixels starting at multiples of stride, cut at the
/// edges (as the quick pass makes them; finite samples only here).
Image block_means(const Image& image, std::size_t stride) {
    const std::size_t w = (image.width() + stride - 1) / stride;
    const std::size_t h = (image.height() + stride - 1) / stride;
    Image result(w, h, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t v = 0; v < h; ++v) {
            for (std::size_t u = 0; u < w; ++u) {
                double sum = 0.0;
                std::size_t n = 0;
                for (std::size_t y = v * stride; y < std::min(image.height(), (v + 1) * stride);
                     ++y) {
                    for (std::size_t x = u * stride; x < std::min(image.width(), (u + 1) * stride);
                         ++x) {
                        sum += static_cast<double>(image.at(x, y, c));
                        ++n;
                    }
                }
                result.at(u, v, c) = static_cast<float>(sum / static_cast<double>(n));
            }
        }
    }
    return result;
}

enum class Kind { lanes, spots, stars, noise };

constexpr double noise_sigma = 0.01;

/// A made-up scene of side x side pixels with white noise of noise_sigma.
Image scene(Kind kind, std::size_t side, unsigned seed) {
    std::vector<double> model(side * side, 0.1);
    const double n = static_cast<double>(side);
    std::mt19937 random(seed);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    switch (kind) {
    case Kind::lanes:
        // A broad glow crossed by lanes of FWHM 3 to 24 pixels, at a slant.
        for (std::size_t y = 0; y < side; ++y) {
            for (std::size_t x = 0; x < side; ++x) {
                const double fx = static_cast<double>(x) / n - 0.5;
                const double fy = static_cast<double>(y) / n - 0.5;
                const double glow = 0.5 * std::exp(-(fx * fx + fy * fy) / 0.08);
                const double across =
                    (static_cast<double>(x) * 0.5 + static_cast<double>(y) * 0.866) / n;
                double lane = 1.0;
                const std::array<double, 4> widths{3.0, 6.0, 12.0, 24.0};
                for (std::size_t l = 0; l < widths.size(); ++l) {
                    const double centre = 0.35 + 0.17 * static_cast<double>(l);
                    lane -= 0.4 * gaussian((across - centre) * n, widths[l]);
                }
                model[y * side + x] = 0.1 + glow * lane;
            }
        }
        break;
    case Kind::spots:
        // Dark spots of FWHM 3 to 48 pixels on a sky of 0.3.
        std::fill(model.begin(), model.end(), 0.3);
        for (std::size_t s = 0; s < 40; ++s) {
            const double cx = n * unit(random);
            const double cy = n * unit(random);
            const double fwhm = 3.0 * std::pow(16.0, unit(random));
            for (std::size_t y = 0; y < side; ++y) {
                for (std::size_t x = 0; x < side; ++x) {
                    const double d =
                        std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy);
                    if (d < 3.0 * fwhm) {
                        model[y * side + x] *= 1.0 - 0.5 * gaussian(d, fwhm);
                    }
                }
            }
        }
        break;
    case Kind::stars:
        // Moffat stars of FWHM 2 to 7 pixels and peaks 0.05 to 1.4, clipped at 1.
        for (std::size_t s = 0; s < side * side / 4000; ++s) {
            const double cx = n * unit(random);
            const double cy = n * unit(random);
            const double fwhm = 2.0 + 5.0 * unit(random);
            const double peak = 0.05 * std::pow(28.0, unit(random));
            const double alpha = fwhm / (2.0 * std::sqrt(std::pow(2.0, 1.0 / 3.0) - 1.0));
            for (std::size_t y = 0; y < side; ++y) {
                for (std::size_t x = 0; x < side; ++x) {
                    const double d =
                        std::hypot(static_cast<double>(x) - cx, static_cast<double>(y) - cy);
                    if (d < 48.0) {
                        const double u = d / alpha;
                        model[y * side + x] =
                            std::min(1.0, model[y * side + x] + peak * std::pow(1.0 + u * u, -3.0));
                    }
                }
            }
        }
        break;
    case Kind::noise:
        std::fill(model.begin(), model.end(), 0.15);
        break;
    }
    std::normal_distribution<double> gaussian_noise(0.0, noise_sigma);
    Image image(side, side, 1);
    for (std::size_t i = 0; i < model.size(); ++i) {
        image.plane(0)[i] = static_cast<float>(model[i] + gaussian_noise(random));
    }
    return image;
}

const char* name_of(Kind kind) {
    switch (kind) {
    case Kind::lanes:
        return "lanes";
    case Kind::spots:
        return "spots";
    case Kind::stars:
        return "stars";
    case Kind::noise:
        return "noise";
    }
    return "";
}

/// The quick result against the block means of the exact one.
struct Difference {
    double max_levels = 0.0;    // largest difference away from the border, in levels of 255
    double border_levels = 0.0; // largest difference within two pixels of the border
    double rms_levels = 0.0;    // root mean square difference, in levels
    double darkening = 0.0;     // the quick darkening as a share of the exact one (sums)
    double exact_levels = 0.0;  // largest darkening of the exact result's block means, in levels
};

Difference difference(const Image& input, const ParameterSet& parameters, std::size_t stride,
                      const Image* exact = nullptr) {
    const Process& process = enhancement();
    Image full = input;
    if (exact != nullptr) {
        full = *exact;
    } else {
        process.apply(full, parameters);
    }
    const Image shown = block_means(full, stride);
    Image quick = block_means(input, stride);
    const Image reduced_input = quick;
    process.apply(quick, starbench::reduced_parameters(parameters, static_cast<double>(stride)));
    Difference d;
    double sum = 0.0;
    double quick_sum = 0.0;
    double exact_sum = 0.0;
    for (std::size_t c = 0; c < quick.channels(); ++c) {
        for (std::size_t i = 0; i < quick.plane(c).size(); ++i) {
            const double q = quick.plane(c)[i];
            const double e = shown.plane(c)[i];
            const double in = reduced_input.plane(c)[i];
            const std::size_t u = i % quick.width();
            const std::size_t v = i / quick.width();
            if (u < 2 || v < 2 || u + 2 >= quick.width() || v + 2 >= quick.height()) {
                d.border_levels = std::max(d.border_levels, std::abs(q - e) * 255.0);
            } else {
                d.max_levels = std::max(d.max_levels, std::abs(q - e) * 255.0);
            }
            d.exact_levels = std::max(d.exact_levels, (in - e) * 255.0);
            sum += (q - e) * (q - e);
            quick_sum += in - q;
            exact_sum += in - e;
        }
    }
    d.rms_levels = std::sqrt(sum / static_cast<double>(quick.sample_count())) * 255.0;
    d.darkening = exact_sum > 0.0 ? quick_sum / exact_sum : 1.0;
    return d;
}

/// The noise of each layer of the transform of plane (step 3 at the top of
/// dark_structure_enhancement.cpp), for the first count layers.
std::vector<double> layer_noises(std::span<const float> plane, PlaneSize size, bool hybrid,
                                 std::size_t count) {
    std::vector<double> finer(plane.begin(), plane.end());
    std::vector<double> coarser(plane.size());
    std::vector<double> noises;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t radius = std::size_t{1} << (hybrid ? i + 1 : i);
        starbench::detail::median_scale(finer, size, radius, coarser, std::size_t{1} << 30U, {});
        std::vector<float> layer(plane.size());
        if (hybrid) {
            for (std::size_t k = 0; k < plane.size(); ++k) {
                layer[k] = static_cast<float>(finer[k] - coarser[k]);
            }
            const auto residual = starbench::detail::clipped_background(
                layer, 3.0, std::numeric_limits<float>::max(), {});
            const double limit = residual ? 3.0 * residual->noise : 0.0;
            std::vector<float> kept(plane.size());
            for (std::size_t k = 0; k < plane.size(); ++k) {
                const double m = finer[k] - coarser[k];
                kept[k] = static_cast<float>(std::abs(m) > limit ? finer[k] - m : finer[k]);
            }
            std::vector<float> denominators;
            starbench::detail::smooth_plane(kept, kept, size, starbench::detail::starlet_kernel(i),
                                            {}, denominators, {});
            coarser.assign(kept.begin(), kept.end());
        }
        for (std::size_t k = 0; k < plane.size(); ++k) {
            layer[k] = static_cast<float>(finer[k] - coarser[k]);
        }
        const auto measured = starbench::detail::clipped_background(
            layer, 3.0, std::numeric_limits<float>::max(), {});
        noises.push_back(measured ? measured->noise : 0.0);
        std::swap(finer, coarser);
    }
    return noises;
}

} // namespace preview

TEST_CASE("dark structure: study of the reduced preview", "[.][dark_structure_preview_study]") {
    using namespace preview;
    const std::size_t side = 1024;
    const std::array<Kind, 4> kinds{Kind::lanes, Kind::spots, Kind::stars, Kind::noise};
    struct Setting {
        const char* name;
        const char* layers;
        std::int64_t smallest;
        std::int64_t largest;
        const char* result;
    };
    const std::array<Setting, 5> settings{{
        {"default (mw 4..64)", "median_wavelet", 4, 64, "enhanced"},
        {"median 4..64", "median", 4, 64, "enhanced"},
        {"mw 2..16", "median_wavelet", 2, 16, "enhanced"},
        {"mw 8..128", "median_wavelet", 8, 128, "enhanced"},
        {"mask (mw 4..64)", "median_wavelet", 4, 64, "structure_mask"},
    }};
    // The noise of the layers of a flat noisy field, by their scale in pixels of the image: on
    // the image and on its block means.
    {
        const Image flat = scene(Kind::noise, side, 9);
        const PlaneSize full{side, side};
        for (const bool hybrid : {true, false}) {
            const std::vector<double> reference = layer_noises(flat.plane(0), full, hybrid, 7);
            std::printf("%s layer noise / noise_sigma by scale (px of the image):\n",
                        hybrid ? "median-wavelet" : "median");
            std::printf("  stride 1:");
            for (std::size_t i = 0; i < reference.size(); ++i) {
                std::printf(" %4zu:%.4f", std::size_t{1} << (hybrid ? i + 1 : i),
                            reference[i] / noise_sigma);
            }
            std::printf("\n");
            for (const std::size_t stride : {2U, 4U, 8U}) {
                const Image reduced = block_means(flat, stride);
                const PlaneSize size{reduced.width(), reduced.height()};
                const std::vector<double> noises = layer_noises(reduced.plane(0), size, hybrid, 5);
                std::printf("  stride %zu:", stride);
                for (std::size_t i = 0; i < noises.size(); ++i) {
                    std::printf(" %4zu:%.4f", stride * (std::size_t{1} << (hybrid ? i + 1 : i)),
                                noises[i] / noise_sigma);
                }
                std::printf("\n");
            }
        }
        std::fflush(stdout);
        if (!starbench::test::environment("DSE_NOISE_ONLY").empty()) {
            return;
        }
    }
    std::printf("%-20s %-6s %6s | %8s %8s %8s %8s %8s\n", "setting", "scene", "stride", "border",
                "max lv", "rms lv", "dark", "exact lv");
    for (const Setting& setting : settings) {
        ParameterSet p = enhancement().default_parameters();
        p.set("layers", std::string(setting.layers));
        p.set("smallest_scale", setting.smallest);
        p.set("largest_scale", setting.largest);
        p.set("result", std::string(setting.result));
        for (const Kind kind : kinds) {
            const Image input = scene(kind, side, 5);
            Image exact = input;
            enhancement().apply(exact, p);
            for (const std::size_t stride : {2U, 3U, 4U, 8U}) {
                const Difference d = difference(input, p, stride, &exact);
                std::printf("%-20s %-6s %6zu | %8.2f %8.2f %8.3f %8.3f %8.2f\n", setting.name,
                            name_of(kind), stride, d.border_levels, d.max_levels, d.rms_levels,
                            d.darkening, d.exact_levels);
                std::fflush(stdout);
            }
        }
    }
}

TEST_CASE("dark structure: time of the reduced preview", "[.][dark_structure_preview_time]") {
    using namespace preview;
    // A colour image of 6000 x 4000 with structure at all scales and noise, its block means at
    // the strides of a view that fits it into a window, and the process on them.
    const std::size_t width = 6000;
    const std::size_t height = 4000;
    Image image(width, height, 3);
    std::mt19937 random(3);
    std::normal_distribution<double> gaussian_noise(0.0, noise_sigma);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double fx = static_cast<double>(x);
                const double fy = static_cast<double>(y);
                const double value = 0.2 + 0.1 * std::sin(fx / 97.0) * std::cos(fy / 61.0) +
                                     0.05 * std::sin((fx + fy) / 13.0) +
                                     0.03 * static_cast<double>(c) + gaussian_noise(random);
                image.at(x, y, c) = static_cast<float>(value);
            }
        }
    }
    const ParameterSet parameters = enhancement().default_parameters();
    for (const std::size_t stride : {2U, 3U, 4U, 6U}) {
        const auto start = std::chrono::steady_clock::now();
        Image reduced = block_means(image, stride);
        const auto made = std::chrono::steady_clock::now();
        enhancement().apply(reduced,
                            starbench::reduced_parameters(parameters, static_cast<double>(stride)));
        const auto done = std::chrono::steady_clock::now();
        std::printf("stride %zu (%zu x %zu): block means %.3f s, process %.3f s\n", stride,
                    reduced.width(), reduced.height(),
                    std::chrono::duration<double>(made - start).count(),
                    std::chrono::duration<double>(done - made).count());
        std::fflush(stdout);
    }
    const auto start = std::chrono::steady_clock::now();
    enhancement().apply(image, parameters);
    std::printf("full: %.3f s\n",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
}

TEST_CASE("dark_structure_enhancement is previewed on block means with its scales divided",
          "[dark_structure_enhancement][reduced]") {
    using namespace preview;
    const ParameterSet defaults = enhancement().default_parameters();
    CHECK(starbench::reduced_preview_with(defaults) == starbench::ReducedPreview::scaled);
    // The scales divide by the stride; the rest stays.
    ParameterSet set = defaults;
    set.set("amount", 2.0);
    set.set("noise_threshold", 2.5);
    set.set("shadow_protection", 0.2);
    set.set("result", std::string("structure_mask"));
    const ParameterSet reduced = starbench::reduced_parameters(set, 4.0);
    CHECK(reduced.integer("smallest_scale") == 1);
    CHECK(reduced.integer("largest_scale") == 16);
    CHECK(reduced.real("amount") == 2.0);
    CHECK(reduced.real("noise_threshold") == 2.5);
    CHECK(reduced.real("shadow_protection") == 0.2);
    CHECK(reduced.choice("result") == "structure_mask");
    CHECK(reduced.choice("layers") == "median_wavelet");
    // Scales of 1 and 2 pixels judge single pixels and have no layer on a reduced copy: full.
    for (const std::int64_t smallest : {1, 2, 3, 4, 8}) {
        set.set("smallest_scale", smallest);
        CHECK(starbench::reduced_preview_with(set) ==
              (smallest < 4 ? starbench::ReducedPreview::full : starbench::ReducedPreview::scaled));
    }

    // The quick result against the block means of the exact one, in levels of 255 (the study
    // "[dark_structure_preview_study]" gives the numbers at 1024 x 1024).
    const std::size_t side = 512;
    for (const char* layers : {"median_wavelet", "median"}) {
        ParameterSet p = defaults;
        p.set("layers", std::string(layers));
        for (const Kind kind : {Kind::lanes, Kind::spots, Kind::stars, Kind::noise}) {
            const Image input = scene(kind, side, 11);
            Image exact = input;
            enhancement().apply(exact, p);
            for (const std::size_t stride : {2U, 4U, 8U}) {
                INFO(layers << ", " << name_of(kind) << ", stride " << stride);
                const Difference d = difference(input, p, stride, &exact);
                CHECK(d.rms_levels < 0.5);
                CHECK(d.max_levels < 10.0);
                // At the border, where a star the edge cuts is reflected, up to 24 levels.
                CHECK(d.border_levels < 30.0);
                if (kind == Kind::lanes || kind == Kind::spots) {
                    // The structures are deepened about as much as in the exact result.
                    CHECK(d.exact_levels > 10.0);
                    CHECK(std::abs(d.darkening - 1.0) < 0.2);
                }
            }
        }
    }
}
