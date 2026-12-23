// SPDX-License-Identifier: GPL-3.0-or-later

// statistical_stretch. The reference below writes the method out once more from its formulas
// (engine/src/processes/statistical_stretch.cpp): the medians by sorting, the midtone from its
// closed form and the curve as ((m - 1) x) / ((2m - 1) x - m), in long double.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::BlackPointClip;
using starbench::BlackPointClipping;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::ParameterError;
using starbench::ParameterSet;
using starbench::Process;
using starbench::ProcessError;
using starbench::test::identical;

namespace {

using Real = long double;

const Process& stretch() {
    const Process* process = starbench::find_process("statistical_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

ParameterSet settings(const std::string& channels, double target = 0.25, double clipping = 5.0,
                      double keeping = 0.6) {
    ParameterSet set = stretch().default_parameters();
    set.set("channels", channels);
    set.set("background_target", target);
    set.set("shadow_clipping", clipping);
    set.set("colour_keeping", keeping);
    return set;
}

// --- The reference ------------------------------------------------------------------------------

Real median_of(std::vector<Real> values) {
    std::sort(values.begin(), values.end());
    const std::size_t n = values.size();
    return n % 2 == 1 ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / 2;
}

struct Curve {
    Real black = 0;
    Real midtone = 0.5L;
};

/// The black point and the median of the finite samples above 0, or nothing without any.
struct Sky {
    Real black;
    Real median;
};

std::optional<Sky> sky_of(std::span<const float> samples, Real clipping) {
    std::vector<Real> positive;
    for (const float v : samples) {
        if (std::isfinite(v) && v > 0.0F) {
            positive.push_back(v);
        }
    }
    if (positive.empty()) {
        return std::nullopt;
    }
    const Real median = median_of(positive);
    std::vector<Real> darker;
    for (const Real v : positive) {
        if (v <= median) {
            darker.push_back(v);
        }
    }
    const Real width = 1.4826L * (median - median_of(darker));
    const Real lowest = *std::min_element(positive.begin(), positive.end());
    const Real black = width > 0 ? std::max(lowest, median - clipping * width) : 0;
    return Sky{black, median};
}

Curve curve_for(Real median, Real black, Real target) {
    const Real x = (median - black) / (1 - black);
    return {black, x * (1 - target) / (x * (1 - target) + target * (1 - x))};
}

Real apply_curve(const Curve& curve, float sample) {
    if (std::isnan(sample)) {
        return std::numeric_limits<Real>::quiet_NaN();
    }
    const Real v = sample;
    const Real x = v <= curve.black ? 0 : v >= 1 ? 1 : (v - curve.black) / (1 - curve.black);
    const Real m = curve.midtone;
    return ((m - 1) * x) / ((2 * m - 1) * x - m);
}

/// The luminance of each pixel of an image of three channels or more, rounded to float.
std::vector<float> luminance_of(const Image& image) {
    std::vector<float> luminance(image.plane_size());
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        const double y = (0.2126 * static_cast<double>(image.plane(0)[i]) +
                          0.7152 * static_cast<double>(image.plane(1)[i])) +
                         0.0722 * static_cast<double>(image.plane(2)[i]);
        // Rounded as IEEE 754 rounds: to infinity from halfway past the largest float on.
        constexpr double largest = std::numeric_limits<float>::max();
        luminance[i] = std::abs(y) >= 0x1.ffffffp127
                           ? std::copysign(std::numeric_limits<float>::infinity(),
                                           static_cast<float>(y > 0.0 ? 1.0 : -1.0))
                           : static_cast<float>(std::clamp(y, -largest, largest));
    }
    return luminance;
}

/// The result of the method for the image, as long doubles in the order of the samples.
std::vector<Real> reference(const Image& image, const std::string& mode, Real target, Real clipping,
                            Real keeping) {
    const std::size_t channels = image.channels();
    std::vector<std::optional<Sky>> skies;
    for (std::size_t c = 0; c < channels; ++c) {
        skies.push_back(sky_of(image.plane(c), clipping));
    }
    std::vector<Curve> curves(channels);
    if (mode == "each") {
        for (std::size_t c = 0; c < channels; ++c) {
            if (skies[c]) {
                curves[c] = curve_for(skies[c]->median, skies[c]->black, target);
            }
        }
    } else {
        Real black = 1;
        Real sum = 0;
        int count = 0;
        for (const auto& sky : skies) {
            if (sky) {
                black = std::min(black, sky->black);
                sum += sky->median;
                ++count;
            }
        }
        std::fill(curves.begin(), curves.end(), curve_for(sum / count, black, target));
    }
    std::vector<Real> result(image.sample_count());
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            result[c * image.plane_size() + i] = apply_curve(curves[c], image.plane(c)[i]);
        }
    }
    if (mode != "luminance" || channels < 3) {
        return result;
    }
    const std::vector<float> luminance = luminance_of(image);
    const std::optional<Sky> sky = sky_of(luminance, clipping);
    REQUIRE(sky.has_value());
    const Curve curve = curve_for(sky->median, sky->black, target);
    for (std::size_t i = 0; i < image.plane_size(); ++i) {
        const std::array<float, 3> x{image.plane(0)[i], image.plane(1)[i], image.plane(2)[i]};
        const float y = luminance[i];
        if (!std::isfinite(x[0]) || !std::isfinite(x[1]) || !std::isfinite(x[2]) ||
            !std::isfinite(y)) {
            continue;
        }
        const Real stretched = apply_curve(curve, y);
        std::array<Real, 3> kept{};
        if (stretched > 0) {
            Real largest = 1;
            for (std::size_t c = 0; c < 3; ++c) {
                kept[c] = std::max(Real{0}, x[c] * stretched / y);
                largest = std::max(largest, kept[c]);
            }
            for (Real& value : kept) {
                value /= largest;
            }
        }
        for (std::size_t c = 0; c < 3; ++c) {
            Real& sample = result[c * image.plane_size() + i];
            sample = (1 - keeping) * sample + keeping * kept[c];
        }
    }
    return result;
}

/// What one black point clips, counted by hand: the finite samples above 0 at or below it, of
/// the finite samples above 0.
struct Clip {
    std::string subject;
    Real black = 0;
    std::uint64_t clipped = 0;
    std::uint64_t counted = 0;
};

void count_into(Clip& clip, std::span<const float> samples) {
    for (const float v : samples) {
        if (std::isfinite(v) && v > 0.0F) {
            ++clip.counted;
            if (static_cast<Real>(v) <= clip.black) {
                ++clip.clipped;
            }
        }
    }
}

/// The black points of the method for the image and what each clips, in the order of the
/// messages.
std::vector<Clip> reference_clips(const Image& image, const std::string& mode, Real clipping) {
    const std::size_t channels = image.channels();
    std::vector<std::optional<Sky>> skies;
    for (std::size_t c = 0; c < channels; ++c) {
        skies.push_back(sky_of(image.plane(c), clipping));
    }
    std::vector<Clip> clips;
    if (mode == "each" && channels > 1) {
        const std::array<const char*, 3> colours{"red", "green", "blue"};
        for (std::size_t c = 0; c < channels; ++c) {
            if (!skies[c]) {
                continue;
            }
            Clip clip{channels == 3 ? colours[c] : "channel " + std::to_string(c + 1),
                      skies[c]->black};
            count_into(clip, image.plane(c));
            clips.push_back(clip);
        }
        return clips;
    }
    Clip linked{channels == 1 ? "image" : "linked", 1};
    for (const auto& sky : skies) {
        if (sky) {
            linked.black = std::min(linked.black, sky->black);
        }
    }
    for (std::size_t c = 0; c < channels; ++c) {
        count_into(linked, image.plane(c));
    }
    clips.push_back(linked);
    if (mode == "luminance" && channels >= 3) {
        const std::vector<float> luminance = luminance_of(image);
        const std::optional<Sky> sky = sky_of(luminance, clipping);
        REQUIRE(sky.has_value());
        Clip clip{"luminance", sky->black};
        count_into(clip, luminance);
        clips.push_back(clip);
    }
    return clips;
}

/// The number of samples of the result further than two units in the last place of a float
/// from the reference (NaN must meet NaN).
std::size_t disagreeing(const Image& result, const std::vector<Real>& expected) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < result.sample_count(); ++i) {
        const float got = result.samples()[i];
        const Real want = expected[i];
        if (std::isnan(want) || std::isnan(got)) {
            if (!(std::isnan(want) && std::isnan(got))) {
                ++count;
            }
            continue;
        }
        const auto rounded = static_cast<float>(want);
        const Real unit = std::nextafter(std::abs(rounded), 2.0F) - std::abs(rounded);
        if (std::abs(static_cast<Real>(got) - want) > 2 * unit) {
            if (count < 5) {
                UNSCOPED_INFO("sample " << i << ": " << got << ", expected "
                                        << static_cast<double>(want));
            }
            ++count;
        }
    }
    return count;
}

/// A linear sky: noise around a level per channel, stars, a nebula, a border of zeros.
Image linear_sky(std::size_t width, std::size_t height, std::size_t channels, unsigned seed,
                 double level = 0.02) {
    std::mt19937 generator(seed);
    std::normal_distribution<double> noise(0.0, 0.002);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        const double base = level * (1.0 + 0.15 * static_cast<double>(c));
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                double value = base + noise(generator);
                const double dx = static_cast<double>(x) - 0.6 * static_cast<double>(width);
                const double dy = static_cast<double>(y) - 0.4 * static_cast<double>(height);
                value += 0.05 * std::exp(-(dx * dx + dy * dy) / 400.0) *
                         (1.0 + 0.3 * static_cast<double>(c));
                if (uniform(generator) < 0.01) {
                    value += uniform(generator) * (0.5 + 0.2 * static_cast<double>(c));
                }
                if (x < 3) {
                    value = 0.0;
                }
                image.at(x, y, c) = static_cast<float>(value);
            }
        }
    }
    return image;
}

/// The middle value of an odd number of samples.
double middle_value(std::span<const float> samples) {
    std::vector<float> values(samples.begin(), samples.end());
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return static_cast<double>(*middle);
}

struct Run {
    Image image;
    std::vector<std::string> messages;
    std::shared_ptr<const BlackPointClipping> clipping;
};

Run run(const Image& input, const ParameterSet& set) {
    Run result{input, {}, {}};
    ExecutionContext context;
    context.messages = [&](std::string_view message) { result.messages.emplace_back(message); };
    context.findings = [&](const std::any& found) {
        const auto* clipping = std::any_cast<std::shared_ptr<const BlackPointClipping>>(&found);
        REQUIRE(clipping != nullptr);
        result.clipping = *clipping;
    };
    stretch().apply(result.image, set, context);
    return result;
}

/// The engine's clipping equals the one counted by hand.
void check_clips(const BlackPointClipping& found, const std::vector<Clip>& expected) {
    REQUIRE(found.black_points.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const BlackPointClip& got = found.black_points[i];
        CAPTURE(i, got.subject);
        CHECK(got.subject == expected[i].subject);
        CHECK(std::abs(static_cast<Real>(got.black_point) - expected[i].black) <=
              1e-12L * std::max(Real{1e-3}, expected[i].black));
        CHECK(got.clipped == expected[i].clipped);
        CHECK(got.counted == expected[i].counted);
        CHECK(got.share() ==
              static_cast<double>(expected[i].clipped) / static_cast<double>(expected[i].counted));
    }
}

std::string message_from(const Image& input, const ParameterSet& set) {
    Image image = input;
    std::string message;
    try {
        stretch().apply(image, set);
    } catch (const ProcessError& error) {
        message = error.what();
    }
    CHECK(identical(image, input));
    return message;
}

} // namespace

TEST_CASE("statistical_stretch declares its parameters", "[statistical_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(declaration.label == "Statistical Stretch");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.pointwise);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK(declaration.assumes_unit_range);
    REQUIRE(declaration.gpu.has_value());
    REQUIRE(declaration.parameters.size() == 4);
    CHECK(declaration.parameters[0].identifier == "background_target");
    CHECK(declaration.parameters[1].identifier == "shadow_clipping");
    CHECK(declaration.parameters[2].identifier == "channels");
    CHECK(declaration.parameters[3].identifier == "colour_keeping");
    REQUIRE(declaration.parameters[3].used_when.has_value());
    CHECK(declaration.parameters[3].used_when->parameter == "channels");

    const ParameterSet defaults = stretch().default_parameters();
    CHECK(defaults.real("background_target") == 0.25);
    CHECK(defaults.real("shadow_clipping") == 5.0);
    const auto& clipping = std::get<starbench::RealParameter>(declaration.parameters[1].kind);
    CHECK(clipping.minimum == 0.5);
    CHECK(clipping.maximum == 10.0);
    CHECK(defaults.choice("channels") == "each");
    CHECK(defaults.real("colour_keeping") == 0.6);
}

TEST_CASE("statistical_stretch gives the result of the method written out once more",
          "[statistical_stretch]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        for (const char* mode : {"each", "linked", "luminance"}) {
            for (const double keeping : {0.0, 0.6, 1.0}) {
                if (keeping != 0.6 && std::string(mode) != "luminance") {
                    continue;
                }
                for (const auto& [target, clipping] :
                     {std::pair{0.25, 3.0}, std::pair{0.1, 1.5}, std::pair{0.6, 8.0}}) {
                    CAPTURE(channels, mode, keeping, target, clipping);
                    Image input = linear_sky(97, 61, channels, 5);
                    starbench::test::add_special_values(input, 7);
                    const Run result = run(input, settings(mode, target, clipping, keeping));
                    CHECK(disagreeing(result.image,
                                      reference(input, mode, target, clipping, keeping)) == 0);
                }
            }
        }
    }
}

TEST_CASE("statistical_stretch brings the sky of every channel to the target",
          "[statistical_stretch]") {
    // An odd number of samples, none at or below 0: the median of the result is the curve at the
    // median, which is the target.
    for (const double target : {0.05, 0.25, 0.5}) {
        CAPTURE(target);
        Image input = linear_sky(101, 63, 3, 2);
        for (float& sample : input.samples()) {
            sample = std::max(sample, 1e-4F);
        }
        const Run result = run(input, settings("each", target));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::abs(middle_value(result.image.plane(c)) - target) < 1e-6);
        }
    }
}

TEST_CASE("statistical_stretch measures the noise width as the standard deviation",
          "[statistical_stretch]") {
    // Normally distributed noise of 0.01 around 0.2: the black point lies close to 0.2 - k 0.01.
    std::mt19937 generator(11);
    std::normal_distribution<double> noise(0.2, 0.01);
    Image input(400, 300, 1);
    for (float& sample : input.samples()) {
        sample = static_cast<float>(noise(generator));
    }
    for (const double clipping : {1.0, 2.0, 3.0}) {
        CAPTURE(clipping);
        const Run result = run(input, settings("each", 0.25, clipping));
        REQUIRE_FALSE(result.messages.empty());
        const std::string& message = result.messages.front();
        CAPTURE(message);
        const std::size_t at = message.find("black point ");
        REQUIRE(at != std::string::npos);
        const double black = std::stod(message.substr(at + 12));
        CHECK(std::abs(black - (0.2 - clipping * 0.01)) < 0.001);
    }
}

TEST_CASE("statistical_stretch reports what it found and when it darkens",
          "[statistical_stretch]") {
    const Image input = linear_sky(64, 48, 3, 3);
    const Run each = run(input, settings("each"));
    REQUIRE(each.messages.size() == 3);
    CHECK_THAT(each.messages[0], ContainsSubstring("Statistical Stretch: the red channel: sky "));
    CHECK_THAT(each.messages[2], ContainsSubstring("the blue channel") &&
                                     ContainsSubstring("black point") &&
                                     ContainsSubstring("midtone"));
    const Run luminance = run(input, settings("luminance"));
    REQUIRE(luminance.messages.size() == 2);
    CHECK_THAT(luminance.messages[0], ContainsSubstring("the linked channels"));
    CHECK_THAT(luminance.messages[1], ContainsSubstring("the luminance"));

    // A stretched image, its sky at 0.5 with a wide spread: after the black point the sky is
    // still brighter than the target, and it is brought down to it, with a word.
    std::mt19937 generator(4);
    std::normal_distribution<double> spread(0.5, 0.1);
    Image bright(101, 63, 1);
    for (float& sample : bright.samples()) {
        sample = static_cast<float>(std::clamp(spread(generator), 0.01, 0.99));
    }
    const Run darker = run(bright, settings("each", 0.25));
    REQUIRE(darker.messages.size() == 2);
    CHECK_THAT(darker.messages[1], ContainsSubstring("darkens"));
    CHECK(std::abs(middle_value(darker.image.samples()) - 0.25) < 1e-6);
}

TEST_CASE("statistical_stretch counts what its black points clip",
          "[statistical_stretch][clipping]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}, std::size_t{4}}) {
        for (const char* mode : {"each", "linked", "luminance"}) {
            for (const double clipping : {0.5, 2.0, 5.0, 10.0}) {
                CAPTURE(channels, mode, clipping);
                // Noise, stars, a nebula and a border of zeros, with NaN, infinities and values
                // outside 0..1 among them.
                Image input = linear_sky(97, 61, channels, 21);
                starbench::test::add_special_values(input, 3);
                const std::vector<Clip> expected = reference_clips(input, mode, clipping);
                const Run result = run(input, settings(mode, 0.25, clipping));
                REQUIRE(result.clipping != nullptr);
                check_clips(*result.clipping, expected);
                // The same without applying the process.
                check_clips(
                    starbench::statistical_stretch_clipping(input, settings(mode, 0.25, clipping)),
                    expected);
                // Each message says what its black point clips.
                REQUIRE(result.messages.size() >= expected.size());
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    const std::string count =
                        expected[i].clipped == 0
                            ? "the black point clips nothing."
                            : "the black point clips " + std::to_string(expected[i].clipped) +
                                  " of the " + std::to_string(expected[i].counted);
                    CHECK_THAT(result.messages[i], ContainsSubstring(count));
                }
            }
        }
    }
}

TEST_CASE("statistical_stretch says in figures what share its black point clips",
          "[statistical_stretch][clipping]") {
    // A sky of 1000 samples from 0.0101 to 0.0111 in even steps, and a border of zeros, negative
    // values, NaN and infinity, which do not count.
    Image input(1100, 1, 1);
    for (std::size_t i = 0; i < 1000; ++i) {
        input.samples()[i] = static_cast<float>(0.0101 + 1e-6 * static_cast<double>(i));
    }
    for (std::size_t i = 1000; i < 1100; ++i) {
        input.samples()[i] = i % 4 == 0   ? 0.0F
                             : i % 4 == 1 ? -0.5F
                             : i % 4 == 2 ? std::numeric_limits<float>::quiet_NaN()
                                          : std::numeric_limits<float>::infinity();
    }
    // Even steps: the darker half spans half the range, so the noise width is 1.4826 * 0.00025,
    // and 0.5 of it below the median lies within the sky, at about the 31st percentile.
    const Run half = run(input, settings("each", 0.25, 0.5));
    REQUIRE(half.clipping != nullptr);
    const BlackPointClip& clip = half.clipping->black_points.front();
    CHECK(clip.subject == "image");
    CHECK(clip.counted == 1000);
    const auto by_hand = static_cast<std::uint64_t>(
        std::count_if(input.samples().begin(), input.samples().end(), [&](float v) {
            return std::isfinite(v) && v > 0.0F && v <= clip.black_point;
        }));
    CHECK(clip.clipped == by_hand);
    CHECK(clip.clipped > 300);
    CHECK(clip.clipped < 340);
    CHECK_THAT(half.messages.front(),
               ContainsSubstring("the black point clips " + std::to_string(by_hand) +
                                 " of the 1000 samples above 0 (" + std::to_string(by_hand / 10) +
                                 "." + std::to_string(by_hand % 10) + "0 %)."));

    // A deep black point stops at the darkest sample, which is clipped: 1 of 1000, 0.10 %.
    const Run deep = run(input, settings("each", 0.25, 10.0));
    CHECK(deep.clipping->black_points.front().clipped == 1);
    CHECK_THAT(deep.messages.front(),
               ContainsSubstring("clips 1 of the 1000 samples above 0 (0.10 %)."));

    // A constant sky has no noise: the black point is 0 and clips nothing.
    Image constant(50, 40, 3);
    std::fill(constant.samples().begin(), constant.samples().end(), 0.02F);
    const Run flat = run(constant, settings("each"));
    REQUIRE(flat.clipping->black_points.size() == 3);
    for (const BlackPointClip& point : flat.clipping->black_points) {
        CHECK(point.black_point == 0.0);
        CHECK(point.clipped == 0);
        CHECK(point.counted == 2000);
        CHECK(point.share() == 0.0);
    }
    for (const std::string& message : flat.messages) {
        CHECK_THAT(message, ContainsSubstring("; the black point clips nothing."));
    }

    // A share of a few in a million keeps two significant digits.
    Image wide(4000, 2500, 1);
    std::mt19937 generator(31);
    std::normal_distribution<double> noise(0.1, 0.005);
    for (float& sample : wide.samples()) {
        sample = static_cast<float>(noise(generator));
    }
    const Run tiny = run(wide, settings("each", 0.25, 4.5));
    const BlackPointClip& few = tiny.clipping->black_points.front();
    CAPTURE(tiny.messages.front());
    // About 3.4 in a million lie 4.5 standard deviations below the mean.
    CHECK(few.clipped > 10);
    CHECK(few.clipped < 60);
    CHECK_THAT(tiny.messages.front(), ContainsSubstring(" samples above 0 (0.000"));
}

TEST_CASE("statistical_stretch at its default clips next to nothing of plain noise",
          "[statistical_stretch][clipping]") {
    // 5 standard deviations below the sky: about 3 in 10 million samples of normally distributed
    // noise lie there; of 3 million samples the black point clips the few there are, or else
    // stops at the darkest one.
    Image input(2000, 1500, 1);
    std::mt19937 generator(41);
    std::normal_distribution<double> noise(0.05, 0.002);
    for (float& sample : input.samples()) {
        sample = static_cast<float>(noise(generator));
    }
    const Run result = run(input, stretch().default_parameters());
    const BlackPointClip& clip = result.clipping->black_points.front();
    CHECK(clip.clipped >= 1);
    CHECK(clip.clipped <= 6);
    CHECK(clip.black_point < 0.05 - 4.5 * 0.002);
    // At 3, the default before, about 1350 in a million.
    const Run three = run(input, settings("each", 0.25, 3.0));
    const double share = three.clipping->black_points.front().share();
    CHECK(share > 0.0011);
    CHECK(share < 0.0016);
}

TEST_CASE("statistical_stretch_clipping measures without applying the process",
          "[statistical_stretch][clipping]") {
    const Image input = linear_sky(64, 48, 3, 7);
    // Another process's parameters, refusals in the process's words, and cancellation.
    CHECK_THROWS_AS(starbench::statistical_stretch_clipping(
                        input, starbench::find_process("auto_stretch")->default_parameters()),
                    ParameterError);
    CHECK_THROWS_AS(starbench::statistical_stretch_clipping(Image(), settings("each")),
                    ProcessError);
    const Image empty(10, 10, 1);
    try {
        (void)starbench::statistical_stretch_clipping(empty, settings("each"));
        FAIL("no refusal");
    } catch (const ProcessError& error) {
        CHECK(std::string(error.what()) == message_from(empty, settings("each")));
    }
    std::atomic<bool> cancel{true};
    ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(starbench::statistical_stretch_clipping(input, settings("each"), cancelled),
                    starbench::ProcessCancelled);
    // Its progress ends at 1.
    double last = 0.0;
    ExecutionContext watched;
    watched.progress = [&](double fraction) { last = fraction; };
    (void)starbench::statistical_stretch_clipping(input, settings("luminance"), watched);
    CHECK(last == 1.0);
}

TEST_CASE("statistical_stretch leaves samples at or below 0 out of the measurement",
          "[statistical_stretch]") {
    const Image inner = linear_sky(80, 50, 3, 6);
    // The same sky inside a wide border of zeros and negative values.
    Image framed(160, 100, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t y = 0; y < 100; ++y) {
            for (std::size_t x = 0; x < 160; ++x) {
                const bool inside = x >= 40 && x < 120 && y >= 25 && y < 75;
                framed.at(x, y, c) =
                    inside ? inner.at(x - 40, y - 25, c) : ((x + y) % 2 == 0 ? 0.0F : -0.01F);
            }
        }
    }
    for (const char* mode : {"each", "linked", "luminance"}) {
        CAPTURE(mode);
        const Run alone = run(inner, settings(mode));
        const Run in_frame = run(framed, settings(mode));
        bool same = true;
        bool black = true;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < 100; ++y) {
                for (std::size_t x = 0; x < 160; ++x) {
                    const bool inside = x >= 40 && x < 120 && y >= 25 && y < 75;
                    if (inside) {
                        same =
                            same && in_frame.image.at(x, y, c) == alone.image.at(x - 40, y - 25, c);
                    } else {
                        black = black && in_frame.image.at(x, y, c) == 0.0F;
                    }
                }
            }
        }
        CHECK(same);
        CHECK(black);
    }
}

TEST_CASE("statistical_stretch gives a mono image the same result in every mode",
          "[statistical_stretch]") {
    Image input = linear_sky(73, 41, 1, 8);
    starbench::test::add_special_values(input, 4);
    const Run each = run(input, settings("each"));
    CHECK(identical(run(input, settings("linked")).image, each.image));
    CHECK(identical(run(input, settings("luminance", 0.25, 3.0, 1.0)).image, each.image));
}

TEST_CASE("statistical_stretch keeps the colours of the linear image through the luminance",
          "[statistical_stretch]") {
    Image input = linear_sky(90, 60, 3, 9);
    // A coloured pixel well above the sky and one so bright that a channel would pass 1.
    const std::array<float, 3> faint{0.06F, 0.04F, 0.03F};
    const std::array<float, 3> bright{0.9F, 0.5F, 0.2F};
    for (std::size_t c = 0; c < 3; ++c) {
        input.at(50, 30, c) = faint[c];
        input.at(51, 30, c) = bright[c];
    }
    const Run result = run(input, settings("luminance", 0.25, 3.0, 1.0));
    const Image& out = result.image;
    CHECK(std::abs(out.at(50, 30, 0) / out.at(50, 30, 1) - faint[0] / faint[1]) < 1e-5);
    CHECK(std::abs(out.at(50, 30, 2) / out.at(50, 30, 1) - faint[2] / faint[1]) < 1e-5);
    // The bright pixel is scaled down as a whole: its strongest channel is white, the ratios stay.
    CHECK(out.at(51, 30, 0) == 1.0F);
    CHECK(std::abs(out.at(51, 30, 1) - bright[1] / bright[0]) < 1e-6);
    CHECK(std::abs(out.at(51, 30, 2) - bright[2] / bright[0]) < 1e-6);
    // Every sample lies within 0..1.
    CHECK(std::all_of(out.samples().begin(), out.samples().end(),
                      [](float v) { return v >= 0.0F && v <= 1.0F; }));
}

TEST_CASE("statistical_stretch stretches the channels after the third as linked ones",
          "[statistical_stretch]") {
    Image input = linear_sky(70, 40, 4, 12);
    const Run luminance = run(input, settings("luminance"));
    const Run linked = run(input, settings("linked"));
    CHECK(std::equal(luminance.image.plane(3).begin(), luminance.image.plane(3).end(),
                     linked.image.plane(3).begin()));
}

TEST_CASE("statistical_stretch refuses images without a sky it can measure",
          "[statistical_stretch]") {
    Image empty(40, 30, 3);
    for (std::size_t i = 0; i < empty.sample_count(); ++i) {
        empty.samples()[i] = i % 3 == 0 ? -0.1F : 0.0F;
    }
    for (const char* mode : {"each", "linked", "luminance"}) {
        CAPTURE(mode);
        CHECK(message_from(empty, settings(mode)) ==
              "Statistical Stretch: the image has no sample above 0, so there is no sky to "
              "measure.");
    }

    // Less than half of the samples above 1, so not data numbers, but a sky at white.
    Image white(40, 30, 1);
    for (std::size_t i = 0; i < white.sample_count(); ++i) {
        white.samples()[i] = i % 5 < 2 ? 0.0F : 1.0F;
    }
    CHECK_THAT(message_from(white, settings("each")),
               ContainsSubstring("Statistical Stretch: the sky of the image (median 1) is at or "
                                 "above 1"));

    // Colour channels with a sky, but no pixel whose luminance is above 0.
    Image cancelling(40, 30, 3);
    for (std::size_t y = 0; y < 30; ++y) {
        for (std::size_t x = 0; x < 40; ++x) {
            cancelling.at(x, y, 0) = 0.01F;
            cancelling.at(x, y, 1) = -0.01F;
            cancelling.at(x, y, 2) = 0.01F;
        }
    }
    CHECK_THAT(message_from(cancelling, settings("luminance")),
               ContainsSubstring("no pixel has a luminance above 0"));
    CHECK_NOTHROW(run(cancelling, settings("each")));
}

TEST_CASE("statistical_stretch does not depend on the number of threads", "[statistical_stretch]") {
    Image input = linear_sky(613, 409, 3, 13);
    starbench::test::add_special_values(input, 5);
    for (const char* mode : {"each", "linked", "luminance"}) {
        CAPTURE(mode);
        Image one = input;
        ExecutionContext single;
        single.thread_limit = 1;
        stretch().apply(one, settings(mode), single);
        Image all = input;
        stretch().apply(all, settings(mode));
        CHECK(identical(one, all));
    }
}

TEST_CASE("statistical_stretch on a GPU device agrees with the CPU", "[statistical_stretch][gpu]") {
    const double limit = stretch().declaration().gpu->tolerance;
    starbench::test::on_each_device([&](GpuDevice& device) {
        for (const char* mode : {"each", "linked", "luminance"}) {
            CAPTURE(mode);
            Image input = linear_sky(301, 203, 3, 14);
            starbench::test::add_special_values(input, 6);
            Image cpu = input;
            stretch().apply(cpu, settings(mode));
            Image gpu = input;
            ExecutionContext context;
            context.gpu.device = &device;
            stretch().apply(gpu, settings(mode), context);
            if (std::string(mode) == "luminance") {
                // Computed on the CPU.
                CHECK(identical(cpu, gpu));
                continue;
            }
            double largest = 0.0;
            bool same_kind = true;
            for (std::size_t i = 0; i < cpu.sample_count(); ++i) {
                const float a = cpu.samples()[i];
                const float b = gpu.samples()[i];
                if (std::isnan(a) || std::isnan(b)) {
                    same_kind = same_kind && std::isnan(a) && std::isnan(b);
                    continue;
                }
                largest = std::max(largest, std::abs(static_cast<double>(a) - b));
            }
            CHECK(same_kind);
            CHECK(largest <= limit);
        }
    });
}

namespace {

/// The image of every k-th pixel of image in each direction, as a reduced copy picks it.
Image every_kth(const Image& image, std::size_t k) {
    const std::size_t w = (image.width() + k - 1) / k;
    const std::size_t h = (image.height() + k - 1) / k;
    Image picked(w, h, image.channels());
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < h; ++y) {
            for (std::size_t x = 0; x < w; ++x) {
                picked.at(x, y, c) = image.at(x * k, y * k, c);
            }
        }
    }
    return picked;
}

/// Applies the stretch, and gives what it measured (ExecutionContext::measurements).
std::any measured_by(Image& image, const ParameterSet& set) {
    std::any measured;
    std::size_t reports = 0;
    ExecutionContext context;
    context.measurements = [&](const std::any& measurement) {
        measured = measurement;
        ++reports;
    };
    stretch().apply(image, set, context);
    CHECK(reports == 1);
    return measured;
}

} // namespace

TEST_CASE("statistical_stretch runs with what it measured as a pointwise process",
          "[statistical_stretch][measured]") {
    Image input = linear_sky(97, 61, 3, 21);
    starbench::test::add_special_values(input, 4);
    // Measured once in each mode: the channels alone, and with the luminance.
    Image ignored = input;
    const std::any channels = measured_by(ignored, settings("linked"));
    ignored = input;
    const std::any luminance = measured_by(ignored, settings("luminance"));
    REQUIRE(channels.has_value());
    REQUIRE(luminance.has_value());

    // Every setting acts on the skies: with the measurement, the result is that of measuring,
    // bit for bit, on the image and on every third pixel of it; no findings, no messages and
    // no measurement are reported.
    for (const char* mode : {"each", "linked", "luminance"}) {
        for (const auto& [target, clipping] : {std::pair{0.25, 5.0}, std::pair{0.1, 1.5}}) {
            CAPTURE(mode, target, clipping);
            const ParameterSet set = settings(mode, target, clipping, 0.3);
            const std::any& measurement = std::string(mode) == "luminance" ? luminance : channels;
            REQUIRE(stretch().runs_measured(set, measurement));
            Image exact = input;
            stretch().apply(exact, set);
            for (const std::size_t k : {std::size_t{1}, std::size_t{3}}) {
                Image picked = every_kth(input, k);
                ExecutionContext context;
                context.measured = measurement;
                std::size_t reports = 0;
                context.messages = [&](std::string_view) { ++reports; };
                context.findings = [&](const std::any&) { ++reports; };
                context.measurements = [&](const std::any&) { ++reports; };
                stretch().apply(picked, set, context);
                CHECK(identical(picked, every_kth(exact, k)));
                CHECK(reports == 0);
            }
        }
    }

    // The luminance needs its own sky: the channels alone do not serve that mode, and the
    // stretch measures then, as it does with a measurement of another process or none.
    CHECK_FALSE(stretch().runs_measured(settings("luminance"), channels));
    CHECK_FALSE(stretch().runs_measured(settings("each"), std::any(0.5)));
    CHECK_FALSE(stretch().runs_measured(settings("each"), std::any()));
    const Process* curves = starbench::find_process("curves");
    REQUIRE(curves != nullptr);
    CHECK_FALSE(curves->runs_measured(curves->default_parameters(), channels));
    CHECK_THROWS_AS(stretch().runs_measured(curves->default_parameters(), channels),
                    ParameterError);
    Image measuring = every_kth(input, 3);
    ExecutionContext context;
    context.measured = channels;
    std::size_t reports = 0;
    context.measurements = [&](const std::any&) { ++reports; };
    stretch().apply(measuring, settings("luminance"), context);
    CHECK(reports == 1);
    Image own = every_kth(input, 3);
    stretch().apply(own, settings("luminance"));
    CHECK(identical(measuring, own));
    // A measurement of an image with other channels is not used either.
    Image mono = linear_sky(40, 30, 1, 22);
    Image measured_mono = mono;
    context.measured = luminance;
    reports = 0;
    stretch().apply(measured_mono, settings("each"), context);
    CHECK(reports == 1);
}

TEST_CASE("statistical_stretch leaves a composite whose sky is at white as it is",
          "[statistical_stretch][composite][document]") {
    // The sky of one channel at 1.25; and three channels below 1 of which every pixel has two
    // bright ones, so that the luminance alone is at white.
    Image channel = linear_sky(101, 61, 3, 5);
    std::fill(channel.plane(1).begin(), channel.plane(1).end(), 1.25F);
    channel.at(5, 5, 0) = -0.25F;
    channel.at(6, 5, 0) = std::numeric_limits<float>::quiet_NaN();
    Image luminance(99, 60, 3);
    for (std::size_t y = 0; y < luminance.height(); ++y) {
        for (std::size_t x = 0; x < luminance.width(); ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                luminance.at(x, y, c) = x % 3 == c ? 8.0F : 0.5F;
            }
        }
    }
    const std::vector<std::string> said{"Statistical Stretch: the sky is at or above white, so "
                                        "the image is left as it is."};
    struct Case {
        const Image* image;
        const char* mode;
    };
    for (const Case& each : {Case{&channel, "each"}, Case{&channel, "linked"},
                             Case{&channel, "luminance"}, Case{&luminance, "luminance"}}) {
        CAPTURE(each.mode, each.image == &luminance);
        const ParameterSet set = settings(each.mode);
        CHECK_THAT(message_from(*each.image, set), ContainsSubstring("is at or above 1"));

        std::vector<std::string> cautions;
        std::vector<std::string> messages;
        std::any measured;
        ExecutionContext context;
        context.composite = true;
        context.cautions = [&](std::string_view text) { cautions.emplace_back(text); };
        context.messages = [&](std::string_view text) { messages.emplace_back(text); };
        context.measurements = [&](const std::any& found) { measured = found; };
        Image layer = *each.image;
        stretch().apply(layer, set, context);
        CHECK(identical(layer, *each.image));
        CHECK(cautions == said);
        CHECK(messages.empty());

        // With what was measured, on a part of the image, and in every mode it serves.
        for (const char* mode : {"each", "linked", "luminance"}) {
            const ParameterSet other = settings(mode);
            if (each.image == &luminance && std::string(mode) != "luminance") {
                continue; // the channels alone have a sky below white
            }
            if (!stretch().runs_measured(other, measured)) {
                continue;
            }
            CAPTURE(mode);
            ExecutionContext preview;
            preview.composite = true;
            preview.measured = measured;
            Image part = every_kth(*each.image, 3);
            const Image before = part;
            stretch().apply(part, other, preview);
            CHECK(identical(part, before));
            // Without the composite below a layer the same measurement refuses the image.
            preview.composite = false;
            Image refused = *each.image;
            CHECK_THROWS_AS(stretch().apply(refused, other, preview), ProcessError);
        }
        starbench::test::on_each_device([&](GpuDevice& device) {
            ExecutionContext on_device;
            on_device.composite = true;
            on_device.gpu.device = &device;
            Image computed = *each.image;
            stretch().apply(computed, set, on_device);
            CHECK(identical(computed, *each.image));
        });
    }
}

TEST_CASE("statistical_stretch reports the same for a composite with a sky below white",
          "[statistical_stretch][composite]") {
    const Image input = linear_sky(97, 61, 3, 21);
    for (const char* mode : {"each", "linked", "luminance"}) {
        CAPTURE(mode);
        // A target below the sky, so that there are cautions too.
        const ParameterSet set = settings(mode, 0.01, 0.5);
        const auto reports = [&](bool composite) {
            std::vector<std::string> texts;
            ExecutionContext context;
            context.composite = composite;
            context.cautions = [&](std::string_view text) {
                texts.push_back("!" + std::string(text));
            };
            context.messages = [&](std::string_view text) { texts.emplace_back(text); };
            Image image = input;
            stretch().apply(image, set, context);
            return texts;
        };
        const std::vector<std::string> plain = reports(false);
        CHECK_FALSE(plain.empty());
        CHECK(reports(true) == plain);
    }
}

TEST_CASE("The stretches render as a layer over a composite above white",
          "[statistical_stretch][auto_stretch][balanced_stretch][composite][document]") {
    // Two layers of 0.7 added give 1.4: every stretch as a layer above them leaves that.
    Image half(40, 30, 1);
    std::fill(half.samples().begin(), half.samples().end(), 0.7F);
    for (const char* identifier :
         {"auto_stretch", "balanced_stretch", "statistical_stretch", "detail_preserving_stretch"}) {
        CAPTURE(identifier);
        const Process* process = starbench::find_process(identifier);
        REQUIRE(process != nullptr);
        starbench::Document document(half);
        starbench::NewPixelLayer adding;
        adding.blend_mode = starbench::BlendMode::add;
        document.add_pixel_layer(half, "Light", 1, adding);
        const auto below = document.render();
        REQUIRE(below->at(0, 0) > 1.0F);
        document.add_adjustment_layer(*process, process->default_parameters(), "Stretch", 2);
        CHECK(identical(*document.render(), *below));
    }
}
