// SPDX-License-Identifier: GPL-3.0-or-later

// Faint Stars on known profiles, with and without a stretch, on sky, nebulosity and noise.
// The normal deviates in multiscale_reference.h use the same generator on all platforms.

#include "multiscale_reference.h"
#include "test_support.h"

#include <starbench/faint_stars.h>
#include <starbench/flux_scale.h>
#include <starbench/image.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace {

using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::test::Size;

const Process& process(const char* id = "faint_stars") {
    const auto* found = starbench::find_process(id);
    REQUIRE(found != nullptr);
    return *found;
}

Image lifted(Image image, const ParameterSet& settings = process().default_parameters(),
             const ExecutionContext& context = {}) {
    process().apply(image, settings, context);
    return image;
}

void stretch(Image& image) {
    const Process& curve = process("midtone_stretch");
    auto parameters = curve.default_parameters();
    parameters.set("midtone", 0.1);
    curve.apply(image, parameters);
}

std::vector<double> noise(Size size, unsigned seed, double blur) {
    const auto white = starbench::test::with_noise(std::vector<double>(size.count()), 1.0, seed);
    std::vector<double> z(white.begin(), white.end());
    if (blur > 0) {
        z = starbench::test::separable_convolution(z, size, starbench::test::gaussian_weights(blur),
                                                   {});
        double squares = 0.0;
        for (const double v : z) {
            squares += v * v;
        }
        const double scale = std::sqrt(static_cast<double>(size.count()) / squares);
        for (double& v : z) {
            v *= scale;
        }
    }
    return z;
}

// Stars 32 pixels apart, of standard deviation 1.5 pixels. The white centre of the brightest
// star is flat after saturation. Each column has a single true peak, in sky noise widths.
constexpr std::array heights{0.25, 4.0, 6.0, 8.0, 10.0, 15.0, 30.0, 50.0, 120.0, 2000.0};
constexpr std::size_t pitch = 32;
constexpr std::size_t row_count = 24;
constexpr Size field_size{heights.size() * pitch, row_count* pitch};

double profile(std::size_t x, std::size_t y, double width = 1.5) {
    const double dx = static_cast<double>(x % pitch) - 16.0;
    const double dy = static_cast<double>(y % pitch) - 16.0;
    return std::exp(-(dx * dx + dy * dy) / (2 * width * width));
}

Image field(double blur, bool stretched) {
    const double sky = stretched ? 0.012 : 0.08;
    const double sigma = stretched ? 0.00065 : 0.004;
    Image image(field_size.width, field_size.height, 1);
    const auto z = noise(field_size, 411, blur);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double h = heights.at(x / pitch) * profile(x, y);
            const auto i = y * image.width() + x;
            image.plane(0)[i] = static_cast<float>(std::min(1.0, sky + sigma * (h + z[i])));
        }
    }
    if (stretched) {
        stretch(image);
    }
    return image;
}

// Mean profile through the known centres, on both axes. Measure half width by linear
// interpolation on it, to keep single noise peaks from deciding the width.
using Profile = std::array<double, 6>;

Profile mean_profile(const Image& image, std::size_t column, double sky) {
    Profile mean{};
    const auto x = column * pitch + 16;
    for (std::size_t y = 16; y < image.height(); y += pitch) {
        for (std::size_t d = 0; d < mean.size(); ++d) {
            for (double v : {image.at(x - d, y, 0), image.at(x + d, y, 0), image.at(x, y - d, 0),
                             image.at(x, y + d, 0)}) {
                mean.at(d) += (v - sky) / (4 * row_count);
            }
        }
    }
    return mean;
}

double half_width(const Profile& p) {
    const double half = p[0] * 0.5;
    for (std::size_t i = 1; i < p.size(); ++i) {
        if (p.at(i) < half) {
            return static_cast<double>(i) - (half - p.at(i)) / (p.at(i - 1) - p.at(i));
        }
    }
    FAIL("no half height");
}

bool same(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

using Found = std::shared_ptr<const starbench::FaintStarFindings>;

/// The result of a run with its findings.
std::pair<Image, Found> with_findings(const Image& image, const ParameterSet& parameters) {
    ExecutionContext context;
    Found found;
    context.findings = [&](const std::any& value) { found = std::any_cast<Found>(value); };
    Image result = lifted(image, parameters, context);
    REQUIRE(found);
    return {std::move(result), found};
}

/// The finding at a pixel index, or none.
const starbench::FaintStar* finding(const Found& found, std::size_t index) {
    const auto it = std::find_if(found->stars.begin(), found->stars.end(),
                                 [index](const auto& star) { return star.index == index; });
    return it == found->stars.end() ? nullptr : &*it;
}

TEST_CASE("faint stars: peak, half width, order and bright stars before and after a stretch",
          "[faint_stars]") {
    for (const bool stretched : {false, true}) {
        for (const double blur : {0.0, 0.7}) {
            const auto input = field(blur, stretched);
            const auto result = lifted(input);
            const double sky = stretched ? 0.9 * 0.012 / (0.1 + 0.8 * 0.012) : 0.08;
            double previous = 0.0;
            for (std::size_t j = 0; j < heights.size(); ++j) {
                const double h = heights.at(j);
                CAPTURE(h, blur, stretched);
                const auto before = mean_profile(input, j, sky);
                const auto after = mean_profile(result, j, sky);
                if (j > 0) {
                    CHECK(after[0] > previous);
                }
                previous = after[0];
                if (h >= 4 && h <= 15) {
                    const double gain = after[0] / before[0];
                    const double width = half_width(after) / half_width(before);
                    int detections = 0;
                    for (std::size_t y = 16; y < input.height(); y += pitch) {
                        const auto x = j * pitch + 16;
                        if (result.at(x, y, 0) > input.at(x, y, 0)) {
                            ++detections;
                        }
                    }
                    CAPTURE(gain, width, detections);
                    if (blur == 0 || h >= 8) {
                        CHECK(gain > 1.78);
                        CHECK(gain < 2.12);
                        CHECK(detections >= 22);
                    } else if (h == 6) {
                        CHECK(detections >= 18);
                        CHECK(gain > 1.6);
                    } else {
                        // At four widths many stars are indistinguishable from correlated noise.
                        CHECK(detections < 12);
                    }
                    CHECK(width < 1.04);
                    CHECK(width > 0.94);
                }
                if (h < 1 || h > 100) {
                    // The entire column, including the wings of the bright stars.
                    bool unchanged = true;
                    for (std::size_t y = 0; y < input.height(); ++y) {
                        for (std::size_t x = j * pitch; x < (j + 1) * pitch; ++x) {
                            unchanged &= same(input.at(x, y, 0), result.at(x, y, 0));
                        }
                    }
                    CHECK(unchanged);
                }
            }
            // No dark ring anywhere, including where two windows meet.
            CHECK(std::equal(input.samples().begin(), input.samples().end(),
                             result.samples().begin(),
                             [](float a, float b) { return b >= a && std::isfinite(b); }));
        }
    }
}

TEST_CASE("faint stars: a sequence of clean stars through the limit stays in order",
          "[faint_stars]") {
    Image image(pitch * 10, pitch * 6, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double height = 0.005 * static_cast<double>(1 + x / pitch + 10 * (y / pitch));
            image.at(x, y, 0) = static_cast<float>(height * profile(x, y));
        }
    }
    for (double amount : {1.5, 2.0, 3.0, 4.0}) {
        auto parameters = process().default_parameters();
        parameters.set("amount", amount);
        const double limit = amount == 1.5 ? 0.125 : 0.25;
        parameters.set("limit", limit);
        const Image result = lifted(image, parameters);
        double previous = 0;
        for (std::size_t i = 0; i < 60; ++i) {
            const auto x = (i % 10) * pitch + 16;
            const auto y = (i / 10) * pitch + 16;
            const double before = image.at(x, y, 0);
            const double after = result.at(x, y, 0);
            CAPTURE(amount, before, after, previous);
            CHECK(after > previous);
            if (before >= limit) {
                CHECK(after == before);
            } else {
                CHECK(after < limit);
            }
            if (i == 0) {
                CHECK(std::abs(after / before - amount) < 0.03);
            }
            previous = after;
        }
    }
}

// A false peak is a strictly positive local maximum of the added light, however small.
std::size_t peaks(const Image& change) {
    std::size_t found = 0;
    for (std::size_t y = 1; y + 1 < change.height(); ++y) {
        for (std::size_t x = 1; x + 1 < change.width(); ++x) {
            const float centre = change.at(x, y, 0);
            if (centre <= 0) {
                continue;
            }
            bool maximum = true;
            for (auto v = y - 1; v <= y + 1; ++v) {
                for (auto u = x - 1; u <= x + 1; ++u) {
                    if ((x != u || y != v) && change.at(u, v, 0) >= centre) {
                        maximum = false;
                    }
                }
            }
            if (maximum) {
                ++found;
            }
        }
    }
    return found;
}

TEST_CASE("faint stars: false peaks per megapixel and the noise of empty sky", "[faint_stars]") {
    constexpr Size size{1000, 1000};
    for (const double blur : {0.0, 0.7}) {
        const auto z = noise(size, 291, blur);
        Image sky(size.width, size.height, 1);
        for (std::size_t i = 0; i < size.count(); ++i) {
            sky.plane(0)[i] = static_cast<float>(0.08 + 0.004 * z[i]);
        }
        std::size_t previous = size.count();
        for (const double threshold : {4.0, 5.0, 5.5}) {
            auto parameters = process().default_parameters();
            parameters.set("result", std::string("stars"));
            parameters.set("threshold", threshold);
            const auto change = lifted(sky, parameters);
            const auto count = peaks(change);
            double squares = 0.0;
            double original = 0.0;
            for (std::size_t i = 0; i < size.count(); ++i) {
                const double before = sky.plane(0)[i] - 0.08;
                const double after = before + change.plane(0)[i];
                squares += after * after;
                original += before * before;
            }
            const double ratio = std::sqrt(squares / original);
            CAPTURE(blur, threshold, count, previous, ratio);
            CHECK(ratio < 1.01);
            CHECK(count <= previous);
            CHECK(count <= (threshold == 4 ? 60 : 4));
            if (threshold == 4) {
                CHECK(count > 4);
            }
            previous = count;
        }
    }
}

TEST_CASE("faint stars: structure and level-dependent noise on a nebula", "[faint_stars]") {
    // Smooth emission with ripples and a winding filament. Variance rises with the light
    // before the stretch. Put the same stars on the quiet and bright parts.
    constexpr Size size{512, 512};
    for (double blur : {0.0, 0.7}) {
        const auto z = noise(size, 917, blur);
        Image bare(size.width, size.height, 1);
        Image stars = bare;
        for (std::size_t y = 0; y < size.height; ++y) {
            for (std::size_t x = 0; x < size.width; ++x) {
                const double u = static_cast<double>(x);
                const double v = static_cast<double>(y);
                const double dx = u - 340.0;
                const double dy = v - 220.0;
                const double lane = (u - 250 - 50 * std::sin(v * 0.025)) / 9;
                const double level = 0.012 + 0.030 * std::exp(-(dx * dx + dy * dy) / 11000) +
                                     0.003 * std::sin(0.075 * u) * std::sin(0.08 * v) +
                                     0.01 * std::exp(-lane * lane);
                const double sigma = 0.00055 * std::sqrt(level / 0.012);
                const double base = level + sigma * z[y * size.width + x];
                bare.at(x, y, 0) = static_cast<float>(base);
                stars.at(x, y, 0) = static_cast<float>(base + 0.0055 * profile(x, y));
            }
        }
        stretch(bare);
        stretch(stars);
        const auto result = lifted(stars);
        const auto background = lifted(bare);
        double squares = 0;
        double maximum = 0;
        for (std::size_t i = 0; i < size.count(); ++i) {
            const double delta = background.plane(0)[i] - bare.plane(0)[i];
            squares += delta * delta;
            maximum = std::max(maximum, delta);
        }
        const double rms = std::sqrt(squares / static_cast<double>(size.count()));
        CAPTURE(blur, rms, maximum);
        CHECK(rms < 0.0002);
        CHECK(maximum < 0.015);
        for (const bool bright : {false, true}) {
            int found = 0;
            int total = 0;
            double sum = 0;
            for (std::size_t y = 16; y < size.height; y += pitch) {
                for (std::size_t x = 16; x < size.width; x += pitch) {
                    const double sky = bare.at(x, y, 0);
                    if (bright ? sky < 0.20 : sky > 0.12) {
                        continue;
                    }
                    const double peak = stars.at(x, y, 0);
                    const double added = result.at(x, y, 0) - peak;
                    sum += 1 + added / (peak - sky);
                    if (added > 0) {
                        ++found;
                    }
                    ++total;
                }
            }
            REQUIRE(total > 20);
            const double gain = sum / total;
            CAPTURE(bright, found, total, gain);
            CHECK(found * 2 >= total);
            CHECK(gain > (bright ? 1.25 : 1.70));
            CHECK(gain < 2.2);
        }
    }
}

TEST_CASE("faint stars: a close pair shares the brighter peak, a wider pair separates",
          "[faint_stars]") {
    constexpr Size size{160, 128};
    const auto plane = starbench::test::star_field(
        size, 0.08,
        {{40, 40, 0.6, 1.5}, {44, 40, 0.04, 1.5}, {90, 80, 0.6, 1.5}, {102, 80, 0.04, 1.5}});
    const auto noisy = starbench::test::with_noise(plane, 0.003, 672);
    Image image(size.width, size.height, 1);
    std::copy(noisy.begin(), noisy.end(), image.plane(0).begin());
    const auto result = lifted(image);
    for (std::size_t y = 0; y < size.height; ++y) {
        for (std::size_t x = 0; x < size.width; ++x) {
            if (std::hypot(static_cast<double>(x) - 40, static_cast<double>(y) - 40) <= 6 ||
                std::hypot(static_cast<double>(x) - 90, static_cast<double>(y) - 80) <= 6) {
                CHECK(same(result.at(x, y, 0), image.at(x, y, 0)));
            }
        }
    }
    CHECK(result.at(102, 80, 0) - image.at(102, 80, 0) > 0.03F);
}

TEST_CASE("faint stars: a star keeps its colour above a coloured sky, even at zero brightness",
          "[faint_stars]") {
    constexpr std::array sky{0.06, 0.02, -0.08};
    constexpr std::array red{1.6, 0.9, 0.5};
    constexpr std::array blue{0.5, 0.9, 1.6};
    constexpr Size size{256, 256};
    for (bool stretched : {false, true}) {
        Image input(size.width, size.height, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            const auto z = noise(size, 271 + static_cast<unsigned>(c), 0.0);
            for (std::size_t y = 0; y < size.height; ++y) {
                for (std::size_t x = 0; x < size.width; ++x) {
                    const auto i = y * size.width + x;
                    const double colour = (x < size.width / 2 ? red : blue).at(c);
                    const double signal = 0.04 * profile(x, y) * colour;
                    const double value = stretched ? 0.012 + 0.1 * signal + 0.0005 * z[i]
                                                   : sky.at(c) + signal + 0.004 * z[i];
                    input.plane(c)[i] = static_cast<float>(value);
                }
            }
        }
        if (stretched) {
            stretch(input);
        }
        const auto output = lifted(input);
        for (bool warm : {false, true}) {
            std::array<double, 3> before{};
            std::array<double, 3> after{};
            for (std::size_t y = 16; y < size.height; y += pitch) {
                for (std::size_t x = 16; x < size.width; x += pitch) {
                    if ((x < size.width / 2) != warm) {
                        continue;
                    }
                    for (std::size_t c = 0; c < 3; ++c) {
                        const double base =
                            stretched ? 0.9 * 0.012 / (0.1 + 0.8 * 0.012) : sky.at(c);
                        before.at(c) += input.at(x, y, c) - base;
                        after.at(c) += output.at(x, y, c) - base;
                    }
                }
            }
            for (std::size_t c : {0U, 2U}) {
                const double ratio = (after.at(c) / after[1]) / (before.at(c) / before[1]);
                CAPTURE(stretched, warm, c, ratio);
                CHECK(std::abs(ratio - 1.0) < 0.04);
                CHECK(after.at(c) > 1.7 * before.at(c));
            }
        }
        CHECK(std::equal(input.samples().begin(), input.samples().end(), output.samples().begin(),
                         [](float a, float b) { return b >= a && std::isfinite(b) && b < 0.5F; }));
    }
}

TEST_CASE("faint stars: neutral, missing and out-of-range samples and the added light",
          "[faint_stars]") {
    Image input(96, 96, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 96; ++y) {
            for (std::size_t x = 0; x < 96; ++x) {
                input.at(x, y, c) = static_cast<float>(0.95 + 0.04 * profile(x, y));
            }
        }
    }
    input.at(16, 16, 1) = std::bit_cast<float>(0xFFC00012U);
    input.at(32, 32, 2) = std::numeric_limits<float>::infinity();
    input.at(32, 32, 0) = -std::numeric_limits<float>::infinity();
    input.at(2, 1, 2) = -0.0F;
    auto parameters = process().default_parameters();
    starbench::FluxScale scale;
    scale.channels.resize(3, {21.5, 0.01, 550.0, "test"});
    scale.pixel_scale = 2.0;
    scale.catalogue = "invented";
    starbench::write_flux_scale(input.metadata(), scale);
    REQUIRE(starbench::holds_flux_scale(input.metadata()));
    parameters.set("amount", 1.0);
    CHECK(starbench::keeps_linearity_with(parameters));
    CHECK(starbench::test::identical(lifted(input, parameters), input));
    parameters.set("result", std::string("stars"));
    CHECK_FALSE(starbench::keeps_linearity_with(parameters));
    const auto none = lifted(input, parameters);
    parameters.set("amount", 2.0);
    const auto change = lifted(input, parameters);
    const auto output = lifted(input);
    CHECK_FALSE(starbench::holds_flux_scale(output.metadata()));
    CHECK(output.at(48, 48, 1) > 1.0F);
    CHECK(same(output.at(16, 16, 0), input.at(16, 16, 0)));
    double error = 0;
    for (std::size_t i = 0; i < input.sample_count(); ++i) {
        const float value = input.samples()[i];
        if (!std::isfinite(value)) {
            CHECK(same(output.samples()[i], value));
            CHECK(same(change.samples()[i], value));
            CHECK(same(none.samples()[i], value));
        } else {
            const double difference = static_cast<double>(output.samples()[i]) - value;
            const double residual = std::abs(difference - change.samples()[i]);
            if (!std::isfinite(residual) || none.samples()[i] != 0.0F) {
                CAPTURE(i, residual, none.samples()[i]);
                FAIL("non-finite change or non-zero light at Amount 1");
            }
            error = std::max(error, residual);
        }
    }
    CHECK(error < 1e-7);
}

TEST_CASE("faint stars: the model rejects a broad peak and keeps a compact one", "[faint_stars]") {
    Image image(128, 128, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            const double width = x < 64 ? 1.5 : 4.0;
            image.at(x, y, 0) = static_cast<float>(0.08 + 0.04 * profile(x, y, width));
        }
    }
    const auto result = lifted(image);
    CHECK(result.at(48, 48, 0) > 0.15F);
    CHECK(same(result.at(80, 48, 0), image.at(80, 48, 0)));
}

TEST_CASE("faint stars: manual choices refer to measured stars on this image grid",
          "[faint_stars]") {
    using State = starbench::FaintStar::State;
    using Edit = starbench::FaintStarEdit;
    const auto input = field(0.0, false);
    auto parameters = process().default_parameters();
    parameters.set("threshold", 12.0);
    ExecutionContext context;
    std::shared_ptr<const starbench::FaintStarFindings> found;
    context.findings = [&](const std::any& value) {
        found = std::any_cast<decltype(found)>(value);
    };
    const auto automatic = lifted(input, parameters, context);
    REQUIRE(found);
    CHECK(found->width == input.width());
    CHECK(found->height == input.height());
    CHECK(starbench::test::identical(automatic, lifted(input, parameters)));
    const auto choose = [&](State state) {
        const auto it = std::find_if(found->stars.begin(), found->stars.end(),
                                     [state](auto& star) { return star.state == state; });
        REQUIRE(it != found->stars.end());
        return *it;
    };
    const auto protect = choose(State::lifted);
    const auto add = choose(State::candidate);
    const auto bright = choose(State::above_limit);
    CHECK(protect.gain > 1);
    CHECK(protect.fwhm > 0);
    CHECK(protect.eccentricity >= 0);
    CHECK(protect.eccentricity <= 1);
    CHECK(bright.height >= parameters.real("limit"));
    CHECK(bright.gain == 1);
    starbench::FaintStarEdits edits{
        {protect.index, Edit::exclude}, {add.index, Edit::add}, {bright.index, Edit::add}};
    const auto set_edits = [&] {
        parameters.set("star_edits",
                       starbench::faint_star_edits(input.width(), input.height(), edits));
    };
    set_edits();
    const auto result = lifted(input, parameters, context);
    CHECK(found->edits == edits);
    CHECK(choose(State::excluded).index == protect.index);
    CHECK(choose(State::added).index == add.index);
    CHECK(choose(State::added).gain > 1);
    CHECK(same(result.samples()[protect.index], input.samples()[protect.index]));
    CHECK(same(result.samples()[bright.index], input.samples()[bright.index]));
    CHECK(result.samples()[add.index] > automatic.samples()[add.index]);
    CHECK(starbench::test::identical(result, lifted(input, parameters)));
    edits[add.index] = Edit::exclude_added;
    set_edits();
    const auto protected_again = lifted(input, parameters, context);
    CHECK(same(protected_again.samples()[add.index], input.samples()[add.index]));
    CHECK(found->edits == edits);
    CHECK(process().check_for(parameters, {input.height(), input.width(), 1}));
    for (const auto* invalid : {"0x1:-0", "16x8:-128", "16x8:+7,-7", "16x8:3", "16x8:+1,",
                                "16x8:", "16x8:--1", "18446744073709551615x2:+1"}) {
        parameters.set("star_edits", std::string(invalid));
        CHECK(process().check(parameters));
        CHECK(process().check_for(parameters, {input.width(), input.height(), 1}));
    }
}

TEST_CASE("faint stars: manual additions cannot create a source on empty sky or a broad knot",
          "[faint_stars]") {
    Image image(128, 128, 1);
    for (std::size_t y = 0; y < image.height(); ++y) {
        for (std::size_t x = 0; x < image.width(); ++x) {
            image.at(x, y, 0) = static_cast<float>(0.08 + 0.04 * profile(x, y, 4));
        }
    }
    auto parameters = process().default_parameters();
    parameters.set("star_edits", std::string("128x128:+6192,+0,+8256"));
    CHECK(starbench::test::identical(lifted(image, parameters), lifted(image)));
}

TEST_CASE("faint stars: whole plane, full preview, threads, progress and cancellation",
          "[faint_stars]") {
    const auto& declaration = process().declaration();
    CHECK(declaration.label == "Faint Stars");
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.stretches);
    CHECK_FALSE(declaration.gpu);
    CHECK(declaration.keeps_size);
    const auto settings = process().default_parameters();
    CHECK_FALSE(starbench::keeps_linearity_with(settings));
    CHECK(starbench::reduced_preview_with(settings) == starbench::ReducedPreview::full);
    CHECK(settings.real("amount") == 2.0);
    CHECK(settings.real("limit") == 0.25);
    CHECK(settings.real("threshold") == 5.0);
    REQUIRE(declaration.find_parameter("threshold") != nullptr);
    CHECK(declaration.find_parameter("threshold")->advanced);
    const auto input = field(0.0, true);
    ExecutionContext one;
    one.thread_limit = 1;
    // The process runs on the CPU only and has no tiles of its own: threads are what may vary.
    ExecutionContext many;
    many.thread_limit = 4;
    std::vector<double> fractions;
    many.progress = [&](double f) { fractions.push_back(f); };
    CHECK(starbench::test::identical(lifted(input, settings, one), lifted(input, settings, many)));
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);
    // The scan of the centres reports its rows.
    CHECK(std::count_if(fractions.begin(), fractions.end(),
                        [](double f) { return f > 0.92 && f < 0.96; }) > 100);
    std::atomic<bool> stop{false};
    many.cancel = &stop;
    many.progress = [&](double f) {
        if (f > 0.4)
            stop = true;
    };
    Image copy = input;
    CHECK_THROWS_AS(process().apply(copy, settings, many), starbench::ProcessCancelled);
    CHECK(starbench::test::identical(copy, input));
}

// A grid of features on a sky of 0.1 with white noise of 0.002, 64 pixels apart.
constexpr Size grid_size{512, 512};
constexpr double grid_sky = 0.1;
constexpr double grid_noise = 0.002;

// With noise blurred by a Gaussian of the width, scaled back to grid_noise.
Image grid_sky_image(unsigned seed, double blur = 0.0) {
    Image image(grid_size.width, grid_size.height, 1);
    if (blur > 0.0) {
        const auto z = noise(grid_size, seed, blur);
        for (std::size_t i = 0; i < grid_size.count(); ++i) {
            image.plane(0)[i] = static_cast<float>(grid_sky + grid_noise * z[i]);
        }
        return image;
    }
    const auto z = starbench::test::with_noise(std::vector<double>(grid_size.count(), grid_sky),
                                               grid_noise, seed);
    std::copy(z.begin(), z.end(), image.plane(0).begin());
    return image;
}

TEST_CASE("faint stars: hot pixels, pairs and short lines are not lifted, narrow stars are",
          "[faint_stars]") {
    using Pixels = std::vector<std::array<int, 2>>;
    const std::vector<std::pair<const char*, Pixels>> defects{
        {"single", {{0, 0}}},
        {"pair", {{0, 0}, {1, 0}}},
        {"diagonal pair", {{0, 0}, {1, 1}}},
        {"line of three", {{-1, 0}, {0, 0}, {1, 0}}}};
    // On white noise and on noise blurred by Gaussians up to 1 pixel, whose neighbours share
    // fluctuations that can put light on all six neighbours of a defect at once. The fields of
    // seeds 4 to 7; in that of seed 4 the noise about (288, 96) adds to a pair, a diagonal pair or
    // a line of three of 15 noise widths what passes as a star, more so on blurred noise. Over
    // seeds 1 to 20 no other defect of 15 noise widths took half a noise width.
    std::array<std::size_t, 4> faint_count{};
    std::array<double, 4> faint_largest{};
    const std::array blurs{0.0, 0.5, 0.7, 1.0};
    for (std::size_t b = 0; b < blurs.size(); ++b) {
        const double blur = blurs.at(b);
        for (const unsigned seed : {4U, 5U, 6U, 7U}) {
            for (const auto& [name, pixels] : defects) {
                for (const double height : {10.0, 15.0, 25.0, 100.0}) {
                    Image input = grid_sky_image(seed, blur);
                    for (std::size_t k = 0; k < 64; ++k) {
                        for (const auto& [dx, dy] : pixels) {
                            const auto x =
                                static_cast<std::size_t>(static_cast<int>(k % 8 * 64 + 32) + dx);
                            const auto y =
                                static_cast<std::size_t>(static_cast<int>(k / 8 * 64 + 32) + dy);
                            input.at(x, y, 0) += static_cast<float>(height * grid_noise);
                        }
                    }
                    const Image result = lifted(input);
                    for (std::size_t k = 0; k < 64; ++k) {
                        // The largest change within 3 pixels of the defect, in noise widths.
                        const std::size_t cx = k % 8 * 64 + 32;
                        const std::size_t cy = k / 8 * 64 + 32;
                        double largest = 0.0;
                        for (std::size_t y = cy - 3; y <= cy + 3; ++y) {
                            for (std::size_t x = cx - 3; x <= cx + 3; ++x) {
                                largest =
                                    std::max(largest, static_cast<double>(result.at(x, y, 0)) -
                                                          input.at(x, y, 0));
                            }
                        }
                        largest /= grid_noise;
                        CAPTURE(blur, seed, name, height, cx, cy, largest);
                        if (height >= 25.0) {
                            CHECK(largest < 0.01);
                        } else if (height == 15.0) {
                            const bool lump = seed == 4 && cx == 288 && cy == 96;
                            CHECK(largest < (lump ? 5.0 : blur == 0.0 ? 0.01 : 0.5));
                        } else {
                            // At ten noise widths a defect is not told apart from a star every
                            // time.
                            faint_count.at(b) += largest > 0.5 ? 1 : 0;
                            faint_largest.at(b) = std::max(faint_largest.at(b), largest);
                        }
                    }
                }
            }
        }
    }
    // Of the 1024 defects of 10 noise widths for each blur (768 pairs, diagonal pairs and lines
    // of three), seen: 3, 7, 10 and 5 over half a noise width, up to 3.2, 11.2, 11.3 and 8.2.
    CAPTURE(faint_count, faint_largest);
    CHECK(faint_count[0] <= 3);
    CHECK(faint_count[1] <= 7);
    CHECK(faint_count[2] <= 10);
    CHECK(faint_count[3] <= 5);
    CHECK(faint_largest[0] < 5.0);
    CHECK(*std::max_element(faint_largest.begin(), faint_largest.end()) < 12.0);
    // Stars of 15 noise widths against what they gained over the sky ring alone, before shared
    // noise was allowed for. Over the fields of seeds 1 to 12 and the four blurs, those of
    // Gaussian width 0.8 pixels and more gained the same, those of 0.7 between 0.7 per cent more
    // and 1.2 per cent less, those of 0.6 between 0.2 and 9 per cent less. Here the field of
    // seed 11.
    for (const double blur : {0.0, 0.5, 0.7, 1.0}) {
        for (const double width : {0.6, 0.7, 0.8, 1.0, 1.5}) {
            Image input = grid_sky_image(11, blur);
            std::vector<starbench::test::Star> stars;
            for (std::size_t k = 0; k < 64; ++k) {
                const double cx =
                    static_cast<double>(k % 8 * 64 + 32) + 0.25 * static_cast<double>(k % 3);
                const double cy =
                    static_cast<double>(k / 8 * 64 + 32) + 0.2 * static_cast<double>(k % 4);
                stars.push_back({cx, cy, 15.0 * grid_noise, width});
            }
            const auto light = starbench::test::star_field(grid_size, 0.0, stars);
            for (std::size_t i = 0; i < light.size(); ++i) {
                input.plane(0)[i] += static_cast<float>(light[i]);
            }
            const Image result = lifted(input);
            double before = 0.0;
            double after = 0.0;
            for (const auto& star : stars) {
                for (std::size_t y = static_cast<std::size_t>(star.y) - 2;
                     y <= static_cast<std::size_t>(star.y) + 2; ++y) {
                    for (std::size_t x = static_cast<std::size_t>(star.x) - 2;
                         x <= static_cast<std::size_t>(star.x) + 2; ++x) {
                        if (std::hypot(static_cast<double>(x) - star.x,
                                       static_cast<double>(y) - star.y) <= 1.5) {
                            before += input.at(x, y, 0) - grid_sky;
                            after += result.at(x, y, 0) - grid_sky;
                        }
                    }
                }
            }
            const double gain = after / before;
            CAPTURE(blur, width, gain);
            // Over the sky ring alone in this field: 1.90 to 1.92 at width 0.7 up to a blur of
            // 0.7, 1.67 at a blur of 1.
            const double least = width < 0.65    ? 1.1
                                 : width >= 0.75 ? 1.85
                                 : blur < 0.6    ? 1.85
                                 : blur < 0.8    ? 1.80
                                                 : 1.62;
            CHECK(gain > least);
            CHECK(gain < 2.0);
        }
    }
}

/// Stars integrated over the pixels, of equal light, centred on a pixel, between two pixels or
/// between four: the gain of their light in the 8 x 8 pixels about them.
double sharp_gain(double width, double x_offset, double y_offset) {
    constexpr double flux = 0.05;
    const auto share = [width](double from, double to) {
        return 0.5 * (std::erf(to / (std::sqrt(2.0) * width)) -
                      std::erf(from / (std::sqrt(2.0) * width)));
    };
    Image input = grid_sky_image(13);
    for (float& v : input.plane(0)) {
        v = static_cast<float>(grid_sky + (v - grid_sky) * 0.1); // noise 0.0002
    }
    std::vector<double> light(grid_size.count(), 0.0);
    for (std::size_t k = 0; k < 64; ++k) {
        const double cx = static_cast<double>(k % 8 * 64 + 32) + x_offset;
        const double cy = static_cast<double>(k / 8 * 64 + 32) + y_offset;
        for (std::size_t y = k / 8 * 64 + 24; y < k / 8 * 64 + 41; ++y) {
            for (std::size_t x = k % 8 * 64 + 24; x < k % 8 * 64 + 41; ++x) {
                const double u = static_cast<double>(x) - cx;
                const double v = static_cast<double>(y) - cy;
                light[y * grid_size.width + x] =
                    flux * share(u - 0.5, u + 0.5) * share(v - 0.5, v + 0.5);
                input.at(x, y, 0) += static_cast<float>(light[y * grid_size.width + x]);
            }
        }
    }
    const Image result = lifted(input);
    double before = 0.0;
    double after = 0.0;
    for (std::size_t k = 0; k < 64; ++k) {
        for (std::size_t y = k / 8 * 64 + 29; y < k / 8 * 64 + 37; ++y) {
            for (std::size_t x = k % 8 * 64 + 29; x < k % 8 * 64 + 37; ++x) {
                before += light[y * grid_size.width + x];
                after += light[y * grid_size.width + x] + result.at(x, y, 0) - input.at(x, y, 0);
            }
        }
    }
    return after / before;
}

TEST_CASE("faint stars: very sharp stars gain by where their centre falls in the pixel",
          "[faint_stars]") {
    // Not a promise but how it is: a star whose light sits in one or two pixels without wings
    // cannot be told from a hot pixel or a pair of them. Equal light far above the noise (a total
    // of 0.05 on noise of 0.0002); the gains of the light for widths 0.4 to 1.0 are
    //     centred on a pixel  1.00 1.36 2.05 2.06 2.05 2.06 2.06
    //     between two         1.00 1.74 2.06 2.07 2.07 2.07 2.06
    //     between four        2.07 2.07 2.07 2.08 2.08 2.07 2.07
    for (int step = 0; step <= 6; ++step) {
        const double width = 0.4 + 0.1 * step;
        const double centre = sharp_gain(width, 0.0, 0.0);
        const double two = sharp_gain(width, 0.5, 0.0);
        const double four = sharp_gain(width, 0.5, 0.5);
        CAPTURE(width, centre, two, four);
        CHECK(four > 1.95);
        if (step == 0) {
            CHECK(centre < 1.02);
            CHECK(two < 1.02);
        } else if (step == 1) {
            CHECK(centre > 1.2);
            CHECK(centre < 1.6);
            CHECK(two > 1.55);
            CHECK(two < 1.95);
        } else {
            CHECK(centre > 1.95);
            CHECK(two > 1.95);
        }
        for (const double gain : {centre, two, four}) {
            CHECK(gain < 2.1);
        }
    }
}

/// The peak gain, the gain of the light within 3 widths and the ratio of the half widths
/// (mean profile along the axes, as mean_profile measures it) of 16 stars of the width centred
/// on pixels, from the light added to them and their noiseless profile.
struct Broad {
    double peak;
    double flux;
    double width;
};

Broad broad_stars(double width, double amount, double noise_width, unsigned seed = 21) {
    constexpr std::size_t spacing = 64;
    constexpr Size size{4 * spacing, 4 * spacing};
    std::vector<starbench::test::Star> stars;
    for (std::size_t k = 0; k < 16; ++k) {
        stars.push_back({static_cast<double>(k % 4 * spacing + 32),
                         static_cast<double>(k / 4 * spacing + 32), 0.02, width});
    }
    const auto truth = starbench::test::star_field(size, 0.0, stars);
    const auto noisy =
        starbench::test::with_noise(std::vector<double>(size.count(), grid_sky), noise_width, seed);
    Image input(size.width, size.height, 1);
    for (std::size_t i = 0; i < size.count(); ++i) {
        input.plane(0)[i] = static_cast<float>(noisy[i] + truth[i]);
    }
    auto parameters = process().default_parameters();
    parameters.set("amount", amount);
    const Image result = lifted(input, parameters);
    const auto added = [&](std::size_t x, std::size_t y) {
        return static_cast<double>(result.at(x, y, 0)) - input.at(x, y, 0);
    };
    double peak = 0.0;
    double flux_before = 0.0;
    double flux_after = 0.0;
    std::array<double, 12> before{};
    std::array<double, 12> after{};
    for (const auto& star : stars) {
        const auto cx = static_cast<std::size_t>(star.x);
        const auto cy = static_cast<std::size_t>(star.y);
        peak += (0.02 + added(cx, cy)) / 0.02 / 16.0;
        for (std::size_t y = cy - 12; y <= cy + 12; ++y) {
            for (std::size_t x = cx - 12; x <= cx + 12; ++x) {
                if (std::hypot(static_cast<double>(x) - star.x, static_cast<double>(y) - star.y) <=
                    3.0 * width) {
                    flux_before += truth[y * size.width + x];
                    flux_after += truth[y * size.width + x] + added(x, y);
                }
            }
        }
        for (std::size_t d = 0; d < before.size(); ++d) {
            for (const auto& [x, y] : {std::array{cx - d, cy}, std::array{cx + d, cy},
                                       std::array{cx, cy - d}, std::array{cx, cy + d}}) {
                before.at(d) += truth[y * size.width + x];
                after.at(d) += truth[y * size.width + x] + added(x, y);
            }
        }
    }
    const auto half = [](const std::array<double, 12>& p) {
        for (std::size_t i = 1; i < p.size(); ++i) {
            if (p.at(i) < 0.5 * p[0]) {
                return static_cast<double>(i) - (0.5 * p[0] - p.at(i)) / (p.at(i - 1) - p.at(i));
            }
        }
        return 0.0;
    };
    return {peak, flux_after / flux_before, half(after) / half(before)};
}

TEST_CASE("faint stars: the window follows broader stars, which keep their shape",
          "[faint_stars]") {
    // Over three noise fields. The flux within 3 widths gains as the peak does within 4 per cent
    // (3.4 at most seen, at width 1 and Amount 4); the half width changes by at most 3 per cent at
    // Amount 2 and 4.5 at Amount 4 (seen: 2.6 and 3.9, at width 1.75).
    double flux = 0.0;
    std::array<double, 2> width_change{};
    for (const unsigned seed : {21U, 5U, 9U}) {
        for (const double amount : {2.0, 4.0}) {
            for (double width = 1.0; width <= 2.26; width += 0.25) {
                const Broad star = broad_stars(width, amount, 0.0005, seed);
                CAPTURE(seed, amount, width, star.peak, star.flux, star.width);
                CHECK(star.peak > (amount == 2.0 ? 1.95 : 3.75));
                flux = std::max(flux, std::abs(star.flux / star.peak - 1.0));
                auto& change = width_change.at(amount == 2.0 ? 0 : 1);
                change = std::max(change, std::abs(star.width - 1.0));
            }
        }
    }
    CAPTURE(flux, width_change[0], width_change[1]);
    CHECK(flux < 0.04);
    CHECK(width_change[0] < 0.03);
    CHECK(width_change[1] < 0.045);
    // Broader stars fade out of the lift through the shoulder check.
    double previous = 2.0;
    for (const double width : {2.25, 2.5, 2.75, 3.0}) {
        const Broad star = broad_stars(width, 2.0, 0.0005);
        CAPTURE(width, star.peak);
        CHECK(star.peak <= previous);
        previous = star.peak;
    }
    CHECK(previous < 1.01);
}

/// Stars on 96 x 64 samples of a sky of 0.1 with white noise.
Image small_field(const std::vector<starbench::test::Star>& stars, double sigma, unsigned seed) {
    constexpr Size size{96, 64};
    const auto noisy = starbench::test::with_noise(
        starbench::test::star_field(size, grid_sky, stars), sigma, seed);
    Image image(size.width, size.height, 1);
    std::copy(noisy.begin(), noisy.end(), image.plane(0).begin());
    return image;
}

/// A bright star at (30, 32) and a faint one of height 0.03 the separation to its right, on a sky
/// of 0.1 with white noise of 0.002.
Image neighbours(double bright, double bright_width, double faint_width, double separation,
                 unsigned seed) {
    constexpr Size size{96, 64};
    const auto plane = starbench::test::star_field(
        size, grid_sky, {{30, 32, bright, bright_width}, {30 + separation, 32, 0.03, faint_width}});
    const auto noisy = starbench::test::with_noise(plane, 0.002, seed);
    Image image(size.width, size.height, 1);
    std::copy(noisy.begin(), noisy.end(), image.plane(0).begin());
    return image;
}

TEST_CASE("faint stars: a bright neighbour's side is left alone, the faint star is lifted",
          "[faint_stars]") {
    double largest_excess = 0.0;
    std::size_t due = 0;
    for (const double bright : {0.3, 0.6, 0.85}) {
        for (const double bright_width : {1.5, 2.0, 3.0}) {
            for (const double faint_width : {1.5, 2.0, 2.25}) {
                for (int step = 6; step <= 16; ++step) {
                    const auto separation = static_cast<double>(step);
                    // The bright star's light on the nearest sample of the faint star's sky ring.
                    // From the faint star's height on, the ring's sector towards the bright star
                    // stands so high that the faint star reads as part of a slope and need not
                    // be lifted: close stars can count as one.
                    const double ring = bright * std::exp(-(separation - 5) * (separation - 5) /
                                                          (2 * bright_width * bright_width));
                    for (const unsigned seed : {7U, 8U, 9U, 10U}) {
                        const Image image =
                            neighbours(bright, bright_width, faint_width, separation, seed);
                        const Image result = lifted(image);
                        // Nothing is added where a sample lies as near the bright star as the
                        // faint one and more than 2 pixels from the faint one. Elsewhere at most
                        // the faint star's own light is added.
                        bool kept = true;
                        double excess = 0.0;
                        for (std::size_t y = 0; y < image.height(); ++y) {
                            for (std::size_t x = 0; x < image.width(); ++x) {
                                const double u = static_cast<double>(x);
                                const double v = static_cast<double>(y);
                                const double near = std::hypot(u - 30, v - 32);
                                const double own = std::hypot(u - 30 - separation, v - 32);
                                const double added = result.at(x, y, 0) - image.at(x, y, 0);
                                if (near <= own && own > 2) {
                                    kept &= same(result.at(x, y, 0), image.at(x, y, 0));
                                }
                                if (own > 5) {
                                    const double light =
                                        0.03 *
                                        std::exp(-own * own / (2.0 * faint_width * faint_width));
                                    excess = std::max(excess, added - light);
                                }
                            }
                        }
                        const auto centre = static_cast<std::size_t>(30 + step);
                        const double lift = result.at(centre, 32, 0) - image.at(centre, 32, 0);
                        CAPTURE(bright, bright_width, faint_width, separation, seed, ring, lift,
                                excess);
                        CHECK(kept);
                        largest_excess = std::max(largest_excess, excess);
                        if (ring < 0.03) {
                            ++due;
                            CHECK(lift > 0.5 * 0.03);
                        }
                    }
                }
            }
        }
    }
    // The excess comes from the faint star's own window on its far side, where its model holds
    // some noise: up to 0.92 noise widths seen over other fields.
    CAPTURE(largest_excess, due);
    CHECK(largest_excess < 1.25 * 0.002);
    CHECK(due > 500);
}

Image with_setting(const Image& image, const char* name, double value) {
    auto parameters = process().default_parameters();
    parameters.set(name, value);
    return lifted(image, parameters);
}

/// The largest change of any sample between two results.
double difference(const Image& first, const Image& second) {
    double change = 0.0;
    for (std::size_t i = 0; i < first.sample_count(); ++i) {
        change = std::max(change,
                          std::abs(static_cast<double>(first.samples()[i]) - second.samples()[i]));
    }
    return change;
}

/// Halves the interval of a setting twenty times towards the half that changes most: a jump stays,
/// a continuous change shrinks with the interval.
double change_at_a_point(const Image& image, const char* name, double a, double b) {
    Image left = with_setting(image, name, a);
    Image right = with_setting(image, name, b);
    for (int k = 0; k < 20; ++k) {
        Image middle = with_setting(image, name, 0.5 * (a + b));
        if (difference(left, middle) >= difference(middle, right)) {
            b = 0.5 * (a + b);
            right = std::move(middle);
        } else {
            a = 0.5 * (a + b);
            left = std::move(middle);
        }
    }
    return difference(left, right);
}

TEST_CASE("faint stars: the result is continuous in Limit, Amount and Detection threshold",
          "[faint_stars]") {
    // A star of 0.06 next to one of 0.02. Where Limit crosses the brighter star's height, that
    // star stops gaining but keeps its share of the weights, so the light added to its neighbour
    // does not jump (it jumped by up to 0.0026 before). The fields are those of widths 1.5 and 2
    // and separations 6 to 12 in which the brighter star's window shares samples with the
    // fainter star's; at 6 (and 7 for width 2) the fainter is not found, from 10 (12) the windows
    // meet on no sample.
    for (const auto& [width, separation] :
         {std::pair{1.5, 7}, std::pair{1.5, 8}, std::pair{1.5, 9}, std::pair{2.0, 8},
          std::pair{2.0, 9}, std::pair{2.0, 10}, std::pair{2.0, 11}}) {
        const auto faint = static_cast<std::size_t>(30 + separation);
        const Image image =
            small_field({{30, 32, 0.06, width}, {30.0 + separation, 32, 0.02, width}}, 0.0005, 7);
        // The windows share samples: with Limit at twice the brighter star's height both gain,
        // and on a shared sample the gains blend, so the light added there changes with Amount
        // otherwise than at the fainter star's centre.
        const auto found = with_findings(image, process().default_parameters()).second;
        const auto* bright = finding(found, 32 * 96 + 30);
        REQUIRE(bright != nullptr);
        const double height = bright->height;
        auto parameters = process().default_parameters();
        parameters.set("result", std::string("stars"));
        parameters.set("limit", 2.0 * height);
        const Image doubled = lifted(image, parameters);
        parameters.set("amount", 4.0);
        const Image more = lifted(image, parameters);
        REQUIRE(more.at(faint, 32, 0) > 0.0F);
        const double ratio = doubled.at(faint, 32, 0) / more.at(faint, 32, 0);
        double shared = 0.0;
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 31 + static_cast<std::size_t>(separation) / 2; x < image.width();
                 ++x) {
                if (more.at(x, y, 0) > 1e-5F) {
                    shared = std::max(shared,
                                      std::abs(doubled.at(x, y, 0) / more.at(x, y, 0) / ratio - 1));
                }
            }
        }
        // Just below its height, at Limit, the brighter star gains nothing; just above, its gain
        // is still near 0.
        const double step_change = difference(with_setting(image, "limit", height * (1.0 - 1e-9)),
                                              with_setting(image, "limit", height * (1.0 + 1e-9)));
        CAPTURE(width, separation, height, shared, step_change);
        CHECK(shared > 0.05);
        CHECK(step_change < 1e-6);
        // Across the whole range of each setting, the largest change in steps of a coarse scan,
        // followed down to a point.
        for (const auto& [name, from, to, steps] :
             {std::tuple{"limit", 0.03, 0.09, 30}, std::tuple{"amount", 1.0, 4.0, 30},
              std::tuple{"threshold", 3.0, 12.0, 45}}) {
            double worst = 0.0;
            double where = from;
            const double step = (to - from) / steps;
            Image last = with_setting(image, name, from);
            for (int k = 0; k < steps; ++k) {
                const double a = from + k * step;
                Image next = with_setting(image, name, a + step);
                const double change = difference(last, next);
                if (change > worst) {
                    worst = change;
                    where = a;
                }
                last = std::move(next);
            }
            const double jump = change_at_a_point(image, name, where, where + step);
            CAPTURE(name, worst, where, jump);
            CHECK(jump < 1e-5);
        }
    }
}

TEST_CASE("faint stars: an edit counts alike on both sides of Detection threshold",
          "[faint_stars]") {
    using State = starbench::FaintStar::State;
    // A centre between a sharp star of 0.03 and a faint one of 0.01 two pixels from it. Its
    // contrast stands about 7 to 8.5 noise widths above its surroundings; in the fields of seeds
    // 10 and 12 it is below a fifth of the height under its disc, the sharp star's. Before, where
    // Detection threshold passed its contrast, its protection, mark and addition were lost at once
    // (0.022 of light came back at once at (30, 32) beside the protected centre, seed 10).
    constexpr std::size_t centre = 32 * 96 + 32;
    for (const unsigned seed : {10U, 11U, 12U}) {
        const Image image = small_field({{30, 32, 0.03, 0.7}, {34, 32, 0.01, 1.5}}, 0.002, seed);
        const auto at = [&](double threshold, const std::string& edits) {
            auto parameters = process().default_parameters();
            parameters.set("threshold", threshold);
            parameters.set("star_edits", edits);
            return with_findings(image, parameters);
        };
        // The threshold at which the detector alone stops finding the centre.
        const auto found = [&](double threshold) {
            const auto [result, stars] = at(threshold, "");
            const auto* star = finding(stars, centre);
            return star != nullptr && star->state == State::lifted;
        };
        double low = 3.0;
        double high = 12.0;
        REQUIRE(found(low));
        REQUIRE_FALSE(found(high));
        for (int k = 0; k < 40; ++k) {
            (found(0.5 * (low + high)) ? low : high) = 0.5 * (low + high);
        }
        for (const char command : {'-', '+', '!'}) {
            const auto edits = "96x64:" + std::string(1, command) + std::to_string(centre);
            const auto [below, below_found] = at(low, edits);
            const auto [above, above_found] = at(high, edits);
            const double change = difference(below, above);
            CAPTURE(seed, low, command, change);
            CHECK(change < 1e-6);
            if (command != '+') {
                for (const auto& stars : {below_found, above_found}) {
                    const auto* star = finding(stars, centre);
                    REQUIRE(star != nullptr);
                    CHECK(star->state == State::excluded);
                }
                CHECK(same(below.at(32, 32, 0), image.at(32, 32, 0)));
                CHECK(same(above.at(32, 32, 0), image.at(32, 32, 0)));
            }
        }
    }
}

TEST_CASE("faint stars: a protected star keeps a plain disc, whoever owns the samples",
          "[faint_stars]") {
    // A star of 0.03 protected 6 pixels from a brighter one of 0.04, both of width 1.5. Within 5
    // pixels of the protected centre the lift of the other windows is multiplied by one minus a
    // plain disc, flat to 2 pixels and 0 at 5, also on the samples the brighter star's window
    // takes (before, (33, 32) gained 0.0107 in the field of seed 1 with the protection as
    // without). The brighter star's centre at 6 pixels keeps its lift bit for bit. Mirrored, the
    // protected centre is visited before the brighter one instead of after it: its samples gain
    // nothing either way, and the results differ by no more than the mirrored fields do without
    // the protection.
    const auto mirror = [](const Image& image) {
        Image mirrored = image;
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                mirrored.at(x, y, 0) = image.at(image.width() - 1 - x, y, 0);
            }
        }
        return mirrored;
    };
    const auto disc = [](double d) {
        const double t = std::clamp((5.0 - d) / 3.0, 0.0, 1.0);
        return t * t * (3.0 - 2.0 * t);
    };
    for (const unsigned seed : {1U, 2U, 3U}) {
        const Image image = small_field({{30, 32, 0.04, 1.5}, {36, 32, 0.03, 1.5}}, 0.002, seed);
        const Image mirrored = mirror(image);
        const Image unprotected = lifted(image);
        const double plain = difference(unprotected, mirror(lifted(mirrored)));
        for (const char command : {'-', '!'}) {
            auto parameters = process().default_parameters();
            parameters.set("star_edits", "96x64:" + std::string(1, command) + "3108");
            const Image result = lifted(image, parameters);
            parameters.set("star_edits", "96x64:" + std::string(1, command) + "3131");
            const Image other = mirror(lifted(mirrored, parameters));
            for (std::size_t y = 0; y < image.height(); ++y) {
                for (std::size_t x = 0; x < image.width(); ++x) {
                    if (std::hypot(static_cast<double>(x) - 36, static_cast<double>(y) - 32) <=
                        2.0) {
                        CHECK(same(result.at(x, y, 0), image.at(x, y, 0)));
                        CHECK(same(other.at(x, y, 0), image.at(x, y, 0)));
                    }
                }
            }
            for (const std::size_t x : {31U, 32U, 33U}) {
                const double gain = unprotected.at(x, 32, 0) - image.at(x, 32, 0);
                const double kept = result.at(x, 32, 0) - image.at(x, 32, 0);
                CAPTURE(seed, command, x, gain, kept);
                CHECK(gain > 0.002);
                CHECK(std::abs(kept - (1.0 - disc(36.0 - static_cast<double>(x))) * gain) < 1e-6);
            }
            CHECK(same(result.at(30, 32, 0), unprotected.at(30, 32, 0)));
            CHECK(result.at(30, 32, 0) - image.at(30, 32, 0) > 0.01F);
            const double order = difference(result, other);
            CAPTURE(seed, command, plain, order);
            CHECK(order <= plain + 1e-6);
        }
    }
}

TEST_CASE("faint stars: candidates beside a lifted star leave the result alone", "[faint_stars]") {
    using State = starbench::FaintStar::State;
    // A star of 0.008 six pixels from one of 0.03: in these fields the fainter is a candidate at
    // Detection threshold 9. Its window would share (34, 32) with the brighter star's, as adding
    // it shows.
    for (const unsigned seed : {1U, 2U, 9U}) {
        const Image image = small_field({{30, 32, 0.03, 1.5}, {36, 32, 0.008, 1.5}}, 0.002, seed);
        for (const char* result : {"image", "stars"}) {
            auto parameters = process().default_parameters();
            parameters.set("threshold", 9.0);
            parameters.set("result", std::string(result));
            const auto [output, found] = with_findings(image, parameters);
            const auto* bright = finding(found, 32 * 96 + 30);
            const auto candidate =
                std::find_if(found->stars.begin(), found->stars.end(), [](const auto& star) {
                    const double x = static_cast<double>(star.index % 96);
                    const double y = static_cast<double>(star.index / 96);
                    return star.state == State::candidate && std::hypot(x - 36, y - 32) <= 1.5;
                });
            CAPTURE(seed, result);
            REQUIRE(bright != nullptr);
            CHECK(bright->state == State::lifted);
            REQUIRE(candidate != found->stars.end());
            const Image plain = lifted(image, parameters);
            CHECK(starbench::test::identical(output, plain));
            parameters.set("star_edits", "96x64:+" + std::to_string(candidate->index));
            const Image added = lifted(image, parameters);
            const float before = result[0] == 's' ? 0.0F : image.at(34, 32, 0);
            CHECK(plain.at(34, 32, 0) > before);
            CHECK(added.at(34, 32, 0) != plain.at(34, 32, 0));
        }
    }
}

TEST_CASE("faint stars: at Amount 1 findings and edits change nothing", "[faint_stars]") {
    using State = starbench::FaintStar::State;
    // Three channels of light and a transparency, a missing sample, a protected, an added and a
    // protected added star.
    const Image grey = small_field(
        {{20, 20, 0.03, 1.5}, {50, 30, 0.03, 1.5}, {75, 40, 0.0025, 1.5}, {40, 50, 0.0025, 1.5}},
        0.0005, 5);
    Image image(grey.width(), grey.height(), 4);
    for (std::size_t i = 0; i < grey.plane_size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            image.plane(c)[i] = grey.plane(0)[i] * (0.8F + 0.2F * static_cast<float>(c));
        }
        image.plane(3)[i] = 0.75F;
    }
    image.at(60, 10, 1) = std::numeric_limits<float>::quiet_NaN();
    auto parameters = process().default_parameters();
    parameters.set("threshold", 12.0);
    const auto [automatic, found] = with_findings(image, parameters);
    const auto* added = finding(found, 40 * 96 + 75);
    const auto* protected_added = finding(found, 50 * 96 + 40);
    REQUIRE(finding(found, 20 * 96 + 20) != nullptr);
    REQUIRE(added != nullptr);
    REQUIRE(protected_added != nullptr);
    CHECK(added->state == State::candidate);
    parameters.set("star_edits", std::string("96x64:-1940,+3915,!4840"));
    parameters.set("amount", 1.0);
    for (const char* result : {"image", "stars"}) {
        parameters.set("result", std::string(result));
        const auto [output, states] = with_findings(image, parameters);
        CAPTURE(result);
        REQUIRE(finding(states, 1940) != nullptr);
        CHECK(finding(states, 1940)->state == State::excluded);
        REQUIRE(finding(states, 3915) != nullptr);
        CHECK(finding(states, 3915)->state == State::added);
        CHECK(finding(states, 3915)->gain == 1.0);
        REQUIRE(finding(states, 4840) != nullptr);
        CHECK(finding(states, 4840)->state == State::excluded);
        CHECK(starbench::test::identical(output, lifted(image, parameters)));
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            const float value = image.samples()[i];
            const bool light = i < 3 * image.plane_size() && std::isfinite(value);
            if (!same(output.samples()[i], light && result[0] == 's' ? 0.0F : value)) {
                CAPTURE(i);
                FAIL("a sample changed at Amount 1");
            }
        }
    }
}

TEST_CASE("faint stars: an added star above Limit keeps its window in an overlap",
          "[faint_stars]") {
    using State = starbench::FaintStar::State;
    // Two candidates at Detection threshold 12, both added: one of 0.016 and one of 0.01 seven
    // pixels from it, whose windows share samples. With Limit between their heights the brighter
    // gains nothing but keeps its share of the weights, so the light added to the fainter on the
    // shared samples is less than with the fainter added alone, and it does not jump where Limit
    // crosses the brighter's height.
    constexpr std::size_t first = 32 * 96 + 30;
    constexpr std::size_t second = 32 * 96 + 37;
    for (const unsigned seed : {1U, 2U, 3U}) {
        const Image image = small_field({{30, 32, 0.016, 1.5}, {37, 32, 0.01, 1.5}}, 0.003, seed);
        auto parameters = process().default_parameters();
        parameters.set("threshold", 12.0);
        const auto edits = [](std::vector<std::size_t> centres) {
            starbench::FaintStarEdits list;
            for (const auto c : centres) {
                list.emplace(c, starbench::FaintStarEdit::add);
            }
            return starbench::faint_star_edits(96, 64, list);
        };
        const auto [automatic, found] = with_findings(image, parameters);
        REQUIRE(finding(found, first) != nullptr);
        REQUIRE(finding(found, second) != nullptr);
        CHECK(finding(found, first)->state == State::candidate);
        CHECK(finding(found, second)->state == State::candidate);
        const double height = finding(found, first)->height;
        const double fainter = finding(found, second)->height;
        CAPTURE(seed, height, fainter);
        REQUIRE(fainter < 0.9 * height);
        parameters.set("star_edits", edits({first, second}));
        parameters.set("limit", height * (1.0 - 1e-9));
        const auto [below, below_found] = with_findings(image, parameters);
        parameters.set("limit", height * (1.0 + 1e-9));
        const Image above = lifted(image, parameters);
        REQUIRE(finding(below_found, first) != nullptr);
        REQUIRE(finding(below_found, second) != nullptr);
        CHECK(finding(below_found, first)->state == State::above_limit);
        CHECK(finding(below_found, second)->state == State::added);
        CHECK(difference(below, above) < 1e-6);
        CHECK(same(below.at(30, 32, 0), image.at(30, 32, 0)));
        parameters.set("star_edits", edits({second}));
        parameters.set("limit", height * (1.0 - 1e-9));
        const Image alone = lifted(image, parameters);
        double shared = 0.0;
        for (std::size_t y = 28; y <= 36; ++y) {
            for (std::size_t x = 34; x <= 36; ++x) {
                shared =
                    std::max(shared, static_cast<double>(alone.at(x, y, 0)) - below.at(x, y, 0));
            }
        }
        CAPTURE(shared);
        CHECK(shared > 1e-4);
    }
}

TEST_CASE("faint stars: two and four channels lift the channels of light alone", "[faint_stars]") {
    const auto grey = field(0.0, true);
    Image two(grey.width(), grey.height(), 2);
    Image four(grey.width(), grey.height(), 4);
    Image colour(grey.width(), grey.height(), 3);
    for (std::size_t i = 0; i < grey.plane_size(); ++i) {
        const float value = grey.plane(0)[i];
        two.plane(0)[i] = value;
        two.plane(1)[i] = 0.25F + 0.5F * value;
        for (std::size_t c = 0; c < 3; ++c) {
            colour.plane(c)[i] = value * (0.8F + 0.2F * static_cast<float>(c));
            four.plane(c)[i] = colour.plane(c)[i];
        }
        four.plane(3)[i] = value > 0.3F ? 1.0F : 0.5F;
    }
    for (const char* result : {"image", "stars"}) {
        auto parameters = process().default_parameters();
        parameters.set("result", std::string(result));
        const Image one_out = lifted(grey, parameters);
        const Image two_out = lifted(two, parameters);
        const Image three_out = lifted(colour, parameters);
        const Image four_out = lifted(four, parameters);
        CAPTURE(result);
        CHECK(std::equal(one_out.plane(0).begin(), one_out.plane(0).end(), two_out.plane(0).begin(),
                         same));
        CHECK(std::equal(two.plane(1).begin(), two.plane(1).end(), two_out.plane(1).begin(), same));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::equal(three_out.plane(c).begin(), three_out.plane(c).end(),
                             four_out.plane(c).begin(), same));
        }
        CHECK(std::equal(four.plane(3).begin(), four.plane(3).end(), four_out.plane(3).begin(),
                         same));
        CHECK_FALSE(
            std::equal(grey.plane(0).begin(), grey.plane(0).end(), one_out.plane(0).begin(), same));
    }
    auto parameters = process().default_parameters();
    parameters.set("amount", 1.0);
    parameters.set("result", std::string("stars"));
    const Image none = lifted(four, parameters);
    CHECK(std::all_of(none.plane(0).begin(), none.plane(0).end(), [](float v) { return v == 0; }));
    CHECK(std::equal(four.plane(3).begin(), four.plane(3).end(), none.plane(3).begin(), same));
}

TEST_CASE("faint stars: stars by the border and beside a missing sample", "[faint_stars]") {
    constexpr Size size{128, 96};
    // Centres 4 and 6 pixels from the left border; one with a NaN inside its disc and one with
    // a NaN just outside it, within the wider window of a broader star.
    const auto plane = starbench::test::star_field(
        size, grid_sky,
        {{4, 20, 0.03, 1.5}, {6, 60, 0.03, 1.5}, {60, 30, 0.03, 1.5}, {100, 60, 0.03, 2.0}});
    const auto noisy = starbench::test::with_noise(plane, 0.002, 9);
    Image image(size.width, size.height, 1);
    std::copy(noisy.begin(), noisy.end(), image.plane(0).begin());
    image.at(63, 30, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(107, 60, 0) = std::numeric_limits<float>::quiet_NaN();
    const Image result = lifted(image);
    // A disc that is not complete gives no lift: the border and the NaN within 5 pixels.
    CHECK(same(result.at(4, 20, 0), image.at(4, 20, 0)));
    CHECK(same(result.at(60, 30, 0), image.at(60, 30, 0)));
    CHECK(result.at(6, 60, 0) - image.at(6, 60, 0) > 0.02F);
    CHECK(result.at(100, 60, 0) - image.at(100, 60, 0) > 0.02F);
    CHECK(std::isnan(result.at(63, 30, 0)));
    CHECK(std::isnan(result.at(107, 60, 0)));
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        const float before = image.samples()[i];
        if (std::isfinite(before)) {
            CHECK(std::isfinite(result.samples()[i]));
        }
    }
}

TEST_CASE("faint stars: an image in data numbers is refused, except as an adjustment layer",
          "[faint_stars]") {
    CHECK(process().declaration().assumes_unit_range);
    Image image = field(0.0, true);
    for (float& sample : image.samples()) {
        sample *= 1000.0F;
    }
    Image copy = image;
    CHECK_THROWS_AS(process().apply(copy, process().default_parameters()), starbench::ProcessError);
    CHECK(starbench::test::identical(copy, image));
    ExecutionContext layer;
    layer.composite = true;
    CHECK_NOTHROW(process().apply(copy, process().default_parameters(), layer));
}

TEST_CASE("faint stars: without measurable noise nothing is lifted, a noiseless field is",
          "[faint_stars]") {
    // A sky on a whole step of 8 bits with noise of 0.3 steps: more than half the differences
    // of neighbours are 0, and the noise measured is 0. Before, every bump of one step passed.
    const auto z =
        starbench::test::with_noise(std::vector<double>(grid_size.count(), 0.0), 0.3 / 255.0, 13);
    Image quantised(grid_size.width, grid_size.height, 1);
    for (std::size_t i = 0; i < grid_size.count(); ++i) {
        quantised.plane(0)[i] =
            static_cast<float>(std::round((26.0 / 255.0 + z[i]) * 255.0) / 255.0);
    }
    std::vector<double> fractions;
    ExecutionContext watched;
    watched.progress = [&](double f) { fractions.push_back(f); };
    CHECK(starbench::test::identical(lifted(quantised, process().default_parameters(), watched),
                                     quantised));
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
    auto stars = process().default_parameters();
    stars.set("result", std::string("stars"));
    const Image none = lifted(quantised, stars);
    CHECK(
        std::all_of(none.samples().begin(), none.samples().end(), [](float v) { return v == 0; }));
    // Stars on a sky of exactly one value: the sky takes no part in the measurement and the
    // flanks of the stars set the noise; the faintest still double.
    Image clean(pitch * 4, pitch * 4, 1);
    for (std::size_t y = 0; y < clean.height(); ++y) {
        for (std::size_t x = 0; x < clean.width(); ++x) {
            clean.at(x, y, 0) = static_cast<float>(0.1 + 0.01 * profile(x, y));
        }
    }
    const Image result = lifted(clean);
    const double gain = (result.at(16, 16, 0) - 0.1) / (clean.at(16, 16, 0) - 0.1);
    CAPTURE(gain);
    CHECK(gain > 1.9);
}

} // namespace
