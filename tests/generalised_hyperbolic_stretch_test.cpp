// SPDX-License-Identifier: GPL-3.0-or-later

// generalised_hyperbolic_stretch. The expected values of the curve were computed independently,
// with Python's mpmath at 50 significant digits, from the direct formulas of the base function
// (powers and exponentials, without the log1p and expm1 forms the engine uses), the mirror at
// the symmetry point, the straight pieces and the normalisation.

#include "processes/hyperbolic_curve.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/stretch_curve.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Process;
using starbench::detail::HyperbolicCurve;

namespace {

/// The options of the parameter curve, in their order.
const std::vector<std::string> curve_types{"generalised_hyperbolic", "midtone_transfer", "arcsinh",
                                           "power_law", "linear"};

const Process& stretch() {
    const Process* process = starbench::find_process("generalised_hyperbolic_stretch");
    REQUIRE(process != nullptr);
    return *process;
}

struct Settings {
    double s;
    double b;
    double sp;
    double lp;
    double hp;
};

ParameterSet parameters(const Settings& settings, bool keep_colour = false, bool inverse = false) {
    ParameterSet set = stretch().default_parameters();
    set.set("stretch_factor", settings.s);
    set.set("local_intensity", settings.b);
    set.set("symmetry_point", settings.sp);
    set.set("shadow_protection", settings.lp);
    set.set("highlight_protection", settings.hp);
    set.set("keep_colour", keep_colour);
    set.set("inverse", inverse);
    return set;
}

HyperbolicCurve curve(const Settings& settings) {
    return {settings.s, settings.b, settings.sp, settings.lp, settings.hp};
}

/// A one-row image with the given samples in each of its channels.
Image row(const std::vector<float>& samples, std::size_t channels = 1) {
    Image image(samples.size(), 1, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t i = 0; i < samples.size(); ++i) {
            image.at(i, 0, c) = samples[i];
        }
    }
    return image;
}

/// Settings over the whole range of the parameters, for the tests of shape.
std::vector<Settings> grid() {
    std::vector<Settings> list;
    for (const double s : {0.001, 0.5, 2.0, 5.0, 10.0, 20.0}) {
        for (const double b : {-5.0, -2.0, -1.0, -0.5, 0.0, 0.5, 1.0, 3.0, 15.0}) {
            for (const auto& [sp, lp, hp] :
                 {std::array{0.0, 0.0, 1.0}, std::array{0.1, 0.0, 1.0}, std::array{0.02, 0.01, 0.4},
                  std::array{0.5, 0.3, 0.7}, std::array{1.0, 0.5, 1.0},
                  std::array{0.25, 0.25, 0.25}}) {
                list.push_back(Settings{s, b, sp, lp, hp});
            }
        }
    }
    return list;
}

} // namespace

TEST_CASE("generalised_hyperbolic_stretch declares its parameters", "[hyperbolic_stretch]") {
    const auto& declaration = stretch().declaration();
    CHECK(declaration.label == "Generalised Hyperbolic Stretch");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.keeps_linearity);
    std::vector<std::string> identifiers;
    for (const auto& parameter : declaration.parameters) {
        identifiers.push_back(parameter.identifier);
    }
    // Each parameter of a target followed by the same of the red, green and blue channel.
    std::vector<std::string> expected;
    for (const char* name : {"curve", "stretch_factor", "local_intensity", "symmetry_point",
                             "shadow_protection", "highlight_protection", "black_point"}) {
        for (const char* suffix : {"", "_red", "_green", "_blue"}) {
            expected.push_back(std::string(name) + suffix);
        }
    }
    expected.emplace_back("keep_colour");
    expected.emplace_back("inverse");
    CHECK(identifiers == expected);
    CHECK(starbench::stretch_target_parameters("generalised_hyperbolic_stretch") ==
          std::vector<std::string>{"curve", "stretch_factor", "local_intensity", "symmetry_point",
                                   "shadow_protection", "highlight_protection", "black_point"});
    const auto* curve = std::get_if<starbench::ChoiceParameter>(&declaration.parameters[0].kind);
    REQUIRE(curve != nullptr);
    std::vector<std::string> options;
    for (const auto& option : curve->options) {
        options.push_back(option.identifier);
    }
    CHECK(options == curve_types);
    CHECK(curve->default_value == "generalised_hyperbolic");
    // The points have seven decimals; none of them is folded away.
    for (const char* point :
         {"symmetry_point", "shadow_protection", "highlight_protection", "black_point"}) {
        CAPTURE(point);
        const auto* parameter = declaration.find_parameter(point);
        REQUIRE(parameter != nullptr);
        CHECK(std::get<starbench::RealParameter>(parameter->kind).decimals == 7);
        CHECK_FALSE(parameter->advanced);
    }
    // Which parameter each curve uses.
    const auto used = [&](const char* identifier, const std::string& type) {
        ParameterSet set = stretch().default_parameters();
        set.set("curve", type);
        return starbench::parameter_used(*declaration.find_parameter(identifier), set);
    };
    for (const std::string& type : curve_types) {
        CAPTURE(type);
        const bool linear = type == "linear";
        CHECK(used("stretch_factor", type) == !linear);
        CHECK(used("local_intensity", type) == (type == "generalised_hyperbolic"));
        CHECK(used("symmetry_point", type) == !linear);
        CHECK(used("shadow_protection", type) == !linear);
        CHECK(used("highlight_protection", type) == !linear);
        CHECK(used("black_point", type) == linear);
        CHECK(used("keep_colour", type));
        CHECK(used("inverse", type));
    }
    const ParameterSet defaults = stretch().default_parameters();
    CHECK(defaults.choice("curve") == "generalised_hyperbolic");
    CHECK(defaults.real("black_point") == 0.0);
    CHECK(defaults.real("stretch_factor") == 0.0);
    CHECK(defaults.real("symmetry_point") == 0.0);
    CHECK(defaults.real("shadow_protection") == 0.0);
    CHECK(defaults.real("highlight_protection") == 1.0);
    CHECK_FALSE(defaults.boolean("keep_colour"));
    CHECK_FALSE(defaults.boolean("inverse"));
}

TEST_CASE("generalised_hyperbolic_stretch refuses parameters out of range and out of order",
          "[hyperbolic_stretch]") {
    ParameterSet set = stretch().default_parameters();
    CHECK_THROWS_AS(set.set("stretch_factor", -0.1), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("stretch_factor", 20.5), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("local_intensity", -5.5), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("local_intensity", 15.5), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("symmetry_point", 1.1), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("highlight_protection", -0.1), starbench::ParameterError);

    set = parameters({2.0, 0.0, 0.3, 0.4, 1.0});
    const auto low = stretch().check(set);
    REQUIRE(low);
    CHECK_THAT(*low, ContainsSubstring("shadow protection (0.4)") &&
                         ContainsSubstring("symmetry point (0.3)"));
    set = parameters({2.0, 0.0, 0.3, 0.0, 0.2});
    const auto high = stretch().check(set);
    REQUIRE(high);
    CHECK_THAT(*high, ContainsSubstring("highlight protection (0.2)"));
    Image image = row({0.1F, 0.2F});
    const Image before = image;
    CHECK_THROWS_AS(stretch().apply(image, set), starbench::ProcessError);
    CHECK(starbench::test::identical(image, before));
    // The curve for drawing says the same.
    const std::array<double, 1> x{0.5};
    CHECK_THROWS_AS(starbench::hyperbolic_stretch_values(set, x), std::invalid_argument);
}

TEST_CASE("generalised_hyperbolic_stretch gives the values computed with high precision",
          "[hyperbolic_stretch]") {
    struct Case {
        Settings settings;
        std::array<double, 7> expected;
    };
    const std::array<double, 7> xs{0.0, 0.003, 0.05, 0.2, 0.45, 0.75, 0.95};
    // From mpmath at 50 digits (see the top of the file), rounded to 17 digits.
    const std::vector<Case> cases{
        {{3.0, 0.0, 0.25, 0.0, 1.0},
         {0.0, 0.00025057931408303668, 0.006790089474081264, 0.18911175506135485,
          0.98895788371103275, 0.99996429346149477, 0.99999951302820033}},
        {{5.0, 2.0, 0.1, 0.02, 0.6},
         {0.0, 0.0020459991883988756, 0.042048555021151303, 0.92574833739999145,
          0.97264761217929588, 0.98850390862880432, 0.99770078172576086}},
        {{2.0, -1.0, 0.3, 0.1, 0.9},
         {0.0, 0.0029930240749985817, 0.049883734583309695, 0.21685528677947425,
          0.63163634856045573, 0.87437907758664537, 0.97649171617392606}},
        {{4.0, -2.5, 0.05, 0.0, 0.8},
         {0.0, 0.0054068716314001444, 0.12059781928842676, 0.38310382223634508, 0.62358409429868337,
          0.84065690922574813, 0.96821799108602279}},
        {{1.0, 1.0, 0.5, 0.2, 0.7},
         {0.0, 0.002176851285927229, 0.036280854765453816, 0.14512341906181527, 0.39828835742603617,
          0.76923278316816312, 0.95384655663363262}},
        {{8.0, 12.0, 0.01, 0.005, 0.3},
         {0.0, 0.031158928534277669, 0.82989911025793208, 0.89407113475573179, 0.92936461534366795,
          0.96789300697439452, 0.9935786013948789}},
    };
    for (const Case& c : cases) {
        CAPTURE(c.settings.s, c.settings.b, c.settings.sp, c.settings.lp, c.settings.hp);
        const auto values = starbench::hyperbolic_stretch_values(parameters(c.settings), xs);
        Image image(xs.size(), 1, 1);
        for (std::size_t i = 0; i < xs.size(); ++i) {
            image.at(i, 0) = static_cast<float>(xs[i]);
        }
        stretch().apply(image, parameters(c.settings));
        for (std::size_t i = 0; i < xs.size(); ++i) {
            CAPTURE(xs[i]);
            // Double precision through a few logarithms and exponentials.
            CHECK_THAT(values[i], WithinAbs(c.expected[i], 1e-13));
            // The process: the sample rounded to a float on the way in (0.003 and the others are
            // no floats; the slope is at most about 40 here) and the result rounded once.
            const double in = static_cast<double>(static_cast<float>(xs[i]));
            const std::array<double, 1> at{in};
            const double exact =
                starbench::hyperbolic_stretch_values(parameters(c.settings), at)[0];
            CHECK(image.at(i, 0) == static_cast<float>(exact));
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the base functions join continuously",
          "[hyperbolic_stretch]") {
    // At b = 0 (exponential) from both sides, and at b = -1 (logarithmic) from both sides: the
    // values just beside the join agree with the value at it to the order of the distance.
    for (const double s : {0.01, 1.0, 5.0, 12.0}) {
        for (const double t : {1e-6, 0.01, 0.3, 1.0}) {
            CAPTURE(s, t);
            const HyperbolicCurve at_zero(s, 0.0, 0.0, 0.0, 1.0);
            const HyperbolicCurve at_minus_one(s, -1.0, 0.0, 0.0, 1.0);
            const double zero = at_zero.base(t);
            const double minus_one = at_minus_one.base(t);
            const double d = std::expm1(s);
            CHECK_THAT(zero, WithinAbs(-std::expm1(-d * t), 1e-15 * std::max(1.0, zero)));
            CHECK_THAT(minus_one, WithinAbs(std::log1p(d * t), 1e-15 * std::max(1.0, minus_one)));
            for (const double offset : {1e-12, 1e-9, 1e-6}) {
                CAPTURE(offset);
                // The base function changes with b by about its size times D t; the joins are
                // continuous if the difference falls with the offset.
                const double bound = 10.0 * offset * std::max(1.0, d * t) * std::max(1.0, zero);
                CHECK_THAT(HyperbolicCurve(s, offset, 0.0, 0.0, 1.0).base(t),
                           WithinAbs(zero, bound));
                CHECK_THAT(HyperbolicCurve(s, -offset, 0.0, 0.0, 1.0).base(t),
                           WithinAbs(zero, bound));
                const double log_bound =
                    10.0 * offset * std::max(1.0, d * t) * std::max(1.0, minus_one * minus_one);
                CHECK_THAT(HyperbolicCurve(s, -1.0 + offset, 0.0, 0.0, 1.0).base(t),
                           WithinAbs(minus_one, log_bound));
                CHECK_THAT(HyperbolicCurve(s, -1.0 - offset, 0.0, 0.0, 1.0).base(t),
                           WithinAbs(minus_one, log_bound));
                // The slopes join as well.
                CHECK_THAT(HyperbolicCurve(s, offset, 0.0, 0.0, 1.0).slope(t),
                           WithinAbs(at_zero.slope(t), bound * d));
                CHECK_THAT(HyperbolicCurve(s, -offset, 0.0, 0.0, 1.0).slope(t),
                           WithinAbs(at_zero.slope(t), bound * d));
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the slope is the derivative of the base function",
          "[hyperbolic_stretch]") {
    for (const double b : {-4.0, -1.0, -0.3, 0.0, 0.7, 1.0, 6.0}) {
        for (const double t : {0.0, 0.05, 0.4}) {
            CAPTURE(b, t);
            const HyperbolicCurve c(2.0, b, 0.0, 0.0, 1.0);
            constexpr double h = 1e-6;
            const double difference =
                (c.base(t + h) - c.base(std::max(0.0, t - h))) / (t + h - std::max(0.0, t - h));
            CHECK_THAT(c.slope(t), WithinAbs(difference, 1e-4 * c.slope(0.0)));
        }
        // g(0) = D.
        CHECK_THAT(HyperbolicCurve(2.0, b, 0.0, 0.0, 1.0).slope(0.0),
                   WithinAbs(std::expm1(2.0), 1e-14));
    }
}

TEST_CASE("generalised_hyperbolic_stretch: 0 and 1 stay, monotonic, within 0..1, steepest at "
          "the symmetry point",
          "[hyperbolic_stretch]") {
    for (const Settings& settings : grid()) {
        CAPTURE(settings.s, settings.b, settings.sp, settings.lp, settings.hp);
        const HyperbolicCurve c = curve(settings);
        CHECK(c(0.0) == 0.0);
        CHECK_THAT(c(1.0), WithinAbs(1.0, 1e-15));
        double before = 0.0;
        constexpr int steps = 2000;
        double steepest = 0.0;
        double steepest_at = 0.0;
        int falling = 0;
        int outside = 0;
        for (int i = 1; i <= steps; ++i) {
            const double x = static_cast<double>(i) / steps;
            const double value = c(x);
            falling += value < before ? 1 : 0;
            outside += value > 1.0 + 1e-15 ? 1 : 0;
            const double gain = value - before;
            if (gain > steepest) {
                steepest = gain;
                steepest_at = x;
            }
            before = value;
        }
        CHECK(falling == 0);
        CHECK(outside == 0);
        // The steepest step of the grid touches the symmetry point. With LP = SP = HP the curve
        // is a straight line, steep everywhere alike.
        if (settings.s >= 0.5 && settings.lp < settings.hp) {
            CHECK(std::abs(steepest_at - settings.sp) <= 1.0 / steps + 1e-12);
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: straight beyond the protections",
          "[hyperbolic_stretch]") {
    for (const Settings settings :
         {Settings{3.0, 1.0, 0.3, 0.1, 0.6}, Settings{6.0, -2.0, 0.2, 0.05, 0.5}}) {
        CAPTURE(settings.b);
        const HyperbolicCurve c = curve(settings);
        // Equal steps give equal changes below LP and above HP, and the slope there is that of
        // the curve at LP and at HP.
        const double lp = settings.lp;
        const double low_slope = (c(0.8 * lp) - c(0.2 * lp)) / (0.6 * lp);
        CHECK_THAT((c(0.5 * lp) - c(0.2 * lp)) / (0.3 * lp),
                   WithinAbs(low_slope, 1e-11 * low_slope));
        constexpr double h = 1e-7;
        CHECK_THAT((c(settings.lp + h) - c(settings.lp)) / h,
                   WithinAbs(low_slope, 1e-4 * low_slope));
        const double high_slope = (c(0.95) - c(0.7)) / 0.25;
        CHECK_THAT((c(0.8) - c(0.7)) / 0.1, WithinAbs(high_slope, 1e-12 * high_slope));
        CHECK_THAT((c(settings.hp) - c(settings.hp - h)) / h,
                   WithinAbs(high_slope, 1e-4 * high_slope));
        // Inside, it is no straight line.
        const double inner = (c(settings.sp + 0.1) - c(settings.sp)) / 0.1;
        CHECK(std::abs(inner - (c(settings.sp + 0.2) - c(settings.sp + 0.1)) / 0.1) > 1e-3 * inner);
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the inverse undoes the curve", "[hyperbolic_stretch]") {
    for (const Settings& settings : grid()) {
        if (settings.s > 10.0) {
            // There the curve is level in double precision over part of the range, where no
            // inverse can find the x back.
            continue;
        }
        CAPTURE(settings.s, settings.b, settings.sp, settings.lp, settings.hp);
        const HyperbolicCurve c = curve(settings);
        // The steepest slope of the normalised curve, at SP: errors of x grow by it in f(x).
        const double near_low = std::max(0.0, settings.sp - 1e-9);
        const double near_high = std::min(1.0, settings.sp + 1e-9);
        const double steepest = (c(near_high) - c(near_low)) / (near_high - near_low);
        double worst_back = 0.0;
        double worst_forth = 0.0;
        for (int i = 0; i <= 200; ++i) {
            const double x = static_cast<double>(i) / 200.0;
            const double y = c(x);
            // Where the curve is flat (slope below 1), errors in y grow by 1/slope in x.
            constexpr double h = 1e-6;
            const double slope = std::max((c(std::min(1.0, x + h)) - c(std::max(0.0, x - h))) /
                                              (std::min(1.0, x + h) - std::max(0.0, x - h)),
                                          1e-300);
            worst_back = std::max(worst_back, std::abs(c.inverse(y) - x) / (1e-12 + 1e-14 / slope));
            worst_forth = std::max(worst_forth, std::abs(c(c.inverse(x)) - x));
        }
        // Relative to the tolerance: below 1 passes.
        CHECK(worst_back <= 1.0);
        CHECK(worst_forth <= 1e-12 + 1e-15 * steepest);
    }
    // The process: inverse after the curve gives the image back to float precision.
    const Settings settings{4.0, 1.5, 0.08, 0.02, 0.7};
    Image image = starbench::test::varied_image(64, 48, 3, 4);
    for (float& sample : image.samples()) {
        sample = std::isfinite(sample) ? std::clamp(sample, 0.0F, 1.0F) : sample;
    }
    const Image original = image;
    stretch().apply(image, parameters(settings));
    stretch().apply(image, parameters(settings, false, true));
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        const float before = original.samples()[i];
        CAPTURE(i, before);
        if (std::isnan(before)) {
            CHECK(std::isnan(image.samples()[i]));
        } else {
            // The float result of the stretch carries 6e-8 of error; the inverse multiplies it
            // by at most 1/slope, which is below 40 on this curve.
            CHECK_THAT(image.samples()[i], WithinAbs(before, 3e-6));
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch with stretch factor 0 changes nothing",
          "[hyperbolic_stretch]") {
    Image image = starbench::test::varied_image(101, 67, 3);
    starbench::test::add_special_values(image);
    const Image original = image;
    stretch().apply(image, stretch().default_parameters());
    CHECK(starbench::test::identical(image, original));
    for (const bool keep_colour : {false, true}) {
        for (const bool inverse : {false, true}) {
            image = original;
            stretch().apply(image, parameters({0.0, 3.0, 0.2, 0.1, 0.9}, keep_colour, inverse));
            CHECK(starbench::test::identical(image, original));
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch keeps pixels without a value and infinities",
          "[hyperbolic_stretch]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    for (const bool keep_colour : {false, true}) {
        for (const bool inverse : {false, true}) {
            CAPTURE(keep_colour, inverse);
            Image image = row({nan, 0.1F, infinity, -infinity, 0.5F}, 3);
            image.at(1, 0, 1) = nan;
            stretch().apply(image, parameters({3.0, 1.0, 0.1, 0.0, 1.0}, keep_colour, inverse));
            for (std::size_t c = 0; c < 3; ++c) {
                CHECK(std::isnan(image.at(0, 0, c)));
            }
            CHECK(std::isnan(image.at(1, 0, 1)));
            CHECK(std::isfinite(image.at(1, 0, 0)));
            CHECK(image.at(2, 0, 0) == infinity);
            CHECK(image.at(3, 0, 0) == -infinity);
            CHECK(std::isfinite(image.at(4, 0, 2)));
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch keeps the colour only in the colour mode",
          "[hyperbolic_stretch]") {
    Image image = row({0.0F, 0.0F}, 3);
    const std::array<float, 3> faint{0.02F, 0.01F, 0.005F};
    const std::array<float, 3> bright{0.9F, 0.5F, 0.2F};
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(0, 0, c) = faint[c];
        image.at(1, 0, c) = bright[c];
    }
    const Settings settings{5.0, 1.0, 0.01, 0.0, 1.0};
    const HyperbolicCurve c = curve(settings);

    Image channels = image;
    stretch().apply(channels, parameters(settings, false));
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(channels.at(0, 0, i) == static_cast<float>(c(static_cast<double>(faint[i]))));
    }

    Image colour = image;
    stretch().apply(colour, parameters(settings, true));
    // The faint pixel: every channel times f(I) / I with I the mean of the channels.
    const double mean = (0.02 + 0.01 + 0.005) / 3.0;
    const double mean_float = (static_cast<double>(faint[0]) + static_cast<double>(faint[1]) +
                               static_cast<double>(faint[2])) /
                              3.0;
    CHECK_THAT(mean_float, WithinAbs(mean, 1e-9));
    const double factor = c(mean_float) / mean_float;
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(colour.at(0, 0, i) == static_cast<float>(static_cast<double>(faint[i]) * factor));
    }
    // The ratios of the bright pixel stay, its brightest channel at white.
    CHECK(colour.at(1, 0, 0) == 1.0F);
    CHECK_THAT(static_cast<double>(colour.at(1, 0, 1)) / colour.at(1, 0, 0),
               WithinAbs(0.5 / 0.9, 1e-6));
    CHECK_THAT(static_cast<double>(colour.at(1, 0, 2)) / colour.at(1, 0, 0),
               WithinAbs(0.2 / 0.9, 1e-6));
    // A mono image is the same in both modes.
    Image mono = starbench::test::varied_image(31, 17, 1, 3);
    Image mono_colour = mono;
    stretch().apply(mono, parameters(settings, false));
    stretch().apply(mono_colour, parameters(settings, true));
    CHECK(starbench::test::identical(mono, mono_colour));
}

TEST_CASE("generalised_hyperbolic_stretch does not depend on the number of threads",
          "[hyperbolic_stretch]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        Image original = starbench::test::varied_image(613, 409, channels, 8);
        starbench::test::add_special_values(original);
        for (const bool keep_colour : {false, true}) {
            for (const bool inverse : {false, true}) {
                CAPTURE(channels, keep_colour, inverse);
                const ParameterSet set =
                    parameters({6.0, 2.0, 0.05, 0.01, 0.8}, keep_colour, inverse);
                Image single = original;
                ExecutionContext one_thread;
                one_thread.thread_limit = 1;
                stretch().apply(single, set, one_thread);
                for (const unsigned threads : {2U, 7U, cores, 0U}) {
                    CAPTURE(threads);
                    Image multi = original;
                    ExecutionContext context;
                    context.thread_limit = threads;
                    stretch().apply(multi, set, context);
                    CHECK(starbench::test::identical(single, multi));
                }
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch stops when cancelled", "[hyperbolic_stretch]") {
    const Image original = starbench::test::varied_image(512, 512, 3);
    for (const bool keep_colour : {false, true}) {
        CAPTURE(keep_colour);
        std::atomic<bool> cancel{false};
        ExecutionContext context;
        context.thread_limit = 1;
        context.cancel = &cancel;
        std::size_t reports = 0;
        context.progress = [&](double) {
            ++reports;
            cancel = true;
        };
        Image image = original;
        CHECK_THROWS_AS(
            stretch().apply(image, parameters({3.0, 1.0, 0.1, 0.0, 1.0}, keep_colour), context),
            starbench::ProcessCancelled);
        CHECK(reports == 1);
        CHECK(starbench::test::identical(image, original));
    }
}

TEST_CASE("midtone_stretch_values gives the curve of the process", "[midtone_stretch]") {
    const Process* midtone = starbench::find_process("midtone_stretch");
    REQUIRE(midtone != nullptr);
    ParameterSet set = midtone->default_parameters();
    set.set("black_point", 0.01);
    set.set("midtone", 0.05);
    set.set("white_point", 0.9);
    const std::vector<double> xs{-0.5, 0.0, 0.005, 0.01, 0.05, 0.3, 0.9, 1.0, 2.0};
    const auto values = starbench::midtone_stretch_values(set, xs);
    Image image(xs.size(), 1, 1);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        image.at(i, 0) = static_cast<float>(xs[i]);
    }
    midtone->apply(image, set);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        CAPTURE(xs[i]);
        CHECK(values[i] == static_cast<double>(image.at(i, 0)));
    }
    set.set("white_point", 0.005);
    CHECK_THROWS_AS(starbench::midtone_stretch_values(set, xs), std::invalid_argument);
}

// --- The kinds of curve -------------------------------------------------------------------------

namespace {

using starbench::detail::CurveBase;

/// The base functions other than the generalised hyperbolic one, which the tests above cover.
constexpr std::array<CurveBase, 3> other_bases{CurveBase::midtone_transfer, CurveBase::arcsinh,
                                               CurveBase::power_law};

HyperbolicCurve curve(const Settings& settings, CurveBase base) {
    return {settings.s, settings.b, settings.sp, settings.lp, settings.hp, base};
}

/// The option of the parameter curve for a base function.
std::string option(CurveBase base) {
    switch (base) {
    case CurveBase::generalised_hyperbolic:
        return "generalised_hyperbolic";
    case CurveBase::midtone_transfer:
        return "midtone_transfer";
    case CurveBase::arcsinh:
        return "arcsinh";
    case CurveBase::power_law:
        return "power_law";
    }
    return {};
}

ParameterSet parameters(const Settings& settings, const std::string& type, bool keep_colour = false,
                        bool inverse = false) {
    ParameterSet set = parameters(settings, keep_colour, inverse);
    set.set("curve", type);
    return set;
}

ParameterSet linear(double black_point, bool keep_colour = false, bool inverse = false) {
    ParameterSet set = stretch().default_parameters();
    set.set("curve", std::string("linear"));
    set.set("black_point", black_point);
    set.set("keep_colour", keep_colour);
    set.set("inverse", inverse);
    return set;
}

} // namespace

TEST_CASE("generalised_hyperbolic_stretch: every curve keeps 0 and 1 and rises",
          "[hyperbolic_stretch]") {
    for (const CurveBase base : other_bases) {
        for (const Settings& settings : grid()) {
            CAPTURE(option(base), settings.s, settings.sp, settings.lp, settings.hp);
            const HyperbolicCurve c = curve(settings, base);
            CHECK(c(0.0) == 0.0);
            CHECK_THAT(c(1.0), WithinAbs(1.0, 1e-15));
            // Rising, also where the double precision makes it level; strictly rising where the
            // stretch is moderate (stronger ones, and the power law soonest, reach their bounds
            // within a double near the ends).
            constexpr int steps = 400;
            int falling = 0;
            int level = 0;
            double before = 0.0;
            for (int i = 1; i <= steps; ++i) {
                const double value = c(static_cast<double>(i) / steps);
                falling += value < before ? 1 : 0;
                level += value <= before ? 1 : 0;
                before = value;
            }
            CHECK(falling == 0);
            if (settings.s <= (base == CurveBase::power_law ? 0.5 : 2.0)) {
                CHECK(level == 0);
                // The slope of the base function is positive within its range.
                for (const double t : {0.0, 0.1, 0.5, 0.9}) {
                    CHECK(c.slope(t) > 0.0);
                }
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: every curve has a continuous slope",
          "[hyperbolic_stretch]") {
    // At the symmetry point and at both protections, the slopes from the left and from the right
    // agree; the one-sided quotients differ by the order of the curvature times h.
    for (const CurveBase base : {CurveBase::generalised_hyperbolic, CurveBase::midtone_transfer,
                                 CurveBase::arcsinh, CurveBase::power_law}) {
        for (const Settings& settings :
             {Settings{1.0, 2.0, 0.2, 0.05, 0.6}, Settings{3.0, -1.5, 0.35, 0.3, 0.5},
              Settings{5.0, 0.0, 0.1, 0.02, 0.2}}) {
            CAPTURE(option(base), settings.s, settings.b);
            const HyperbolicCurve c = curve(settings, base);
            for (const double x : {settings.lp, settings.sp, settings.hp}) {
                CAPTURE(x);
                constexpr double h = 1e-7;
                const double right = (c(x + h) - c(x)) / h;
                const double left = (c(x) - c(x - h)) / h;
                REQUIRE(right > 0.0);
                CHECK_THAT(right, WithinAbs(left, 2e-3 * right + 1e-8));
                // The curve itself does not jump.
                CHECK_THAT(c(x + 1e-12), WithinAbs(c(x), 1e-9));
                CHECK_THAT(c(x - 1e-12), WithinAbs(c(x), 1e-9));
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the published base functions", "[hyperbolic_stretch]") {
    for (const double s : {0.5, 2.0, 6.0}) {
        CAPTURE(s);
        const double d = std::expm1(s);
        // The slopes at the symmetry point as published: D, 2D + 1, D and 1 + D.
        CHECK_THAT(HyperbolicCurve(s, 0.0, 0.0, 0.0, 1.0).slope(0.0), WithinAbs(d, 1e-12 * d));
        CHECK_THAT(HyperbolicCurve(s, 0.0, 0.0, 0.0, 1.0, CurveBase::midtone_transfer).slope(0.0),
                   WithinAbs(2.0 * d + 1.0, 1e-12 * d));
        CHECK_THAT(HyperbolicCurve(s, 0.0, 0.0, 0.0, 1.0, CurveBase::arcsinh).slope(0.0),
                   WithinAbs(d, 1e-12 * d));
        CHECK_THAT(HyperbolicCurve(s, 0.0, 0.0, 0.0, 1.0, CurveBase::power_law).slope(0.0),
                   WithinAbs(1.0 + d, 1e-12 * d));
        // With the symmetry point at 0 and no protection the curves are the functions
        // themselves, written here directly: the midtone transfer function with m = 1 / (2 (D +
        // 1)), which takes m to 1/2, asinh(D x) / asinh(D) and 1 - (1 - x)^(1 + D).
        const double m = 0.5 / (d + 1.0);
        const HyperbolicCurve midtone(s, 0.0, 0.0, 0.0, 1.0, CurveBase::midtone_transfer);
        const HyperbolicCurve arcsinh(s, 0.0, 0.0, 0.0, 1.0, CurveBase::arcsinh);
        const HyperbolicCurve power(s, 0.0, 0.0, 0.0, 1.0, CurveBase::power_law);
        CHECK_THAT(midtone(m), WithinAbs(0.5, 1e-14));
        for (const double x : {0.001, 0.02, 0.3, 0.77, 0.999}) {
            CAPTURE(x);
            CHECK_THAT(midtone(x), WithinAbs((m - 1.0) * x / ((2.0 * m - 1.0) * x - m), 1e-14));
            CHECK_THAT(arcsinh(x), WithinAbs(std::asinh(d * x) / std::asinh(d), 1e-14));
            CHECK_THAT(power(x), WithinAbs(1.0 - std::pow(1.0 - x, 1.0 + d), 1e-14));
        }
        // Mirrored at a symmetry point at 1: f(x) = 1 - G(1 - x) / G(1).
        const HyperbolicCurve mirrored(s, 0.0, 1.0, 0.0, 1.0, CurveBase::arcsinh);
        CHECK_THAT(mirrored(0.25), WithinAbs(1.0 - std::asinh(d * 0.75) / std::asinh(d), 1e-14));
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the inverse of every curve undoes it",
          "[hyperbolic_stretch]") {
    for (const CurveBase base : other_bases) {
        for (const Settings& settings : grid()) {
            if (settings.s > 10.0) {
                continue;
            }
            CAPTURE(option(base), settings.s, settings.sp, settings.lp, settings.hp);
            const HyperbolicCurve c = curve(settings, base);
            const double near_low = std::max(0.0, settings.sp - 1e-9);
            const double near_high = std::min(1.0, settings.sp + 1e-9);
            const double steepest = (c(near_high) - c(near_low)) / (near_high - near_low);
            double worst_back = 0.0;
            double worst_forth = 0.0;
            for (int i = 0; i <= 200; ++i) {
                const double x = static_cast<double>(i) / 200.0;
                const double y = c(x);
                constexpr double h = 1e-6;
                const double slope = std::max((c(std::min(1.0, x + h)) - c(std::max(0.0, x - h))) /
                                                  (std::min(1.0, x + h) - std::max(0.0, x - h)),
                                              1e-300);
                worst_back =
                    std::max(worst_back, std::abs(c.inverse(y) - x) / (1e-12 + 1e-14 / slope));
                worst_forth = std::max(worst_forth, std::abs(c(c.inverse(x)) - x));
            }
            CHECK(worst_back <= 1.0);
            CHECK(worst_forth <= 1e-12 + 1e-15 * steepest);
        }
    }
    // The linear curve gives back what lies above its black point.
    const ParameterSet forth = linear(0.0123);
    const ParameterSet back = linear(0.0123, false, true);
    for (const double x : {0.0123, 0.02, 0.5, 1.0, 1.7}) {
        CAPTURE(x);
        const std::array<double, 1> at{x};
        const std::array<double, 1> stretched{starbench::hyperbolic_stretch_values(forth, at)[0]};
        CHECK_THAT(starbench::hyperbolic_stretch_values(back, stretched)[0], WithinAbs(x, 1e-15));
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the linear curve", "[hyperbolic_stretch]") {
    // By hand, black point 0.2: (x - 0.2) / 0.8, at least 0.
    const ParameterSet set = linear(0.2);
    const std::vector<double> xs{-0.3, 0.0, 0.1, 0.2, 0.5, 0.6, 1.0, 1.5};
    const std::vector<double> expected{0.0, 0.0, 0.0, 0.0, 0.375, 0.5, 1.0, 1.625};
    const auto values = starbench::hyperbolic_stretch_values(set, xs);
    for (std::size_t i = 0; i < xs.size(); ++i) {
        CAPTURE(xs[i]);
        CHECK_THAT(values[i], WithinAbs(expected[i], 1e-15));
    }
    CHECK(values[6] == 1.0);
    // The process: the float sample through the line, rounded once.
    Image image = row({-0.3F, 0.1F, 0.2F, 0.5F, 0.6F, 1.0F, 1.5F});
    const Image before = image;
    stretch().apply(image, set);
    for (std::size_t i = 0; i < image.width(); ++i) {
        const auto x = static_cast<double>(before.at(i, 0));
        CAPTURE(x);
        CHECK(image.at(i, 0) == static_cast<float>(std::max(0.0, (x - 0.2) / 0.8)));
    }
    // Clipping: the samples at or below the black point become black, the others do not.
    Image ramp(400, 1, 1);
    for (std::size_t i = 0; i < 400; ++i) {
        ramp.at(i, 0) = static_cast<float>(i) / 400.0F;
    }
    stretch().apply(ramp, linear(0.25));
    std::size_t black = 0;
    for (const float sample : ramp.samples()) {
        black += sample == 0.0F ? 1U : 0U;
    }
    CHECK(black == 101U);
    // The inverse by hand: 0.2 + 0.8 y.
    const std::array<double, 2> ys{0.375, 0.0};
    const auto back = starbench::hyperbolic_stretch_values(linear(0.2, false, true), ys);
    CHECK_THAT(back[0], WithinAbs(0.5, 1e-15));
    CHECK_THAT(back[1], WithinAbs(0.2, 1e-15));
    // In the colour mode every channel takes the factor of the mean, f(I) / I.
    Image colour = row({0.6F}, 3);
    colour.at(0, 0, 1) = 0.3F;
    colour.at(0, 0, 2) = 0.3F;
    stretch().apply(colour, linear(0.2, true));
    const double mean = (static_cast<double>(0.6F) + 2.0 * static_cast<double>(0.3F)) / 3.0;
    const double factor = (mean - 0.2) / 0.8 / mean;
    CHECK_THAT(colour.at(0, 0, 0), WithinAbs(0.6 * factor, 1e-6));
    CHECK_THAT(colour.at(0, 0, 1), WithinAbs(0.3 * factor, 1e-6));
    // A black point of 0 is no identity: negative samples become 0.
    Image negative = row({-0.5F, 0.25F});
    stretch().apply(negative, linear(0.0));
    CHECK(negative.at(0, 0) == 0.0F);
    CHECK(negative.at(1, 0) == 0.25F);
}

TEST_CASE("generalised_hyperbolic_stretch: parameters a curve does not use change nothing",
          "[hyperbolic_stretch]") {
    Image original = starbench::test::varied_image(57, 31, 3, 5);
    starbench::test::add_special_values(original);
    const auto& declaration = stretch().declaration();
    for (const std::string& type : curve_types) {
        for (const bool keep_colour : {false, true}) {
            CAPTURE(type, keep_colour);
            ParameterSet base = parameters({3.0, 1.0, 0.1, 0.02, 0.8}, type, keep_colour);
            base.set("black_point", 0.05);
            Image expected = original;
            stretch().apply(expected, base);
            for (const auto& parameter : declaration.parameters) {
                if (starbench::parameter_used(parameter, base)) {
                    continue;
                }
                CAPTURE(parameter.identifier);
                const auto& kind = std::get<starbench::RealParameter>(parameter.kind);
                // Another value, which here may also be out of order with the other points.
                ParameterSet changed = base;
                changed.set(parameter.identifier,
                            kind.minimum + 0.93 * (kind.maximum - kind.minimum));
                REQUIRE_FALSE(stretch().check(changed));
                Image result = original;
                stretch().apply(result, changed);
                CHECK(starbench::test::identical(result, expected));
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: every curve handles special samples alike",
          "[hyperbolic_stretch]") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    for (const std::string& type : curve_types) {
        for (const bool inverse : {false, true}) {
            CAPTURE(type, inverse);
            const ParameterSet set = parameters({3.0, 1.0, 0.1, 0.0, 0.5}, type, false, inverse);
            Image image = row({nan, infinity, -infinity, -0.2F, 1.25F});
            stretch().apply(image, set);
            CHECK(std::isnan(image.at(0, 0)));
            CHECK(image.at(1, 0) == infinity);
            const std::vector<double> xs{-0.2, -0.1, 1.0, 1.25, 1.5};
            const auto values = starbench::hyperbolic_stretch_values(set, xs);
            if (type == "linear" && !inverse) {
                // Clipped to black below the black point.
                CHECK(image.at(2, 0) == 0.0F);
                CHECK(image.at(3, 0) == 0.0F);
            } else {
                // The straight pieces continue below 0.
                CHECK(image.at(2, 0) == -infinity);
                CHECK(image.at(3, 0) < 0.0F);
                CHECK_THAT(values[0] / -0.2, WithinAbs(values[1] / -0.1, 1e-9));
            }
            // And above 1.
            CHECK(image.at(4, 0) > 1.0F);
            const double far = (values[4] - values[2]) / 0.5;
            CHECK_THAT((values[3] - values[2]) / 0.25, WithinAbs(far, 1e-9 * far));
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: NaN stays NaN through a very strong stretch",
          "[hyperbolic_stretch]") {
    // The slope below Shadow protection is 0 in double precision there.
    const Settings strong{10.0, 0.0, 0.05, 0.01, 1.0};
    CHECK(std::isnan(curve(strong).inverse(std::numeric_limits<double>::quiet_NaN())));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (const std::string& type : curve_types) {
        for (const bool keep_colour : {false, true}) {
            for (const bool inverse : {false, true}) {
                CAPTURE(type, keep_colour, inverse);
                Image image = row({nan, 0.1F}, 3);
                stretch().apply(image, parameters(strong, type, keep_colour, inverse));
                for (std::size_t c = 0; c < 3; ++c) {
                    CHECK(std::isnan(image.at(0, 0, c)));
                    CHECK(std::isfinite(image.at(1, 0, c)));
                }
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: every curve is independent of the thread count",
          "[hyperbolic_stretch]") {
    Image original = starbench::test::varied_image(301, 211, 3, 9);
    starbench::test::add_special_values(original);
    for (const std::string& type : curve_types) {
        for (const bool keep_colour : {false, true}) {
            for (const bool inverse : {false, true}) {
                CAPTURE(type, keep_colour, inverse);
                ParameterSet set =
                    parameters({4.0, 2.0, 0.05, 0.01, 0.8}, type, keep_colour, inverse);
                set.set("black_point", 0.03);
                Image single = original;
                ExecutionContext one_thread;
                one_thread.thread_limit = 1;
                stretch().apply(single, set, one_thread);
                for (const unsigned threads : {3U, 0U}) {
                    CAPTURE(threads);
                    Image multi = original;
                    ExecutionContext context;
                    context.thread_limit = threads;
                    stretch().apply(multi, set, context);
                    CHECK(starbench::test::identical(single, multi));
                }
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the default curve is the generalised hyperbolic one",
          "[hyperbolic_stretch]") {
    // Chosen or left at its default, the same samples; the other curves give others.
    const Image original = starbench::test::varied_image(64, 40, 3, 6);
    const Settings settings{4.0, 1.5, 0.08, 0.02, 0.7};
    Image by_default = original;
    stretch().apply(by_default, parameters(settings));
    Image chosen = original;
    stretch().apply(chosen, parameters(settings, std::string("generalised_hyperbolic")));
    CHECK(starbench::test::identical(by_default, chosen));
    for (const CurveBase base : other_bases) {
        CAPTURE(option(base));
        Image other = original;
        stretch().apply(other, parameters(settings, option(base)));
        CHECK_FALSE(starbench::test::identical(other, by_default));
        // A stretch factor of 0 leaves the image as it is with every curve.
        Image unchanged = original;
        stretch().apply(unchanged, parameters({0.0, 1.5, 0.08, 0.02, 0.7}, option(base)));
        CHECK(starbench::test::identical(unchanged, original));
    }
}

namespace {

/// Gives a single channel's own stretch (suffix "_red", "_green" or "_blue") the settings.
void set_own(ParameterSet& set, const std::string& suffix, const Settings& settings) {
    set.set("stretch_factor" + suffix, settings.s);
    set.set("local_intensity" + suffix, settings.b);
    set.set("symmetry_point" + suffix, settings.sp);
    set.set("shadow_protection" + suffix, settings.lp);
    set.set("highlight_protection" + suffix, settings.hp);
}

/// The set with only the single channels' stretches of the given one: those of all channels at
/// their defaults, keep colour and inverse kept.
ParameterSet own_only(const ParameterSet& set) {
    ParameterSet own = set;
    for (const std::string& name :
         starbench::stretch_target_parameters("generalised_hyperbolic_stretch")) {
        own.set(name, stretch().default_parameters().value(name));
    }
    return own;
}

/// The set with only the stretch of all channels of the given one.
ParameterSet all_only(const ParameterSet& set) {
    ParameterSet all = set;
    for (const std::string& name :
         starbench::stretch_target_parameters("generalised_hyperbolic_stretch")) {
        for (const char* suffix : {"_red", "_green", "_blue"}) {
            all.set(name + suffix, stretch().default_parameters().value(name + suffix));
        }
    }
    return all;
}

/// The channel of the image as a mono image.
Image plane_image(const Image& image, std::size_t channel) {
    Image mono(image.width(), image.height(), 1);
    const auto plane = image.plane(channel);
    std::copy(plane.begin(), plane.end(), mono.samples().begin());
    return mono;
}

bool same_plane(const Image& image, std::size_t channel, const Image& mono) {
    const auto plane = image.plane(channel);
    const auto expected = mono.samples();
    return std::equal(plane.begin(), plane.end(), expected.begin(), expected.end(),
                      [](float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); });
}

} // namespace

TEST_CASE("generalised_hyperbolic_stretch: the parameters of the single channels",
          "[hyperbolic_stretch]") {
    const auto& declaration = stretch().declaration();
    for (const char* colour : {"red", "green", "blue"}) {
        for (const std::string& name :
             starbench::stretch_target_parameters("generalised_hyperbolic_stretch")) {
            CAPTURE(colour, name);
            const auto* all = declaration.find_parameter(name);
            const auto* own = declaration.find_parameter(name + "_" + colour);
            REQUIRE(own != nullptr);
            CHECK(own->label == all->label + " (" + colour + " channel)");
            CHECK(own->group == all->group);
            CHECK(own->advanced == all->advanced);
            CHECK(own->default_value() == all->default_value());
            // A condition on the curve is one on the channel's own curve.
            CHECK(own->used_when.has_value() == all->used_when.has_value());
            if (all->used_when) {
                CHECK(own->used_when->parameter == "curve_" + std::string(colour));
                CHECK(own->used_when->options == all->used_when->options);
            }
        }
    }
    ParameterSet set = stretch().default_parameters();
    set.set("curve_green", std::string("linear"));
    CHECK(starbench::parameter_used(*declaration.find_parameter("black_point_green"), set));
    CHECK_FALSE(starbench::parameter_used(*declaration.find_parameter("black_point_red"), set));
    CHECK_FALSE(starbench::parameter_used(*declaration.find_parameter("stretch_factor_green"), set));
}

TEST_CASE("generalised_hyperbolic_stretch: a single channel's own stretch alone",
          "[hyperbolic_stretch]") {
    const Image input = starbench::test::varied_image(29, 17, 3, 3);
    const Settings settings{4.0, 1.0, 0.05, 0.01, 0.8};
    for (std::size_t channel = 0; channel < 3; ++channel) {
        CAPTURE(channel);
        const std::string suffix = std::vector<std::string>{"_red", "_green", "_blue"}[channel];
        ParameterSet set = stretch().default_parameters();
        set_own(set, suffix, settings);
        Image result = input;
        stretch().apply(result, set);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            Image expected = plane_image(input, c);
            if (c == channel) {
                stretch().apply(expected, parameters(settings));
            }
            // The other channels are copied, bit for bit.
            CHECK(same_plane(result, c, expected));
        }
        const auto target = static_cast<starbench::StretchTarget>(channel + 1);
        CHECK(starbench::stretch_target_applied(set, target, 3));
        CHECK_FALSE(starbench::stretch_target_applied(set, starbench::StretchTarget::all, 3));
        // The curve drawn for it.
        const std::vector<double> xs{0.0, 0.02, 0.05, 0.3, 1.0};
        CHECK(starbench::hyperbolic_stretch_values(set, xs, target) ==
              starbench::hyperbolic_stretch_values(parameters(settings), xs));
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the single channels first, then all channels",
          "[hyperbolic_stretch]") {
    const Image input = starbench::test::varied_image(41, 23, 3, 7);
    for (const bool keep_colour : {false, true}) {
        CAPTURE(keep_colour);
        ParameterSet set = parameters({3.0, 2.0, 0.04, 0.0, 0.9}, keep_colour);
        set_own(set, "_red", {2.0, 0.0, 0.1, 0.05, 1.0});
        set.set("curve_blue", std::string("linear"));
        set.set("black_point_blue", 0.01);
        Image result = input;
        stretch().apply(result, set);
        // As a step of the single channels' stretches and then one of all channels.
        Image two_steps = input;
        stretch().apply(two_steps, own_only(set));
        stretch().apply(two_steps, all_only(set));
        CHECK(starbench::test::identical(result, two_steps));
        CHECK_FALSE(starbench::stretch_all_channels_first(set));

        // The inverse: in the reverse order, the inverse of all channels first.
        ParameterSet inverse = set;
        inverse.set("inverse", true);
        CHECK(starbench::stretch_all_channels_first(inverse));
        Image undone = result;
        stretch().apply(undone, inverse);
        Image reverse = result;
        stretch().apply(reverse, all_only(inverse));
        stretch().apply(reverse, own_only(inverse));
        CHECK(starbench::test::identical(undone, reverse));
        if (!keep_colour) {
            // It undoes the step where nothing was clipped: samples above the blue black point.
            for (std::size_t c = 0; c < 3; ++c) {
                const auto before = input.plane(c);
                const auto after = undone.plane(c);
                for (std::size_t i = 0; i < before.size(); i += 7) {
                    if (before[i] > 0.02F && before[i] < 0.95F) {
                        CHECK_THAT(after[i], WithinAbs(before[i], 1e-4));
                    }
                }
            }
        }
    }
}

TEST_CASE("generalised_hyperbolic_stretch: the two passes report progress that never goes back",
          "[hyperbolic_stretch]") {
    // The single channels' pass and that of all channels, forwards and inverse, on one thread.
    const Image input = starbench::test::varied_image(256, 256, 3, 5);
    for (const bool inverse : {false, true}) {
        CAPTURE(inverse);
        ParameterSet set = parameters({3.0, 2.0, 0.04, 0.0, 0.9}, false, inverse);
        set_own(set, "_red", {2.0, 0.0, 0.1, 0.05, 1.0});
        std::vector<double> fractions;
        ExecutionContext context;
        context.thread_limit = 1;
        context.progress = [&](double fraction) { fractions.push_back(fraction); };
        Image result = input;
        stretch().apply(result, set, context);
        CHECK(fractions.size() > 4);
        CHECK(std::is_sorted(fractions.begin(), fractions.end()));
        CHECK(fractions.back() <= 1.0);
    }
}

TEST_CASE("generalised_hyperbolic_stretch: a single channel's stretch at its defaults changes "
          "nothing",
          "[hyperbolic_stretch]") {
    const Image input = starbench::test::varied_image(31, 19, 3, 2);
    for (const bool keep_colour : {false, true}) {
        CAPTURE(keep_colour);
        const ParameterSet all = parameters({5.0, 0.0, 0.02, 0.0, 1.0}, keep_colour);
        Image expected = input;
        stretch().apply(expected, all);
        // Other settings of a single channel with its stretch factor at 0 change nothing.
        ParameterSet set = all;
        set.set("local_intensity_red", 3.0);
        set.set("symmetry_point_green", 0.3);
        set.set("curve_blue", std::string("arcsinh"));
        Image result = input;
        stretch().apply(result, set);
        CHECK(starbench::test::identical(result, expected));
    }
    // Neither does the stretch of all channels at its defaults: a copy, bit for bit.
    Image copy = input;
    stretch().apply(copy, stretch().default_parameters());
    CHECK(starbench::test::identical(copy, input));
}

TEST_CASE("generalised_hyperbolic_stretch: images of other than three channels",
          "[hyperbolic_stretch]") {
    ParameterSet set = parameters({3.0, 0.0, 0.05, 0.0, 1.0});
    set_own(set, "_red", {6.0, 1.0, 0.1, 0.0, 1.0});
    set_own(set, "_green", {2.0, 1.0, 0.2, 0.0, 1.0});
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}}) {
        CAPTURE(channels);
        const Image input = starbench::test::varied_image(17, 13, channels, 4);
        Image result = input;
        stretch().apply(result, set);
        Image expected = input;
        stretch().apply(expected, all_only(set));
        CHECK(starbench::test::identical(result, expected));
        CHECK_FALSE(starbench::stretch_target_applied(set, starbench::StretchTarget::red,
                                                      channels));
    }
    const Image four = starbench::test::varied_image(17, 13, 4, 4);
    Image result = four;
    stretch().apply(result, set);
    Image fourth = plane_image(four, 3);
    stretch().apply(fourth, all_only(set));
    CHECK(same_plane(result, 3, fourth));
}

TEST_CASE("generalised_hyperbolic_stretch: the points of a single channel are checked",
          "[hyperbolic_stretch]") {
    ParameterSet set = stretch().default_parameters();
    set_own(set, "_green", {2.0, 0.0, 0.3, 0.4, 1.0});
    const auto problem = stretch().check(set);
    REQUIRE(problem.has_value());
    CHECK(*problem == "The shadow protection of the green channel (0.4) must not be above the "
                      "symmetry point of the green channel (0.3).");
    // The linear curve has no protections.
    set.set("curve_green", std::string("linear"));
    CHECK_FALSE(stretch().check(set).has_value());
}
