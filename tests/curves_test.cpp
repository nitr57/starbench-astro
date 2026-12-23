// SPDX-License-Identifier: GPL-3.0-or-later

// curves. Expected values come from a reference written here in another form than the process:
// the slopes of M. Steffen (Astronomy and Astrophysics 239 (1990), 443-450, equations 11, 26 and
// 27), or of H. Akima (Journal of the ACM 17 (1970), 589-602) as his weighted mean of the
// secants, and the cubic Hermite basis functions in the normalised parameter t, against the
// polynomial in powers of x - x_i of the process; a few values are worked out by hand. The colour
// mode is checked against its defining properties: the luminance after it is the curve's value at
// the luminance before, and the ratios of the channels stay where no channel goes above white.

#include "test_support.h"

#include <starbench/document.h>
#include <starbench/image.h>
#include <starbench/mask_brush.h>
#include <starbench/point_curve.h>
#include <starbench/process.h>
#include <starbench/process_sequence.h>
#include <starbench/selection_curve.h>
#include <starbench/tone_range.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::ParameterSet;
using starbench::Point;
using starbench::PointList;
using starbench::Process;

namespace {

const Process& curves() {
    const Process* process = starbench::find_process("curves");
    REQUIRE(process != nullptr);
    return *process;
}

/// One curve on a target as settings before the targets had lists of their own give it: points
/// with acts_on, joined by the monotone curve, the default before Akima.
ParameterSet curve(const PointList& points, const char* acts_on = "each_channel") {
    ParameterSet set = curves().default_parameters();
    set.set("points", points);
    set.set("acts_on", std::string(acts_on));
    set.set("interpolation", std::string("monotone"));
    return set;
}

/// The same with the rounded curve, Akima's.
ParameterSet rounded(const PointList& points, const char* acts_on = "each_channel") {
    ParameterSet set = curve(points, acts_on);
    set.set("interpolation", std::string("akima"));
    return set;
}

/// The samples of a one-row image after the process.
std::vector<float> through(const std::vector<float>& values, const ParameterSet& set) {
    // Followed by more samples of 0.5: an image with most samples above 1 would be in data
    // numbers, which Curves refuses (starbench/data_numbers.h). Curves is pointwise, so they do
    // not change the others.
    Image image(2 * values.size() + 1, 1, 1);
    for (std::size_t i = 0; i < image.width(); ++i) {
        image.at(i, 0, 0) = i < values.size() ? values[i] : 0.5F;
    }
    curves().apply(image, set);
    std::vector<float> result;
    for (std::size_t i = 0; i < values.size(); ++i) {
        result.push_back(image.at(i, 0, 0));
    }
    return result;
}

/// The channels of a one-pixel colour image after the process.
std::array<float, 3> pixel_through(const std::array<float, 3>& rgb, const ParameterSet& set) {
    // Beside two pixels of 0.5, for the reason given at through.
    Image image(3, 1, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        image.at(0, 0, c) = rgb[c];
        image.at(1, 0, c) = 0.5F;
        image.at(2, 0, c) = 0.5F;
    }
    curves().apply(image, set);
    return {image.at(0, 0, 0), image.at(0, 0, 1), image.at(0, 0, 2)};
}

double sign(double value) { return value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0); }

/// The reference curve: Steffen's slopes, or Akima's, and the Hermite basis in
/// t = (v - x_i) / h_i; Akima's curve of three or more points is limited to 0 to 1.
class Reference {
  public:
    explicit Reference(const PointList& points, bool akima = false) : akima_(akima) {
        for (const Point& point : points) {
            x_.push_back(point.x);
            y_.push_back(point.y);
        }
        const std::size_t n = x_.size();
        std::vector<double> h;
        std::vector<double> s;
        for (std::size_t i = 0; i + 1 < n; ++i) {
            h.push_back(x_[i + 1] - x_[i]);
            s.push_back((y_[i + 1] - y_[i]) / h.back());
        }
        slopes_.assign(n, s[0]);
        if (n > 2 && akima) {
            // Two more secants at either end, continuing the differences of the secants.
            std::vector<double> m{0.0, 0.0};
            m.insert(m.end(), s.begin(), s.end());
            m.push_back(0.0);
            m.push_back(0.0);
            const std::size_t last = m.size() - 1;
            m[1] = 2 * m[2] - m[3];
            m[0] = 2 * m[1] - m[2];
            m[last - 1] = 2 * m[last - 2] - m[last - 3];
            m[last] = 2 * m[last - 1] - m[last - 2];
            for (std::size_t i = 0; i < n; ++i) {
                const double w1 = std::abs(m[i + 3] - m[i + 2]);
                const double w2 = std::abs(m[i + 1] - m[i]);
                slopes_[i] = w1 + w2 == 0.0 ? (m[i + 1] + m[i + 2]) / 2
                                            : (w1 * m[i + 1] + w2 * m[i + 2]) / (w1 + w2);
            }
        } else if (n > 2) {
            for (std::size_t i = 1; i + 1 < n; ++i) {
                const double p = (s[i - 1] * h[i] + s[i] * h[i - 1]) / (h[i - 1] + h[i]);
                const double limit =
                    std::min({std::abs(s[i - 1]), std::abs(s[i]), std::abs(p) / 2});
                slopes_[i] = (sign(s[i - 1]) + sign(s[i])) * limit;
            }
            slopes_[0] = end(s[0], s[1], h[0], h[1]);
            slopes_[n - 1] = end(s[n - 2], s[n - 3], h[n - 2], h[n - 3]);
        }
    }

    [[nodiscard]] double operator()(double v) const {
        if (v < 0.0) {
            return v + inside(0.0);
        }
        if (v > 1.0) {
            return v - 1.0 + inside(1.0);
        }
        return inside(v);
    }

  private:
    static double end(double s, double s_next, double h, double h_next) {
        const double p = s * (1.0 + h / (h + h_next)) - s_next * h / (h + h_next);
        if (sign(p) != sign(s) || s == 0.0) {
            return 0.0;
        }
        return std::abs(p) > 2.0 * std::abs(s) ? 2.0 * s : p;
    }

    [[nodiscard]] double inside(double v) const {
        if (v <= x_.front()) {
            return y_.front();
        }
        if (v >= x_.back()) {
            return y_.back();
        }
        std::size_t i = 0;
        while (x_[i + 1] <= v) {
            ++i;
        }
        const double h = x_[i + 1] - x_[i];
        const double t = (v - x_[i]) / h;
        const double h00 = 2 * t * t * t - 3 * t * t + 1;
        const double h10 = t * t * t - 2 * t * t + t;
        const double h01 = -2 * t * t * t + 3 * t * t;
        const double h11 = t * t * t - t * t;
        const double value =
            h00 * y_[i] + h10 * h * slopes_[i] + h01 * y_[i + 1] + h11 * h * slopes_[i + 1];
        return akima_ && x_.size() > 2 ? std::clamp(value, 0.0, 1.0) : value;
    }

    bool akima_;
    std::vector<double> x_;
    std::vector<double> y_;
    std::vector<double> slopes_;
};

/// Random points with x and y multiples of 1/1024, x strictly increasing.
PointList random_points(std::mt19937& random, std::size_t count) {
    std::uniform_int_distribution<int> coordinate(0, 1024);
    std::vector<int> xs;
    while (xs.size() < count) {
        const int x = coordinate(random);
        if (std::find(xs.begin(), xs.end(), x) == xs.end()) {
            xs.push_back(x);
        }
    }
    std::sort(xs.begin(), xs.end());
    std::vector<Point> points;
    for (const int x : xs) {
        points.push_back(Point{x / 1024.0, coordinate(random) / 1024.0});
    }
    return points;
}

double luminance(double r, double g, double b) { return 0.2126 * r + 0.7152 * g + 0.0722 * b; }

constexpr float not_a_number = std::numeric_limits<float>::quiet_NaN();
constexpr float infinite = std::numeric_limits<float>::infinity();

/// Every option of acts_on and of interpolation.
constexpr std::array<const char*, 12> all_modes{
    "each_channel", "red",   "green",  "blue", "luminance",  "lightness",
    "lab_a",        "lab_b", "chroma", "hue",  "saturation", "relative_chroma"};
constexpr std::array<const char*, 4> all_shapes{"monotone", "akima", "spline", "linear"};

/// Whether the option of acts_on needs a colour image.
bool needs_colour(const std::string& mode) {
    return mode == "chroma" || mode == "lab_a" || mode == "lab_b" || mode == "hue" ||
           mode == "saturation" || mode == "relative_chroma";
}

} // namespace

TEST_CASE("curves declares a point list, the curve shape and what it acts on", "[curves]") {
    const auto& declaration = curves().declaration();
    CHECK(declaration.identifier == "curves");
    CHECK(declaration.label == "Curves");
    CHECK(declaration.keeps_size);
    CHECK_FALSE(declaration.keeps_linearity);
    CHECK(declaration.pointwise);
    // A point list per target, in the order of the window's buttons, then the shape, acts_on and
    // the seven range settings and the optional manual corrections.
    REQUIRE(declaration.parameters.size() == 22);
    CHECK(declaration.parameters[17].identifier == "range_inward");
    CHECK(declaration.parameters[18].identifier == "range_blur");
    CHECK(declaration.parameters.back().identifier == starbench::mask_strokes_key);
    const std::array<std::pair<const char*, starbench::PointInput>, 12> lists{{
        {"points", starbench::PointInput::samples},
        {"points_red", starbench::PointInput::red},
        {"points_green", starbench::PointInput::green},
        {"points_blue", starbench::PointInput::blue},
        {"points_luminance", starbench::PointInput::luminance},
        {"points_lightness", starbench::PointInput::lightness},
        {"points_lab_a", starbench::PointInput::lab_a},
        {"points_lab_b", starbench::PointInput::lab_b},
        {"points_chroma", starbench::PointInput::chroma},
        {"points_relative_chroma", starbench::PointInput::relative_chroma},
        {"points_hue", starbench::PointInput::hue},
        {"points_saturation", starbench::PointInput::saturation},
    }};
    // The order of application: Red, Green and Blue, RGB, Luminance, L*, a*, b*, c*, relative
    // chroma, H, S.
    const std::array<int, 12> stages{1, 0, 0, 0, 2, 3, 4, 5, 6, 7, 8, 9};
    for (std::size_t i = 0; i < lists.size(); ++i) {
        CAPTURE(i);
        CHECK(declaration.parameters[i].identifier == lists[i].first);
        const auto& list = std::get<starbench::PointListParameter>(declaration.parameters[i].kind);
        CHECK(list.input == lists[i].second);
        CHECK(list.stage == stages[i]);
        CHECK(list.default_value == PointList{{0.0, 0.0}, {1.0, 1.0}});
        CHECK(list.curve == starbench::PointCurve::akima_cubic);
        REQUIRE(list.curve_choice.has_value());
        CHECK(list.curve_choice->parameter == "interpolation");
        // Only the list of RGB has the choice of what it stands for, from before.
        CHECK(list.input_choice.has_value() == (i == 0));
    }
    CHECK(declaration.parameters[5].label == "Lightness (CIE L*), keep colour");
    CHECK(declaration.parameters[9].label == "Relative chroma (CIE), keep lightness and hue");
    const auto& points = std::get<starbench::PointListParameter>(declaration.parameters[0].kind);
    CHECK(points.default_value == PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK(points.minimum_count == 2);
    CHECK(points.maximum_count == 16);
    CHECK(points.x_minimum == 0.0);
    CHECK(points.x_maximum == 1.0);
    CHECK(points.y_minimum == 0.0);
    CHECK(points.y_maximum == 1.0);
    // The curve is chosen by interpolation, Akima unless it says otherwise.
    CHECK(points.curve == starbench::PointCurve::akima_cubic);
    REQUIRE(points.curve_choice.has_value());
    CHECK(points.curve_choice->parameter == "interpolation");
    using Curves = std::vector<std::pair<std::string, starbench::PointCurve>>;
    CHECK(points.curve_choice->curves == Curves{{"monotone", starbench::PointCurve::monotone_cubic},
                                                {"akima", starbench::PointCurve::akima_cubic},
                                                {"spline", starbench::PointCurve::natural_cubic},
                                                {"linear", starbench::PointCurve::straight}});
    CHECK(declaration.parameters[12].identifier == "interpolation");
    const auto& interpolation =
        std::get<starbench::ChoiceParameter>(declaration.parameters[12].kind);
    using Options = std::vector<std::pair<std::string, std::string>>;
    Options shapes;
    for (const auto& option : interpolation.options) {
        shapes.emplace_back(option.identifier, option.label);
    }
    // "akima" was labelled "Rounded" before; the identifier stays.
    CHECK(shapes == Options{{"monotone", "Monotone"},
                            {"akima", "Akima"},
                            {"spline", "Cubic spline"},
                            {"linear", "Linear"}});
    // Akima for a new set; Monotone for a stored set without the shape.
    CHECK(curves().default_parameters().choice("interpolation") == "akima");
    CHECK(interpolation.stored_default == "monotone");
    CHECK(curves().stored_parameters().choice("interpolation") == "monotone");
    CHECK_THAT(declaration.parameters[12].help,
               Catch::Matchers::ContainsSubstring("Akima (the default)"));
    CHECK(declaration.parameters[13].identifier == "acts_on");
    CHECK(curves().default_parameters().choice("acts_on") == "each_channel");
    const auto& acts_on = std::get<starbench::ChoiceParameter>(declaration.parameters[13].kind);
    Options targets;
    for (const auto& option : acts_on.options) {
        targets.emplace_back(option.identifier, option.label);
    }
    // "each_channel" was labelled "Each channel" before; the identifier stays.
    CHECK(targets == Options{{"each_channel", "RGB"},
                             {"red", "Red"},
                             {"green", "Green"},
                             {"blue", "Blue"},
                             {"luminance", "Luminance, keep colour"},
                             {"lightness", "Lightness, keep colour"},
                             {"lab_a", "a*, green to red"},
                             {"lab_b", "b*, blue to yellow"},
                             {"chroma", "Chroma, keep lightness"},
                             {"hue", "Hue, keep lightness"},
                             {"saturation", "Saturation, keep lightness"},
                             {"relative_chroma", "Relative chroma, keep lightness and hue"}});
    CHECK_THAT(declaration.parameters[0].help, Catch::Matchers::ContainsSubstring("grey image"));

    ParameterSet set = curves().default_parameters();
    CHECK_THROWS_AS(set.set("points", PointList{{0.0, 0.0}}), starbench::ParameterError);
    CHECK_THROWS_AS(set.set("points", PointList{{0.5, 0.0}, {0.5, 1.0}}),
                    starbench::ParameterError);
    CHECK_THROWS_AS(set.set("points", PointList{{0.0, 0.0}, {1.0, 1.5}}),
                    starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("acts_on", "colour"), starbench::ParameterError);
    CHECK_THROWS_AS(set.set_from_text("interpolation", "rounded"), starbench::ParameterError);
    set.set_from_text("points", "0,0; 0.25,0.18; 0.75,0.82; 1,1");
    CHECK_FALSE(curves().check(set).has_value());
}

namespace {

/// A test image whose samples come from integer arithmetic alone (no library distribution), so
/// that its bits are the same everywhere: mostly -0.1 to 1.1, with a few special values.
Image golden_image(std::size_t channels) {
    Image image(97, 61, channels);
    std::uint64_t state = 0x2545F4914F6CDD1DULL;
    for (std::size_t i = 0; i < image.sample_count(); ++i) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const auto draw = static_cast<std::uint32_t>(state >> 40U);
        image.samples()[i] = static_cast<float>(draw % 24001U) / 20000.0F - 0.1F;
        if (draw % 251U == 0U) {
            constexpr std::array<float, 6> specials{infinite, -infinite, -0.0F,
                                                    1e-40F,   7.5F,      -3.0F};
            image.samples()[i] = specials[(draw / 251U) % specials.size()];
        }
    }
    return image;
}

/// FNV-1a over the bits of the samples, every NaN counted as one value.
std::uint64_t sample_hash(const Image& image) {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const float sample : image.samples()) {
        const std::uint32_t bits =
            std::isnan(sample) ? 0x7FC00000U : std::bit_cast<std::uint32_t>(sample);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            hash = (hash ^ ((bits >> shift) & 0xFFU)) * 0x100000001B3ULL;
        }
    }
    return hash;
}

} // namespace

TEST_CASE("curves keeps the results of its first two modes", "[curves]") {
    // Hashes of the results of the modes each_channel and luminance as computed before the modes
    // lightness, chroma, red, green and blue were added: settings stored then give the same bits.
    const std::vector<std::pair<PointList, const char*>> shapes{
        {{{0.0, 0.0}, {0.25, 0.18}, {0.75, 0.82}, {1.0, 1.0}}, "monotone"},
        {{{0.05, 0.0}, {0.4, 0.5}, {1.0, 1.0}}, "akima"},
        {{{0.0, 0.1}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}}, "akima"},
        {{{0.0, 1.0}, {1.0, 0.0}}, "monotone"},
    };
    const std::array<std::uint64_t, 16> expected{
        0x9223B1E130B0513BULL, 0x669415B34E4DB495ULL, 0x9223B1E130B0513BULL, 0x4BF4C38DB1D256CBULL,
        0x23BBD5EF97C90FACULL, 0xC365134672115EBCULL, 0x23BBD5EF97C90FACULL, 0x6B95094DF5A9C84EULL,
        0xE2C80BA947CECC3DULL, 0xB302B62C8DD71534ULL, 0xE2C80BA947CECC3DULL, 0x00A5692992AE02B6ULL,
        0xEA144630B037AD8FULL, 0x6FCFEBD8B4FDC498ULL, 0xEA144630B037AD8FULL, 0xFD88FBDD6E601A77ULL};
    std::size_t index = 0;
    for (const auto& [points, interpolation] : shapes) {
        for (const char* mode : {"each_channel", "luminance"}) {
            for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
                CAPTURE(starbench::parameter_value_text(points), interpolation, mode, channels);
                Image image = golden_image(channels);
                ParameterSet set = curve(points, mode);
                set.set("interpolation", std::string(interpolation));
                curves().apply(image, set);
                const std::uint64_t hash = sample_hash(image);
                CHECK(hash == expected[index]);
                ++index;
            }
        }
    }
}

TEST_CASE("curves with the straight line changes nothing", "[curves]") {
    for (const char* mode : all_modes) {
        CAPTURE(mode);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
            if (needs_colour(mode) && channels == 1) {
                continue;
            }
            Image image = starbench::test::varied_image(37, 23, channels, 3);
            starbench::test::add_special_values(image, 3);
            image.at(0, 0, 0) = -0.0F;
            image.at(1, 0, 0) = -2.5F;
            image.at(2, 0, 0) = 7.0F;
            const Image original = image;
            curves().apply(image, curve({{0.0, 0.0}, {1.0, 1.0}}, mode));
            CHECK(starbench::test::identical(image, original));
            for (const char* shape : all_shapes) {
                CAPTURE(shape);
                ParameterSet set = curve({{0.0, 0.0}, {1.0, 1.0}}, mode);
                set.set("interpolation", std::string(shape));
                curves().apply(image, set);
                CHECK(starbench::test::identical(image, original));
            }
        }
    }
}

TEST_CASE("curves follows the monotone cubic through the points", "[curves]") {
    // Worked out by hand: (0, 0), (0.5, 0.75), (1, 1) has the secants 1.5 and 0.5, the slopes
    // 2, 1 and 0, and the values 0.4375 at 0.25 and 0.9375 at 0.75.
    const ParameterSet bend = curve({{0.0, 0.0}, {0.5, 0.75}, {1.0, 1.0}});
    CHECK(through({0.0F, 0.25F, 0.5F, 0.75F, 1.0F}, bend) ==
          std::vector<float>{0.0F, 0.4375F, 0.75F, 0.9375F, 1.0F});

    // Two points give the straight line between them, level outside them.
    const auto line =
        through({0.0F, 0.04F, 0.05F, 0.525F, 0.8F, 1.0F}, curve({{0.05, 0.0}, {1.0, 1.0}}));
    CHECK(line[0] == 0.0F);
    CHECK(line[1] == 0.0F);
    CHECK_THAT(line[2], WithinAbs(0.0, 1e-8)); // 0.05F lies a little above 0.05.
    CHECK_THAT(line[3], WithinAbs(0.5, 1e-7));
    CHECK_THAT(line[4], WithinAbs((0.8 - 0.05) / 0.95, 1e-7));
    CHECK(line[5] == 1.0F);
    // A falling line inverts.
    CHECK(through({0.0F, 0.25F, 1.0F}, curve({{0.0, 1.0}, {1.0, 0.0}})) ==
          std::vector<float>{1.0F, 0.75F, 0.0F});

    // Against the reference for random points, at random samples and at the points themselves.
    std::mt19937 random(5);
    for (int round = 0; round < 50; ++round) {
        const PointList points = random_points(random, 2 + static_cast<std::size_t>(round % 15));
        CAPTURE(round, starbench::parameter_value_text(starbench::ParameterValue(points)));
        const Reference reference(points);
        std::vector<float> samples;
        std::uniform_real_distribution<float> any(-0.2F, 1.2F);
        for (int i = 0; i < 300; ++i) {
            samples.push_back(any(random));
        }
        for (const Point& point : points) {
            samples.push_back(static_cast<float>(point.x));
        }
        const auto out = through(samples, curve(points));
        for (std::size_t i = 0; i < samples.size(); ++i) {
            CAPTURE(samples[i]);
            CHECK_THAT(out[i], WithinAbs(reference(samples[i]), 2e-7));
        }
        // Exactly through every point.
        for (std::size_t k = 0; k < points.size(); ++k) {
            CHECK(out[300 + k] == static_cast<float>(points[k].y));
        }
    }
}

TEST_CASE("curves is monotone between the points and never overshoots them", "[curves]") {
    std::mt19937 random(17);
    for (int round = 0; round < 200; ++round) {
        const PointList points = random_points(random, 2 + static_cast<std::size_t>(round % 15));
        CAPTURE(round, starbench::parameter_value_text(starbench::ParameterValue(points)));
        // Every float from 0 to 1 in steps of 1/8192, in order.
        std::vector<float> samples;
        for (int i = 0; i <= 8192; ++i) {
            samples.push_back(static_cast<float>(i) / 8192.0F);
        }
        const auto out = through(samples, curve(points));
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const double v = samples[i];
            // The piece v lies on: between points k and k + 1, or beyond the ends.
            std::size_t k = 0;
            while (k + 1 < points.size() && points[k + 1].x <= v) {
                ++k;
            }
            if (v <= points[0].x) {
                CHECK(out[i] == static_cast<float>(points[0].y));
                continue;
            }
            if (k + 1 == points.size()) {
                CHECK(out[i] == static_cast<float>(points[points.size() - 1].y));
                continue;
            }
            const auto low = static_cast<float>(std::min(points[k].y, points[k + 1].y));
            const auto high = static_cast<float>(std::max(points[k].y, points[k + 1].y));
            CHECK(out[i] >= low);
            CHECK(out[i] <= high);
            // Rising where the points rise, falling where they fall, level where they are.
            if (i > 0 && samples[i - 1] >= points[k].x) {
                const double step = static_cast<double>(out[i]) - out[i - 1];
                if (points[k + 1].y > points[k].y) {
                    CHECK(step >= 0.0);
                } else if (points[k + 1].y < points[k].y) {
                    CHECK(step <= 0.0);
                } else {
                    CHECK(step == 0.0);
                }
            }
        }
    }
}

namespace {

/// The values of Akima's curve through the points at the positions.
std::vector<double> akima_values(const PointList& points, const std::vector<double>& xs) {
    return starbench::point_curve_values(starbench::PointCurve::akima_cubic, points, xs);
}

double akima_at(const PointList& points, double x) { return akima_values(points, {x}).front(); }

/// The slope of Akima's curve at x from the right (side 1) or the left (side -1), by the
/// one-sided difference of second order: exact for a quadratic, off by 2 a d^2 for the cubic
/// a dx^3 + ... of the piece.
double akima_slope(const PointList& points, double x, double side) {
    constexpr double d = 1e-6;
    const std::vector<double> f = akima_values(points, {x, x + side * d, x + side * 2 * d});
    return side * (-3 * f[0] + 4 * f[1] - f[2]) / (2 * d);
}

} // namespace

TEST_CASE("curves with Akima's interpolation follows Akima's slopes", "[curves]") {
    // Worked out by hand. (0, 0), (0.25, 0.5), (0.75, 0.5), (1, 1) has the secants 2, 0, 2; the
    // end rule adds 6, 4 before them and 4, 6 after them. Every weight is 2, so the slopes are
    // the means 3, 1, 1, 3; the first is (3 * 2 - 0) / 2, as the end rule gives. The outer
    // pieces are 3 dx - 4 dx^2 and 0.5 + dx + 4 dx^2, the middle one 0.5 + dx - 6 dx^2 + 8 dx^3,
    // which swings beyond the two level points: to 0.546875 at 0.375 and 0.453125 at 0.625.
    const PointList four{{0.0, 0.0}, {0.25, 0.5}, {0.75, 0.5}, {1.0, 1.0}};
    CHECK(
        through({0.0F, 0.125F, 0.25F, 0.375F, 0.5F, 0.625F, 0.75F, 0.875F, 1.0F}, rounded(four)) ==
        std::vector<float>{0.0F, 0.3125F, 0.5F, 0.546875F, 0.5F, 0.453125F, 0.5F, 0.6875F, 1.0F});
    // The monotone curve stays level between them.
    CHECK(through({0.375F, 0.625F}, curve(four)) == std::vector<float>{0.5F, 0.5F});

    // (0, 0), (0.25, 0), (0.5, 0.5), (0.75, 0.75), (1, 1) has the secants 0, 2, 1, 1 and the end
    // rule adds -4, -2 before them and 1, 1 after them. The slopes: (3 * 0 - 2) / 2 = -1 at the
    // first point; (1 * 0 + 2 * 2) / 3 = 4/3 at the second, with the weights |1 - 2| and
    // |0 - (-2)|; 1 at the third (weights 0 and 2) and the fourth (0 and 1); and 1 at the last,
    // where both weights are 0 and Akima's convention takes the mean of 1 and 1. The last two
    // pieces are the straight line y = x, the second is 4/3 dx + 28/3 dx^2 - 80/3 dx^3, which is
    // 25/96 at 0.375. The first, -dx + 8/3 dx^2 + 16/3 dx^3, lies below 0 up to 0.25 (-0.0729 at
    // 0.125) and is cut to 0.
    const PointList step{{0.0, 0.0}, {0.25, 0.0}, {0.5, 0.5}, {0.75, 0.75}, {1.0, 1.0}};
    const auto out =
        through({0.0F, 0.0625F, 0.125F, 0.2F, 0.25F, 0.375F, 0.5F, 0.625F, 0.875F}, rounded(step));
    CHECK(out[0] == 0.0F);
    CHECK(out[1] == 0.0F);
    CHECK(out[2] == 0.0F);
    CHECK(out[3] == 0.0F);
    CHECK(out[4] == 0.0F);
    CHECK(out[5] == static_cast<float>(25.0 / 96.0));
    CHECK(out[6] == 0.5F);
    CHECK(out[7] == 0.625F);
    CHECK(out[8] == 0.875F);
    CHECK_THAT(akima_at(step, 0.375), WithinAbs(25.0 / 96.0, 1e-16));
    CHECK_THAT(akima_slope(step, 0.25, 1.0), WithinAbs(4.0 / 3.0, 1e-6));
    CHECK_THAT(akima_slope(step, 0.5, -1.0), WithinAbs(1.0, 1e-6));

    // A peak of straight pieces, (0, 0), (0.25, 0.5), (0.5, 1), (0.75, 0.5), (1, 0): the secants
    // 2, 2, -2, -2, and 2, 2 and -2, -2 added at the ends. At the peak both weights are 0: the
    // slope is the mean of 2 and -2, 0. The outer pieces are straight, the inner ones
    // 0.5 + 2 dx + 8 dx^2 - 32 dx^3 and its mirror image.
    const PointList tent{{0.0, 0.0}, {0.25, 0.5}, {0.5, 1.0}, {0.75, 0.5}, {1.0, 0.0}};
    CHECK(through({0.125F, 0.375F, 0.5F, 0.625F, 0.875F}, rounded(tent)) ==
          std::vector<float>{0.25F, 0.8125F, 1.0F, 0.8125F, 0.25F});

    // Three equally spaced points: the slopes 2, 1, 0 of the parabola 2x - x^2 through them,
    // which the curve is. The monotone curve has the same slopes here.
    const PointList bend{{0.0, 0.0}, {0.5, 0.75}, {1.0, 1.0}};
    CHECK(through({0.0F, 0.25F, 0.5F, 0.75F, 1.0F}, rounded(bend)) ==
          std::vector<float>{0.0F, 0.4375F, 0.75F, 0.9375F, 1.0F});
    // Five equally spaced points of a parabola give the parabola, also near the ends, where the
    // end rule's points lie on it as well.
    const auto parabola = [](double x) { return 0.05 + 3.6 * x * (1.0 - x); };
    PointList arch;
    {
        std::vector<Point> list;
        for (int i = 0; i <= 4; ++i) {
            list.push_back(Point{i / 4.0, parabola(i / 4.0)});
        }
        arch = PointList(list);
    }
    for (int i = 0; i <= 256; ++i) {
        const double x = i / 256.0;
        CAPTURE(x);
        CHECK_THAT(akima_at(arch, x), WithinAbs(parabola(x), 1e-15));
    }

    // The end rule, without any cut: the slope at the first point is (3 s_0 - s_1) / 2, at the
    // last (3 s_1 - s_0) / 2, with the secants 1.6 and 0.8 / 3.
    const PointList ends{{0.0, 0.2}, {0.25, 0.6}, {1.0, 0.8}};
    CHECK_THAT(akima_slope(ends, 0.0, 1.0), WithinAbs((3 * 1.6 - 0.8 / 3) / 2, 1e-6));
    CHECK_THAT(akima_slope(ends, 1.0, -1.0), WithinAbs((3 * 0.8 / 3 - 1.6) / 2, 1e-6));

    // Two points: the straight line, bit for bit as the monotone curve.
    std::vector<float> ramp;
    for (int i = -20; i <= 1020; ++i) {
        ramp.push_back(static_cast<float>(i) / 1000.0F);
    }
    for (const PointList& line :
         {PointList{{0.05, 0.0}, {1.0, 1.0}}, PointList{{0.0, 1.0}, {1.0, 0.0}},
          PointList{{0.1, 0.2}, {0.9, 0.7}}}) {
        CHECK(through(ramp, rounded(line)) == through(ramp, curve(line)));
    }
}

TEST_CASE("curves with Akima's interpolation is smooth, symmetric and exact on lines", "[curves]") {
    // Collinear points, unequally spaced: the line, exactly, between them; level beyond them.
    const PointList collinear{
        {0.0, 0.125}, {0.125, 0.1875}, {0.25, 0.25}, {0.5, 0.375}, {1.0, 0.625}};
    for (int i = 0; i <= 64; ++i) {
        const double x = i / 64.0;
        CAPTURE(x);
        CHECK(akima_at(collinear, x) == 0.125 + 0.5 * x);
    }

    // Points mirrored about x = 0.5 give a curve mirrored about it.
    const PointList mirrored{{0.0625, 0.1},   {0.1875, 0.7}, {0.40625, 0.55},
                             {0.59375, 0.55}, {0.8125, 0.7}, {0.9375, 0.1}};
    for (int i = 0; i <= 512; ++i) {
        const double d = i / 1024.0;
        CAPTURE(d);
        CHECK_THAT(akima_at(mirrored, 0.5 - d), WithinAbs(akima_at(mirrored, 0.5 + d), 1e-15));
    }

    // Random points on a grid of sixteenths: the slope is the same on both sides of every inner
    // point, where the curve is not cut at 0 or 1 there.
    std::mt19937 random(29);
    std::size_t compared = 0;
    for (int round = 0; round < 60; ++round) {
        std::vector<int> grid(17);
        for (int i = 0; i <= 16; ++i) {
            grid[static_cast<std::size_t>(i)] = i;
        }
        std::shuffle(grid.begin(), grid.end(), random);
        const auto count = static_cast<std::ptrdiff_t>(3 + round % 10);
        std::sort(grid.begin(), grid.begin() + count);
        std::uniform_real_distribution<double> height(0.1, 0.9);
        std::vector<Point> list;
        for (std::ptrdiff_t i = 0; i < count; ++i) {
            list.push_back(Point{grid[static_cast<std::size_t>(i)] / 16.0, height(random)});
        }
        const PointList points(list);
        CAPTURE(round, starbench::parameter_value_text(starbench::ParameterValue(points)));
        for (std::size_t k = 1; k + 1 < points.size(); ++k) {
            const double x = points[k].x;
            const std::vector<double> around = akima_values(points, {x - 3e-6, x + 3e-6});
            if (around[0] <= 0.0 || around[0] >= 1.0 || around[1] <= 0.0 || around[1] >= 1.0) {
                continue;
            }
            CHECK_THAT(akima_slope(points, x, -1.0), WithinAbs(akima_slope(points, x, 1.0), 1e-6));
            ++compared;
        }
    }
    CHECK(compared > 200);
}

TEST_CASE("curves with Akima's interpolation goes through every point, beyond a peak and "
          "not beyond 0 or 1",
          "[curves]") {
    // Against the reference for random points, at random samples and at the points themselves.
    std::mt19937 random(7);
    for (int round = 0; round < 50; ++round) {
        const PointList points = random_points(random, 2 + static_cast<std::size_t>(round % 15));
        CAPTURE(round, starbench::parameter_value_text(starbench::ParameterValue(points)));
        const Reference reference(points, true);
        std::vector<float> samples;
        std::uniform_real_distribution<float> any(-0.2F, 1.2F);
        for (int i = 0; i < 300; ++i) {
            samples.push_back(any(random));
        }
        for (const Point& point : points) {
            samples.push_back(static_cast<float>(point.x));
        }
        const auto out = through(samples, rounded(points));
        for (std::size_t i = 0; i < samples.size(); ++i) {
            CAPTURE(samples[i]);
            CHECK_THAT(out[i], WithinAbs(reference(samples[i]), 2e-7));
            if (samples[i] >= 0.0F && samples[i] <= 1.0F) {
                CHECK(out[i] >= 0.0F);
                CHECK(out[i] <= 1.0F);
            }
        }
        // Exactly through every point.
        for (std::size_t k = 0; k < points.size(); ++k) {
            CHECK(out[300 + k] == static_cast<float>(points[k].y));
        }
    }

    // Five points with a peak at (0.5, 0.8): the rounded curve goes a little above it to the
    // right, the monotone one does not.
    const PointList peak{{0.0, 0.0}, {0.3, 0.25}, {0.5, 0.8}, {0.7, 0.6}, {1.0, 0.9}};
    std::vector<float> fine;
    for (int i = 0; i <= 4000; ++i) {
        fine.push_back(static_cast<float>(i) / 4000.0F);
    }
    const auto smooth = through(fine, rounded(peak));
    const auto monotone = through(fine, curve(peak));
    CHECK(*std::max_element(smooth.begin() + 2000, smooth.begin() + 2800) > 0.808F);
    CHECK(*std::max_element(monotone.begin(), monotone.begin() + 2800) == 0.8F);

    // A peak at 1 with the slope 2 there: the swing above 1 is cut at 1, which the curve keeps
    // for a while, and the cut curve still ends at 0.3.
    const PointList top{{0.0, 0.0}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}};
    const auto cut = through({0.5F, 0.51F, 0.52F, 0.53F, 1.0F, 1.5F}, rounded(top));
    CHECK(cut[0] == 1.0F);
    CHECK(cut[1] == 1.0F);
    CHECK(cut[2] == 1.0F);
    CHECK(cut[3] == 1.0F);
    CHECK(cut[4] == 0.3F);
    CHECK_THAT(cut[5], WithinAbs(0.8, 1e-7));
    // It comes to the peak with the slope 2, Akima's slope there (the weight of the secant
    // right of the peak is 0), and is level where it is cut.
    CHECK_THAT(akima_slope(top, 0.5, -1.0), WithinAbs(2.0, 1e-6));
    CHECK(akima_slope(top, 0.5, 1.0) == 0.0);
}

TEST_CASE("curves continues at 45 degrees outside 0 to 1 and keeps special values", "[curves]") {
    const ParameterSet set = curve({{0.1, 0.2}, {0.9, 0.7}});
    const auto out = through(
        {-0.5F, 0.0F, 0.05F, 0.95F, 1.0F, 1.5F, 1e30F, -1e30F, not_a_number, infinite, -infinite},
        set);
    CHECK_THAT(out[0], WithinAbs(-0.3, 1e-7));
    CHECK(out[1] == 0.2F);
    CHECK(out[2] == 0.2F);
    CHECK(out[3] == 0.7F);
    CHECK(out[4] == 0.7F);
    CHECK_THAT(out[5], WithinAbs(1.2, 1e-7));
    CHECK(out[6] == 1e30F);
    CHECK(out[7] == -1e30F);
    CHECK(std::isnan(out[8]));
    CHECK(out[9] == infinite);
    CHECK(out[10] == -infinite);
    // The largest float plus 0.2 rounds back to it.
    const float huge = std::numeric_limits<float>::max();
    CHECK(through({huge}, curve({{0.0, 0.2}, {1.0, 1.0}}))[0] == huge);
}

TEST_CASE("curves in the colour mode changes luminance and keeps colour", "[curves]") {
    const PointList brighten{{0.0, 0.0}, {0.3, 0.55}, {1.0, 1.0}};
    const ParameterSet set = curve(brighten, "luminance");
    const Reference reference(brighten);

    // Pixels that stay below white: the luminance is the curve's, the ratios stay.
    std::mt19937 random(23);
    std::uniform_real_distribution<float> dark(0.0F, 0.4F);
    for (int i = 0; i < 300; ++i) {
        const std::array<float, 3> in{dark(random), dark(random), dark(random)};
        CAPTURE(in[0], in[1], in[2]);
        const auto out = pixel_through(in, set);
        const double y_in = luminance(in[0], in[1], in[2]);
        const double y_out = luminance(out[0], out[1], out[2]);
        CHECK_THAT(y_out, WithinAbs(reference(y_in), 1e-6));
        if (*std::max_element(out.begin(), out.end()) < 1.0F &&
            *std::min_element(in.begin(), in.end()) > 0.01F) {
            CHECK_THAT(static_cast<double>(out[0]) / out[1],
                       WithinRel(static_cast<double>(in[0]) / in[1], 1e-5));
            CHECK_THAT(static_cast<double>(out[2]) / out[1],
                       WithinRel(static_cast<double>(in[2]) / in[1], 1e-5));
        }
    }

    // A saturated orange that would go above white: the luminance is still the curve's, the
    // brightest channel stops at white, and the order of the channels stays.
    const std::array<float, 3> orange{0.9F, 0.5F, 0.1F};
    const auto out = pixel_through(orange, set);
    const double y = luminance(orange[0], orange[1], orange[2]);
    REQUIRE(orange[0] * reference(y) / y > 1.0);
    CHECK_THAT(luminance(out[0], out[1], out[2]), WithinAbs(reference(y), 1e-6));
    CHECK_THAT(out[0], WithinAbs(1.0, 1e-6));
    CHECK(out[0] > out[1]);
    CHECK(out[1] > out[2]);
    // Less saturated than a plain scaling would make it.
    CHECK(out[2] > orange[2] * reference(y) / y);

    // A pixel above white already: its brightest channel is the limit.
    const auto bright = pixel_through({1.5F, 0.2F, 0.2F}, set);
    CHECK(bright[0] <= 1.5F);
    CHECK_THAT(luminance(bright[0], bright[1], bright[2]),
               WithinAbs(reference(luminance(1.5, 0.2, 0.2)), 1e-6));

    // Black and pixels with luminance below 0 are shifted by f(Y) - Y.
    const ParameterSet lifted = curve({{0.0, 0.1}, {1.0, 1.0}}, "luminance");
    for (const float channel : pixel_through({0.0F, 0.0F, 0.0F}, lifted)) {
        CHECK(channel == 0.1F);
    }
    const std::array<float, 3> negative{-0.1F, -0.05F, 0.2F};
    REQUIRE(luminance(negative[0], negative[1], negative[2]) < 0.0);
    const auto shifted = pixel_through(negative, lifted);
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK_THAT(shifted[c], WithinAbs(negative[c] + 0.1, 1e-7));
    }

    // A channel without a value or an infinite one: each channel passes through the curve alone.
    const auto special = pixel_through({not_a_number, 0.5F, infinite}, set);
    CHECK(std::isnan(special[0]));
    CHECK_THAT(special[1], WithinAbs(reference(0.5), 1e-7));
    CHECK(special[2] == infinite);
}

TEST_CASE("curves treats mono and other numbers of channels channel by channel", "[curves]") {
    const PointList points{{0.0, 0.0}, {0.25, 0.18}, {0.75, 0.82}, {1.0, 1.0}};
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        CAPTURE(channels);
        Image each = starbench::test::varied_image(19, 11, channels, 6);
        starbench::test::add_special_values(each, 6);
        Image colour = each;
        curves().apply(each, curve(points, "each_channel"));
        curves().apply(colour, curve(points, "luminance"));
        CHECK(starbench::test::identical(each, colour));
    }
    // 1x1 and a constant image.
    const Reference reference(points);
    CHECK_THAT(through({0.3F}, curve(points))[0], WithinAbs(reference(0.3F), 2e-7));
    Image constant(13, 7, 3);
    for (float& sample : constant.samples()) {
        sample = 0.6F;
    }
    curves().apply(constant, curve(points, "luminance"));
    for (const float sample : constant.samples()) {
        CHECK_THAT(sample, WithinAbs(reference(luminance(0.6F, 0.6F, 0.6F)), 1e-6));
    }
}

namespace {

/// CIE L*, a*, b* of sRGB-encoded samples, written out from CIE 15:2004 and IEC 61966-2-1 apart
/// from the engine: the transfer function, the matrix of the standard with X and Z divided by
/// the white 0.9505 and 1.0890, and f.
struct Lab {
    double l;
    double a;
    double b;
    [[nodiscard]] double chroma() const { return std::hypot(a, b); }
    [[nodiscard]] double hue() const { return std::atan2(b, a); }
};

double srgb_linear(double v) {
    const double m = std::abs(v);
    const double linear = m <= 0.04045 ? m / 12.92 : std::pow((m + 0.055) / 1.055, 2.4);
    return v < 0.0 ? -linear : linear;
}

double lab_f(double t) {
    constexpr double delta = 6.0 / 29.0;
    return t > delta * delta * delta ? std::cbrt(t) : t / (3.0 * delta * delta) + 4.0 / 29.0;
}

Lab lab_of(const std::array<float, 3>& rgb) {
    const double r = srgb_linear(rgb[0]);
    const double g = srgb_linear(rgb[1]);
    const double b = srgb_linear(rgb[2]);
    const double x = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.9505;
    const double y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.0890;
    return {116.0 * lab_f(y) - 16.0, 500.0 * (lab_f(x) - lab_f(y)), 200.0 * (lab_f(y) - lab_f(z))};
}

/// The difference of two angles in radians, from 0 to pi.
double angle_between(double first, double second) {
    return std::abs(std::remainder(first - second, 2.0 * std::acos(-1.0)));
}

/// Colours for the colour modes: the corners of the cube, saturated, dark, pale and grey ones,
/// and random ones.
std::vector<std::array<float, 3>> test_colours() {
    std::vector<std::array<float, 3>> colours{
        {1.0F, 0.0F, 0.0F},        {0.0F, 1.0F, 0.0F},  {0.0F, 0.0F, 1.0F},  {1.0F, 1.0F, 0.0F},
        {0.0F, 1.0F, 1.0F},        {1.0F, 0.0F, 1.0F},  {1.0F, 0.5F, 0.0F},  {0.6F, 0.3F, 0.2F},
        {0.1F, 0.05F, 0.02F},      {0.2F, 0.0F, 0.3F},  {0.9F, 0.85F, 0.8F}, {0.5F, 0.5F, 0.5F},
        {0.001F, 0.002F, 0.0005F}, {0.95F, 0.2F, 0.3F}, {0.3F, 0.35F, 0.9F}, {0.02F, 0.3F, 0.1F},
    };
    std::mt19937 random(41);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    for (int i = 0; i < 400; ++i) {
        colours.push_back({unit(random), unit(random), unit(random)});
    }
    return colours;
}

/// Whether a colour lies on the edge of the range 0 to 1, where the range rule puts it.
bool on_edge(const std::array<float, 3>& rgb) {
    return std::any_of(rgb.begin(), rgb.end(),
                       [](float v) { return v <= 1e-6F || v >= 1.0F - 1e-6F; });
}

} // namespace

TEST_CASE("curves on one colour channel leaves the others bit for bit", "[curves]") {
    const PointList points{{0.0, 0.05}, {0.3, 0.2}, {0.8, 0.9}, {1.0, 1.0}};
    for (const std::size_t channels :
         {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
        Image original = starbench::test::varied_image(29, 17, channels, 12);
        starbench::test::add_special_values(original, 12);
        Image each = original;
        curves().apply(each, curve(points, "each_channel"));
        for (const auto& [mode, channel] :
             {std::pair{"red", std::size_t{0}}, std::pair{"green", std::size_t{1}},
              std::pair{"blue", std::size_t{2}}}) {
            CAPTURE(channels, mode);
            Image image = original;
            curves().apply(image, curve(points, mode));
            if (channels < 3) {
                // Fewer than three channels: every channel, as RGB.
                CHECK(starbench::test::identical(image, each));
                continue;
            }
            for (std::size_t c = 0; c < channels; ++c) {
                const Image& expected = c == channel ? each : original;
                CHECK(std::memcmp(image.plane(c).data(), expected.plane(c).data(),
                                  image.plane_size() * sizeof(float)) == 0);
            }
        }
    }
}

TEST_CASE("curves on the lightness changes L* as the curve says and keeps a* and b*", "[curves]") {
    for (const PointList& points :
         {PointList{{0.0, 0.0}, {0.4, 0.6}, {1.0, 1.0}},
          PointList{{0.0, 0.0}, {0.6, 0.4}, {1.0, 1.0}}, PointList{{0.0, 0.1}, {1.0, 0.9}}}) {
        CAPTURE(starbench::parameter_value_text(points));
        const Reference reference(points);
        const ParameterSet set = curve(points, "lightness");
        std::size_t kept = 0;
        std::size_t brought_back = 0;
        double largest_turn = 0.0;
        for (const auto& in : test_colours()) {
            CAPTURE(in[0], in[1], in[2]);
            const auto out = pixel_through(in, set);
            const Lab before = lab_of(in);
            const Lab after = lab_of(out);
            // The lightness is the curve's, always.
            CHECK_THAT(after.l, WithinAbs(100.0 * reference(before.l / 100.0), 1e-4));
            for (const float sample : out) {
                CHECK((sample >= 0.0F && sample <= 1.0F));
            }
            if (!on_edge(out)) {
                // a* and b* stay.
                CHECK_THAT(after.a, WithinAbs(before.a, 1e-4));
                CHECK_THAT(after.b, WithinAbs(before.b, 1e-4));
                ++kept;
            } else if (after.chroma() < before.chroma() - 1e-3) {
                // Brought back into the range: less chroma, the hue angle kept.
                if (after.chroma() > 0.1) {
                    largest_turn = std::max(largest_turn, angle_between(after.hue(), before.hue()));
                }
                ++brought_back;
            } else {
                CHECK(after.chroma() <= before.chroma() + 1e-4);
            }
        }
        CHECK(kept > 100U);
        if (points.size() == 3 && points[1].y > points[1].x) {
            // Brightening pushes saturated colours such as yellow beyond white.
            CHECK(brought_back > 0U);
        }
        CHECK(largest_turn < 1e-4);
    }
    // Yellow lifted: beyond white with its a* and b*, so it loses chroma and keeps L*.
    const PointList lift{{0.0, 0.0}, {0.9, 1.0}, {1.0, 1.0}};
    const std::array<float, 3> yellow{0.8F, 0.8F, 0.0F};
    const auto lifted = pixel_through(yellow, curve(lift, "lightness"));
    const Lab yellow_before = lab_of(yellow);
    const Lab yellow_after = lab_of(lifted);
    CHECK_THAT(yellow_after.l, WithinAbs(100.0 * Reference(lift)(yellow_before.l / 100.0), 1e-4));
    CHECK(yellow_after.chroma() < yellow_before.chroma());
    CHECK(std::max(lifted[0], lifted[1]) == 1.0F);

    // Special values: each sample alone, as a grey.
    const ParameterSet set = curve({{0.0, 0.0}, {0.4, 0.6}, {1.0, 1.0}}, "lightness");
    const auto special = pixel_through({not_a_number, 0.5F, infinite}, set);
    CHECK(std::isnan(special[0]));
    CHECK(special[1] == pixel_through({0.5F, 0.5F, 0.5F}, set)[1]);
    CHECK(special[2] == infinite);
}

TEST_CASE("curves on the chroma keeps L* and the hue angle", "[curves]") {
    for (const PointList& points :
         {PointList{{0.0, 0.0}, {0.2, 0.35}, {1.0, 1.0}},
          PointList{{0.0, 0.0}, {0.5, 0.25}, {1.0, 1.0}}, PointList{{0.0, 0.0}, {1.0, 0.0}}}) {
        CAPTURE(starbench::parameter_value_text(points));
        const Reference reference(points);
        const ParameterSet set = curve(points, "chroma");
        std::size_t kept = 0;
        std::size_t brought_back = 0;
        for (const auto& in : test_colours()) {
            CAPTURE(in[0], in[1], in[2]);
            const auto out = pixel_through(in, set);
            const Lab before = lab_of(in);
            const Lab after = lab_of(out);
            // The lightness stays, always.
            CHECK_THAT(after.l, WithinAbs(before.l, 1e-4));
            for (const float sample : out) {
                CHECK((sample >= 0.0F && sample <= 1.0F));
            }
            if (before.chroma() < 1e-3) {
                continue;
            }
            const double expected = 200.0 * reference(before.chroma() / 200.0);
            if (!on_edge(out) || std::abs(after.chroma() - expected) < 1e-4) {
                CHECK_THAT(after.chroma(), WithinAbs(expected, 1e-4));
                if (after.chroma() > 0.1) {
                    CHECK(angle_between(after.hue(), before.hue()) < 1e-4);
                }
                ++kept;
            } else {
                // Brought back: less chroma than asked for (but not less than before, for a
                // curve above the line), the hue kept.
                CHECK(after.chroma() < expected);
                if (expected > before.chroma()) {
                    CHECK(after.chroma() > before.chroma() - 1e-4);
                }
                if (after.chroma() > 0.1) {
                    CHECK(angle_between(after.hue(), before.hue()) < 1e-4);
                }
                ++brought_back;
            }
        }
        CHECK(kept > 50U);
        if (points[1].y > points[1].x) {
            CHECK(brought_back > 100U);
        }
    }
    // A grey stays bit for bit, and so does a pixel with a special value.
    const ParameterSet boost = curve({{0.0, 0.0}, {0.2, 0.35}, {1.0, 1.0}}, "chroma");
    const std::array<float, 3> grey{0.4F, 0.4F, 0.4F};
    CHECK(pixel_through(grey, boost) == grey);
    const auto special = pixel_through({not_a_number, 0.5F, 0.2F}, boost);
    CHECK(std::isnan(special[0]));
    CHECK(special[1] == 0.5F);
    CHECK(special[2] == 0.2F);
    // Without chroma, every pixel becomes the grey of its lightness.
    const auto flat = pixel_through({0.9F, 0.3F, 0.1F}, curve({{0.0, 0.0}, {1.0, 0.0}}, "chroma"));
    CHECK_THAT(flat[1], WithinAbs(flat[0], 1e-6));
    CHECK_THAT(flat[2], WithinAbs(flat[0], 1e-6));
}

TEST_CASE("curves on the lightness treats a grey image as the greys of a colour image",
          "[curves]") {
    const ParameterSet set = curve({{0.0, 0.0}, {0.3, 0.5}, {1.0, 1.0}}, "lightness");
    Image mono = starbench::test::varied_image(31, 19, 1, 14);
    starbench::test::add_special_values(mono, 14);
    Image colour(mono.width(), mono.height(), 3);
    for (std::size_t c = 0; c < 3; ++c) {
        std::copy(mono.plane(0).begin(), mono.plane(0).end(), colour.plane(c).begin());
    }
    curves().apply(mono, set);
    curves().apply(colour, set);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < mono.plane_size(); ++i) {
            const float a = mono.plane(0)[i];
            const float b = colour.plane(c)[i];
            CHECK((std::isnan(a) ? std::isnan(b) : a == b));
        }
    }
    // Every channel of an image of other than three channels alike.
    Image four = starbench::test::varied_image(11, 7, 4, 15);
    Image third(11, 7, 1);
    std::copy(four.plane(2).begin(), four.plane(2).end(), third.plane(0).begin());
    curves().apply(four, set);
    curves().apply(third, set);
    CHECK(std::memcmp(four.plane(2).data(), third.plane(0).data(),
                      third.plane_size() * sizeof(float)) == 0);
}

TEST_CASE("curves declares the least blur of its range", "[curves]") {
    ParameterSet set = curves().default_parameters();
    CHECK_THROWS_WITH(set.set("range_blur", 0.1),
                      Catch::Matchers::ContainsSubstring("use 0 or a real number from 0.3 to 50"));
    for (const double blur : {0.0, 0.3}) {
        set.set("range_blur", blur);
        CHECK_FALSE(curves().check(set).has_value());
    }
}

TEST_CASE("curves refuses the chroma of a grey image", "[curves]") {
    const ParameterSet set = curve({{0.0, 0.0}, {0.2, 0.35}, {1.0, 1.0}}, "chroma");
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        CAPTURE(channels);
        const auto problem = curves().check_for(set, starbench::ImageSize{10, 10, channels});
        REQUIRE(problem.has_value());
        CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("three channels"));
        Image image = starbench::test::varied_image(10, 10, channels, 2);
        const Image original = image;
        CHECK_THROWS_AS(curves().apply(image, set), starbench::ProcessError);
        CHECK(starbench::test::identical(image, original));
    }
    CHECK_THAT(*curves().check_for(set, starbench::ImageSize{10, 10, 1}),
               Catch::Matchers::ContainsSubstring("grey image"));
    CHECK_FALSE(curves().check_for(set, starbench::ImageSize{10, 10, 3}).has_value());
}

TEST_CASE("curves gives what the curve acts on to a user interface", "[curves]") {
    const auto& parameter = *curves().declaration().find_parameter("points");
    const auto& kind = std::get<starbench::PointListParameter>(parameter.kind);
    REQUIRE(kind.input_choice.has_value());
    CHECK(kind.input_choice->parameter == "acts_on");
    using starbench::PointInput;
    const std::vector<std::pair<const char*, PointInput>> inputs{
        {"each_channel", PointInput::samples},
        {"luminance", PointInput::luminance},
        {"lightness", PointInput::lightness},
        {"chroma", PointInput::chroma},
        {"red", PointInput::red},
        {"green", PointInput::green},
        {"blue", PointInput::blue},
        {"lab_a", PointInput::lab_a},
        {"lab_b", PointInput::lab_b},
        {"hue", PointInput::hue},
        {"saturation", PointInput::saturation},
        {"relative_chroma", PointInput::relative_chroma}};
    for (const auto& [option, input] : inputs) {
        CAPTURE(option);
        ParameterSet set = curves().default_parameters();
        set.set("acts_on", std::string(option));
        CHECK(starbench::point_input_of(parameter, set) == input);
    }

    // The inputs of a colour image as the process sees them: after a curve, the input of the
    // result is the curve's value at the input before, up to the rounding of the samples (the
    // chroma at most that, where the range rule took colour away).
    const Image image = starbench::test::varied_image(23, 13, 3, 16);
    const PointList points{{0.0, 0.0}, {0.4, 0.6}, {1.0, 1.0}};
    const Reference reference(points);
    for (const auto& [option, input] : inputs) {
        CAPTURE(option);
        const Image before = starbench::point_input_image(input, image);
        Image changed = image;
        curves().apply(changed, curve(points, option));
        const Image after = starbench::point_input_image(input, changed);
        if (input == PointInput::samples) {
            CHECK(starbench::test::identical(before, image));
            continue;
        }
        REQUIRE(before.channels() == 1U);
        REQUIRE(after.channels() == 1U);
        std::size_t followed = 0;
        for (std::size_t i = 0; i < before.plane_size(); ++i) {
            const double x = before.samples()[i];
            const double y = after.samples()[i];
            if (std::isnan(x)) {
                CHECK(std::isnan(y));
                continue;
            }
            if (input == PointInput::chroma) {
                CHECK(y <= reference(x) + 1e-6);
            } else if (input == PointInput::lab_a || input == PointInput::lab_b) {
                // Towards the curve's value, as far as the range allows.
                CHECK(y >= std::min(x, reference(x)) - 1e-6);
                CHECK(y <= std::max(x, reference(x)) + 1e-6);
            } else if (input == PointInput::relative_chroma) {
                // As the curve says: within the range by its definition; beyond it (a share
                // above 1) the curve's slope 1 keeps the pixel.
                followed += std::abs(y - reference(x)) < 1e-5 ? 1U : 0U;
            } else if (input == PointInput::hue || input == PointInput::saturation) {
                // As the curve says where the colour stays in the range; else less colour.
                const double expected =
                    input == PointInput::hue ? std::fmod(reference(x), 1.0) : reference(x);
                const double distance = std::abs(y - expected);
                followed += std::min(distance, 1.0 - distance) < 1e-6 ? 1U : 0U;
            } else {
                CHECK_THAT(y, WithinAbs(reference(x), 1e-6));
            }
        }
        if (input == PointInput::hue || input == PointInput::saturation) {
            // Random colours: a third or more stay within the range with the curve's value.
            CHECK(followed > before.plane_size() / 3);
        }
        if (input == PointInput::relative_chroma) {
            CHECK(followed > before.plane_size() * 9 / 10);
        }
        // One pixel by point_inputs, as the image gives it.
        const std::array<float, 3> pixel{image.at(5, 3, 0), image.at(5, 3, 1), image.at(5, 3, 2)};
        const std::vector<double> values = starbench::point_inputs(input, pixel);
        REQUIRE(values.size() == 1U);
        CHECK(static_cast<float>(values.front()) == before.at(5, 3, 0));
    }
    CHECK(starbench::point_input_image(PointInput::blue, image).plane(0)[7] == image.plane(2)[7]);

    // A grey image: the samples, their lightness as greys, and no chroma.
    const Image mono = starbench::test::varied_image(9, 5, 1, 17);
    const Image mono_red = starbench::point_input_image(PointInput::red, mono);
    REQUIRE(mono_red.channels() == 1U);
    for (std::size_t i = 0; i < mono.sample_count(); ++i) {
        const float a = mono.samples()[i];
        CHECK((std::isnan(a) ? std::isnan(mono_red.samples()[i]) : mono_red.samples()[i] == a));
    }
    for (const PointInput colourful :
         {PointInput::chroma, PointInput::lab_a, PointInput::lab_b, PointInput::hue,
          PointInput::saturation, PointInput::relative_chroma}) {
        CHECK(starbench::point_input_image(colourful, mono).empty());
    }
    const std::vector<float> grey{0.5F};
    const std::array<float, 3> grey_pixel{0.5F, 0.5F, 0.5F};
    CHECK(starbench::point_inputs(PointInput::chroma, grey).empty());
    CHECK(starbench::point_inputs(PointInput::lightness, grey) ==
          starbench::point_inputs(PointInput::lightness, grey_pixel));
    CHECK_THAT(starbench::point_inputs(PointInput::lightness, grey).front(),
               WithinAbs(lab_of(grey_pixel).l / 100.0, 1e-12));
    // A pixel with a special value has no lightness; its channels stay.
    const std::array<float, 3> special{not_a_number, 0.5F, 0.5F};
    CHECK(std::isnan(starbench::point_inputs(PointInput::lightness, special).front()));
    CHECK(starbench::point_inputs(PointInput::green, special).front() == 0.5);
    CHECK(std::isnan(starbench::point_inputs(PointInput::hue, special).front()));
    // A grey has no hue, a saturation of 0 and a* = b* = 0 in the middle of the axis.
    CHECK(std::isnan(starbench::point_inputs(PointInput::hue, grey_pixel).front()));
    CHECK(starbench::point_inputs(PointInput::saturation, grey_pixel).front() == 0.0);
    CHECK(starbench::point_inputs(PointInput::lab_a, grey_pixel).front() == 0.5);
    CHECK(starbench::point_inputs(PointInput::lab_b, grey_pixel).front() == 0.5);
    CHECK(starbench::point_inputs(PointInput::relative_chroma, grey_pixel).front() == 0.0);
    // The relative chroma: 1 at the primaries, nothing where no colour of the range has the
    // lightness (black, white and beyond), none for a special value.
    CHECK_THAT(
        starbench::point_inputs(PointInput::relative_chroma, std::array<float, 3>{1.0F, 0.0F, 0.0F})
            .front(),
        WithinAbs(1.0, 1e-9));
    for (const std::array<float, 3> none :
         {std::array<float, 3>{0.0F, 0.0F, 0.0F}, std::array<float, 3>{1.0F, 1.0F, 1.0F},
          std::array<float, 3>{1.2F, 1.1F, 1.0F}, special}) {
        CHECK(std::isnan(starbench::point_inputs(PointInput::relative_chroma, none).front()));
    }
    // HSV of a colour: H as a fraction of the turn, S = (max - min) / max.
    const std::array<float, 3> orange{1.0F, 0.5F, 0.0F};
    CHECK_THAT(starbench::point_inputs(PointInput::hue, orange).front(),
               WithinAbs(1.0 / 12, 1e-12));
    CHECK(starbench::point_inputs(PointInput::saturation, orange).front() == 1.0);
    const std::array<float, 3> below{0.5F, -0.1F, 0.2F};
    CHECK(std::isnan(starbench::point_inputs(PointInput::saturation, below).front()));
    CHECK_THAT(starbench::point_inputs(PointInput::lab_a, orange).front(),
               WithinAbs(0.5 + lab_of(orange).a / 256.0, 1e-12));
    CHECK_THAT(starbench::point_inputs(PointInput::lab_b, orange).front(),
               WithinAbs(0.5 + lab_of(orange).b / 256.0, 1e-12));
}

TEST_CASE("curves gives the colours of a strip along the axis of the hue, a* and b*", "[curves]") {
    using starbench::PointInput;
    const std::vector<double> xs{0.0, 1.0 / 3.0, 2.0 / 3.0, 0.5, 1.0};
    const auto hues = starbench::point_input_colours(PointInput::hue, xs);
    REQUIRE(hues.size() == xs.size());
    CHECK((hues[0][0] > hues[0][1] && hues[0][0] > hues[0][2]));
    CHECK((hues[1][1] > hues[1][0] && hues[1][1] > hues[1][2]));
    CHECK((hues[2][2] > hues[2][0] && hues[2][2] > hues[2][1]));
    // 1 is the red of 0.
    CHECK(hues[4] == hues[0]);
    const auto a = starbench::point_input_colours(PointInput::lab_a, xs);
    const auto b = starbench::point_input_colours(PointInput::lab_b, xs);
    REQUIRE(a.size() == xs.size());
    REQUIRE(b.size() == xs.size());
    // Grey in the middle, green to red along a*, blue to yellow along b*.
    CHECK_THAT(a[3][0], WithinAbs(a[3][1], 1e-6));
    CHECK_THAT(a[3][2], WithinAbs(a[3][1], 1e-6));
    CHECK(a[0][1] > a[0][0]);
    CHECK(a[4][0] > a[4][1]);
    CHECK(b[0][2] > b[0][0]);
    CHECK(b[4][0] > b[4][2]);
    for (const auto& strip : {hues, a, b}) {
        for (const auto& colour : strip) {
            for (const float sample : colour) {
                CHECK((sample >= 0.0F && sample <= 1.0F));
            }
        }
    }
    for (const PointInput other :
         {PointInput::samples, PointInput::luminance, PointInput::chroma, PointInput::saturation,
          PointInput::red, PointInput::relative_chroma}) {
        CHECK(starbench::point_input_colours(other, xs).empty());
    }
}

TEST_CASE("curves through an identity in the colour spaces changes samples by at most a unit "
          "in the last place",
          "[curves]") {
    // Three points on the diagonal give the identity, computed through L*a*b* and back: every
    // sample comes back as itself or a neighbouring float.
    const PointList diagonal{{0.0, 0.0}, {0.5, 0.5}, {1.0, 1.0}};
    for (const char* mode :
         {"lightness", "chroma", "lab_a", "lab_b", "hue", "saturation", "relative_chroma"}) {
        CAPTURE(mode);
        Image image = starbench::test::varied_image(101, 67, 3, 18);
        const Image original = image;
        curves().apply(image, curve(diagonal, mode));
        std::size_t changed = 0;
        for (std::size_t i = 0; i < image.sample_count(); ++i) {
            const float a = original.samples()[i];
            const float b = image.samples()[i];
            CAPTURE(a, b);
            if (std::isnan(a)) {
                CHECK(std::isnan(b));
                continue;
            }
            CHECK((b == a || b == std::nextafter(a, 2.0F) || b == std::nextafter(a, -1.0F)));
            changed += a == b ? 0 : 1;
        }
        WARN(mode << ": samples one unit apart " << changed << " of " << image.sample_count());
    }
}

TEST_CASE("curves does not depend on the number of threads", "[curves]") {
    const unsigned cores = std::max(2U, std::thread::hardware_concurrency());
    for (const auto& [mode, interpolation] :
         {std::pair{"each_channel", "monotone"}, std::pair{"luminance", "monotone"},
          std::pair{"each_channel", "akima"}, std::pair{"luminance", "akima"},
          std::pair{"lightness", "monotone"}, std::pair{"chroma", "akima"},
          std::pair{"green", "monotone"}, std::pair{"lab_a", "spline"},
          std::pair{"lab_b", "linear"}, std::pair{"hue", "spline"},
          std::pair{"saturation", "monotone"}, std::pair{"each_channel", "spline"},
          std::pair{"relative_chroma", "akima"}}) {
        CAPTURE(mode, interpolation);
        Image original = starbench::test::varied_image(613, 409, 3, 8);
        starbench::test::add_special_values(original, 8);
        ParameterSet set =
            curve({{0.02, 0.0}, {0.2, 0.35}, {0.6, 0.7}, {0.9, 0.95}, {1.0, 1.0}}, mode);
        set.set("interpolation", std::string(interpolation));
        Image single = original;
        ExecutionContext one_thread;
        one_thread.thread_limit = 1;
        curves().apply(single, set, one_thread);
        for (const unsigned threads : {2U, 5U, cores, 0U}) {
            CAPTURE(threads);
            Image multi = original;
            ExecutionContext context;
            context.thread_limit = threads;
            curves().apply(multi, set, context);
            CHECK(starbench::test::identical(single, multi));
        }
    }
}

TEST_CASE("curves stops when cancelled and leaves the image as it was", "[curves]") {
    for (const char* mode : {"each_channel", "luminance"}) {
        CAPTURE(mode);
        const Image original = starbench::test::varied_image(512, 512, 3);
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
        CHECK_THROWS_AS(curves().apply(image, curve({{0.0, 0.1}, {1.0, 0.9}}, mode), context),
                        starbench::ProcessCancelled);
        CHECK(reports == 1);
        CHECK(starbench::test::identical(image, original));
    }
}

TEST_CASE("point_curve_values gives the curve of the process, as a user interface draws it",
          "[curves]") {
    const auto& parameter = std::get<starbench::PointListParameter>(
        curves().declaration().find_parameter("points")->kind);
    CHECK(parameter.curve == starbench::PointCurve::akima_cubic);

    // At every sample of a ramp, also outside 0 to 1 and at the points, the process gives the
    // curve's value rounded to a float.
    std::vector<float> ramp;
    for (int i = -40; i <= 1040; ++i) {
        ramp.push_back(static_cast<float>(i) / 1000.0F);
    }
    ramp.push_back(std::numeric_limits<float>::quiet_NaN());
    std::vector<double> positions(ramp.begin(), ramp.end());
    std::vector<PointList> lists = parameter.examples;
    lists.push_back(parameter.default_value);
    lists.push_back({{0.1, 0.9}, {0.3, 0.2}, {0.5, 0.5}, {0.52, 0.51}, {0.9, 0.05}});
    lists.push_back({{0.0, 0.0}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}});
    for (const auto& [interpolation, kind] :
         {std::pair{"monotone", starbench::PointCurve::monotone_cubic},
          std::pair{"akima", starbench::PointCurve::akima_cubic},
          std::pair{"spline", starbench::PointCurve::natural_cubic},
          std::pair{"linear", starbench::PointCurve::straight}}) {
        CAPTURE(interpolation);
        for (const PointList& points : lists) {
            CAPTURE(starbench::parameter_value_text(points));
            ParameterSet set = curve(points);
            set.set("interpolation", std::string(interpolation));
            // The curve the parameters choose.
            CHECK(starbench::point_curve_of(*curves().declaration().find_parameter("points"),
                                            set) == kind);
            const std::vector<float> processed = through(ramp, set);
            const std::vector<double> values =
                starbench::point_curve_values(kind, points, positions);
            REQUIRE(values.size() == ramp.size());
            for (std::size_t i = 0; i + 1 < ramp.size(); ++i) {
                CAPTURE(ramp[i]);
                CHECK(static_cast<float>(values[i]) == processed[i]);
            }
            CHECK(std::isnan(values.back()));
            // The curve passes through the points.
            for (const Point& point : points) {
                const double x = point.x;
                CHECK(starbench::point_curve_values(kind, points, std::span<const double>(&x, 1))
                          .front() == point.y);
            }
        }
    }
    // A parameter without a choice keeps its declared curve; other parameters have none.
    const ParameterSet defaults = curves().default_parameters();
    starbench::ParameterDeclaration plain = *curves().declaration().find_parameter("points");
    std::get<starbench::PointListParameter>(plain.kind).curve_choice.reset();
    std::get<starbench::PointListParameter>(plain.kind).curve = starbench::PointCurve::straight;
    CHECK(starbench::point_curve_of(plain, defaults) == starbench::PointCurve::straight);
    CHECK_THROWS_AS(
        starbench::point_curve_of(*curves().declaration().find_parameter("acts_on"), defaults),
        std::invalid_argument);
}

TEST_CASE("point_curve_values joins points with straight lines", "[curves]") {
    const PointList points{{0.2, 0.1}, {0.6, 0.9}, {0.8, 0.5}};
    const std::vector<double> xs{0.0, 0.2, 0.4, 0.6, 0.7, 0.8, 1.0};
    const std::vector<double> values =
        starbench::point_curve_values(starbench::PointCurve::straight, points, xs);
    REQUIRE(values.size() == xs.size());
    CHECK(values[0] == 0.1);
    CHECK(values[1] == 0.1);
    CHECK_THAT(values[2], WithinAbs(0.5, 1e-15));
    CHECK(values[3] == 0.9);
    CHECK_THAT(values[4], WithinAbs(0.7, 1e-15));
    CHECK(values[5] == 0.5);
    CHECK(values[6] == 0.5);

    // Beyond 0 and 1 with slope 1, as every curve of the process.
    const std::vector<double> outside{-0.5, 1.5};
    const std::vector<double> beyond =
        starbench::point_curve_values(starbench::PointCurve::straight, points, outside);
    CHECK_THAT(beyond[0], WithinAbs(-0.4, 1e-15));
    CHECK(beyond[1] == 1.0);

    // One point: a level line with slope 1 outside 0 to 1, for every curve.
    const PointList single{{0.5, 0.25}};
    const std::vector<double> around{-0.5, 0.0, 0.7, 1.0, 2.0};
    for (const auto kind :
         {starbench::PointCurve::straight, starbench::PointCurve::monotone_cubic,
          starbench::PointCurve::akima_cubic, starbench::PointCurve::natural_cubic}) {
        CHECK(starbench::point_curve_values(kind, single, around) ==
              std::vector<double>{-0.25, 0.25, 0.25, 0.25, 1.25});
    }

    // Points that are no valid value are refused.
    CHECK_THROWS_AS(starbench::point_curve_values(starbench::PointCurve::straight, PointList{}, xs),
                    std::invalid_argument);
    CHECK_THROWS_AS(starbench::point_curve_values(starbench::PointCurve::monotone_cubic,
                                                  PointList{{0.5, 0.0}, {0.5, 1.0}}, xs),
                    std::invalid_argument);
    CHECK_THROWS_AS(starbench::point_curve_values(
                        starbench::PointCurve::straight,
                        PointList{{0.0, std::numeric_limits<double>::infinity()}}, xs),
                    std::invalid_argument);
}

TEST_CASE("an adjustment layer of curves offers every mode", "[curves]") {
    const Image image = starbench::test::varied_image(21, 15, 3, 19);
    for (std::size_t m = 0; m < all_modes.size(); ++m) {
        const char* mode = all_modes[m];
        const char* shape = all_shapes[m % all_shapes.size()];
        CAPTURE(mode, shape);
        ParameterSet set = curve({{0.0, 0.0}, {0.3, 0.45}, {1.0, 1.0}}, mode);
        set.set("interpolation", std::string(shape));
        starbench::Document document(image);
        document.add_adjustment_layer(curves(), set, "Curves", 1);
        Image expected = image;
        curves().apply(expected, set);
        const auto rendered = document.render();
        REQUIRE(rendered != nullptr);
        REQUIRE(rendered->sample_count() == expected.sample_count());
        for (std::size_t i = 0; i < expected.sample_count(); ++i) {
            const float a = rendered->samples()[i];
            const float b = expected.samples()[i];
            CHECK((std::isnan(a) ? std::isnan(b) : a == b));
        }
    }
}

namespace {

/// The natural cubic spline through the points, computed apart from the process: the second
/// derivatives M_i from the tridiagonal system of the textbooks (M_0 = M_(n-1) = 0,
/// h_(i-1) M_(i-1) + 2 (h_(i-1) + h_i) M_i + h_i M_(i+1) = 6 (s_i - s_(i-1))), solved by
/// Gaussian elimination, and each piece in the form of the second derivatives; limited to 0 to 1
/// as the process limits it, level outside the points within 0 to 1.
class SplineReference {
  public:
    explicit SplineReference(const PointList& points) {
        for (const Point& point : points) {
            x_.push_back(point.x);
            y_.push_back(point.y);
        }
        const std::size_t n = x_.size();
        second_.assign(n, 0.0);
        if (n < 3) {
            return;
        }
        // The inner unknowns M_1 .. M_(n-2) in a dense matrix, by elimination with pivoting.
        const std::size_t m = n - 2;
        std::vector<std::vector<double>> matrix(m, std::vector<double>(m + 1, 0.0));
        for (std::size_t k = 0; k < m; ++k) {
            const std::size_t i = k + 1;
            const double h_left = x_[i] - x_[i - 1];
            const double h_right = x_[i + 1] - x_[i];
            if (k > 0) {
                matrix[k][k - 1] = h_left;
            }
            matrix[k][k] = 2.0 * (h_left + h_right);
            if (k + 1 < m) {
                matrix[k][k + 1] = h_right;
            }
            matrix[k][m] = 6.0 * ((y_[i + 1] - y_[i]) / h_right - (y_[i] - y_[i - 1]) / h_left);
        }
        for (std::size_t column = 0; column < m; ++column) {
            std::size_t pivot = column;
            for (std::size_t row = column + 1; row < m; ++row) {
                if (std::abs(matrix[row][column]) > std::abs(matrix[pivot][column])) {
                    pivot = row;
                }
            }
            std::swap(matrix[column], matrix[pivot]);
            for (std::size_t row = 0; row < m; ++row) {
                if (row != column) {
                    const double factor = matrix[row][column] / matrix[column][column];
                    for (std::size_t c = column; c <= m; ++c) {
                        matrix[row][c] -= factor * matrix[column][c];
                    }
                }
            }
        }
        for (std::size_t k = 0; k < m; ++k) {
            second_[k + 1] = matrix[k][m] / matrix[k][k];
        }
    }

    /// The spline at v within 0 to 1, not limited.
    [[nodiscard]] double unlimited(double v) const {
        if (v <= x_.front()) {
            return y_.front();
        }
        if (v >= x_.back()) {
            return y_.back();
        }
        std::size_t i = 0;
        while (x_[i + 1] <= v) {
            ++i;
        }
        const double h = x_[i + 1] - x_[i];
        const double left = x_[i + 1] - v;
        const double right = v - x_[i];
        return second_[i] * left * left * left / (6.0 * h) +
               second_[i + 1] * right * right * right / (6.0 * h) +
               (y_[i] / h - second_[i] * h / 6.0) * left +
               (y_[i + 1] / h - second_[i + 1] * h / 6.0) * right;
    }

    [[nodiscard]] double operator()(double v) const { return std::clamp(unlimited(v), 0.0, 1.0); }

    /// The second derivative of the spline at the point i.
    [[nodiscard]] double second(std::size_t i) const { return second_[i]; }

  private:
    std::vector<double> x_;
    std::vector<double> y_;
    std::vector<double> second_;
};

std::vector<double> curve_at(starbench::PointCurve kind, const PointList& points,
                             const std::vector<double>& xs) {
    return starbench::point_curve_values(kind, points, xs);
}

/// HSV of samples as Smith defines it (hue in turns), apart from the engine.
std::array<double, 3> hsv_of(const std::array<float, 3>& rgb) {
    const double r = rgb[0];
    const double g = rgb[1];
    const double b = rgb[2];
    const double v = std::max({r, g, b});
    const double spread = v - std::min({r, g, b});
    double h = 0.0;
    if (spread > 0.0) {
        if (v == r) {
            h = (g - b) / spread;
        } else if (v == g) {
            h = 2.0 + (b - r) / spread;
        } else {
            h = 4.0 + (r - g) / spread;
        }
    }
    h /= 6.0;
    h -= std::floor(h);
    return {h, v > 0.0 ? spread / v : 0.0, v};
}

/// The distance of two fractions of a turn, from 0 to 1/2.
double turn_distance(double first, double second) {
    const double d = std::abs(first - second) - std::floor(std::abs(first - second));
    return std::min(d, 1.0 - d);
}

} // namespace

TEST_CASE("curves with the cubic spline is the natural spline through the points", "[curves]") {
    std::mt19937 random(53);
    std::vector<PointList> lists{{{0.0, 0.0}, {0.25, 0.5}, {0.75, 0.5}, {1.0, 1.0}},
                                 {{0.0, 0.2}, {0.3, 0.3}, {0.5, 0.6}, {0.8, 0.55}, {1.0, 0.8}},
                                 {{0.1, 0.1}, {0.2, 0.15}, {0.6, 0.7}, {0.9, 0.85}}};
    for (int i = 0; i < 40; ++i) {
        lists.push_back(random_points(random, 3 + static_cast<std::size_t>(i % 12)));
    }
    std::vector<double> xs;
    for (int i = 0; i <= 2000; ++i) {
        xs.push_back(i / 2000.0);
    }
    for (const PointList& points : lists) {
        CAPTURE(starbench::parameter_value_text(points));
        const SplineReference reference(points);
        const std::vector<double> values =
            curve_at(starbench::PointCurve::natural_cubic, points, xs);
        for (std::size_t i = 0; i < xs.size(); ++i) {
            CAPTURE(xs[i]);
            CHECK_THAT(values[i], WithinAbs(reference(xs[i]), 1e-9));
            CHECK((values[i] >= 0.0 && values[i] <= 1.0));
        }
        // Through every point, exactly.
        for (const Point& point : points) {
            const double x = point.x;
            CHECK(curve_at(starbench::PointCurve::natural_cubic, points, {x}).front() == point.y);
        }
    }

    // Twice continuously differentiable at the inner points, with a second derivative of 0 at
    // the ends: one-sided difference quotients of the curve against the reference's M_i.
    const PointList smooth{{0.0, 0.2}, {0.3, 0.3}, {0.5, 0.6}, {0.8, 0.55}, {1.0, 0.8}};
    const SplineReference reference(smooth);
    constexpr double step = 1e-4;
    for (std::size_t i = 0; i < smooth.size(); ++i) {
        const double x = smooth[i].x;
        CAPTURE(x);
        if (i > 0) {
            const auto left =
                curve_at(starbench::PointCurve::natural_cubic, smooth, {x - 2 * step, x - step, x});
            const double second = (left[0] - 2.0 * left[1] + left[2]) / (step * step);
            CHECK_THAT(second, WithinAbs(reference.second(i), 5e-2));
        }
        if (i + 1 < smooth.size()) {
            const auto right =
                curve_at(starbench::PointCurve::natural_cubic, smooth, {x, x + step, x + 2 * step});
            const double second = (right[0] - 2.0 * right[1] + right[2]) / (step * step);
            CHECK_THAT(second, WithinAbs(reference.second(i), 5e-2));
        }
        if (i > 0 && i + 1 < smooth.size()) {
            // The same slope from both sides.
            const auto around =
                curve_at(starbench::PointCurve::natural_cubic, smooth, {x - step, x, x + step});
            CHECK_THAT((around[1] - around[0]) / step,
                       WithinAbs((around[2] - around[1]) / step, 5e-3));
        }
    }
    CHECK(reference.second(0) == 0.0);

    // It swings beyond the points and is cut at 0 and 1.
    const PointList peak{{0.0, 0.0}, {0.3, 0.6}, {0.5, 1.0}, {0.6, 0.95}, {1.0, 0.3}};
    const std::vector<double> spline = curve_at(starbench::PointCurve::natural_cubic, peak, xs);
    CHECK(*std::max_element(spline.begin(), spline.end()) == 1.0);
    const SplineReference unlimited(peak);
    double highest = 0.0;
    for (const double x : xs) {
        highest = std::max(highest, unlimited.unlimited(x));
    }
    CHECK(highest > 1.0);

    // Collinear points give their line; two points the straight line of every curve, bit for bit.
    const PointList line{{0.0, 0.1}, {0.2, 0.26}, {0.6, 0.58}, {1.0, 0.9}};
    for (const double x : xs) {
        CHECK_THAT(curve_at(starbench::PointCurve::natural_cubic, line, {x}).front(),
                   WithinAbs(0.1 + 0.8 * x, 1e-14));
    }
    const PointList two{{0.1, 0.2}, {0.7, 0.9}};
    CHECK(curve_at(starbench::PointCurve::natural_cubic, two, xs) ==
          curve_at(starbench::PointCurve::monotone_cubic, two, xs));
    CHECK(curve_at(starbench::PointCurve::straight, two, xs) ==
          curve_at(starbench::PointCurve::monotone_cubic, two, xs));

    // The process gives the curve rounded once to a float.
    std::vector<float> ramp;
    for (int i = -50; i <= 1050; ++i) {
        ramp.push_back(static_cast<float>(i) / 1000.0F);
    }
    std::vector<double> positions(ramp.begin(), ramp.end());
    for (const PointList& points : {peak, lists[1]}) {
        ParameterSet set = curve(points);
        set.set("interpolation", std::string("spline"));
        const std::vector<float> processed = through(ramp, set);
        const std::vector<double> expected =
            curve_at(starbench::PointCurve::natural_cubic, points, positions);
        for (std::size_t i = 0; i < ramp.size(); ++i) {
            CHECK(static_cast<float>(expected[i]) == processed[i]);
        }
    }
}

TEST_CASE("curves with straight lines joins the points by hand-computed segments", "[curves]") {
    const PointList points{{0.1, 0.2}, {0.4, 0.8}, {0.5, 0.3}, {0.9, 0.9}};
    ParameterSet set = curve(points);
    set.set("interpolation", std::string("linear"));
    const std::vector<float> samples{-0.2F, 0.0F, 0.1F, 0.25F, 0.4F, 0.45F,
                                     0.5F,  0.7F, 0.9F, 1.0F,  1.3F};
    const std::vector<float> result = through(samples, set);
    // Level at 0.2 left of the first point and at 0.9 right of the last, slope 1 beyond 0 and 1;
    // between the points y_i + (v - x_i) (y_(i+1) - y_i) / (x_(i+1) - x_i).
    const auto segment = [](double v, double x0, double y0, double x1, double y1) {
        return y0 + (v - x0) * (y1 - y0) / (x1 - x0);
    };
    const std::vector<double> expected{-0.2 + 0.2,
                                       0.2,
                                       0.2,
                                       segment(0.25F, 0.1, 0.2, 0.4, 0.8),
                                       0.8,
                                       segment(0.45F, 0.4, 0.8, 0.5, 0.3),
                                       0.3,
                                       segment(0.7F, 0.5, 0.3, 0.9, 0.9),
                                       0.9,
                                       0.9,
                                       static_cast<double>(1.3F) + 0.9 - 1.0};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        CAPTURE(samples[i]);
        CHECK_THAT(result[i], WithinAbs(expected[i], 1e-6));
    }
    // The corners: the slopes on either side of a point are the secants of the two segments.
    const auto values = curve_at(starbench::PointCurve::straight, points, {0.39, 0.4, 0.41});
    CHECK_THAT((values[1] - values[0]) / 0.01, WithinAbs(2.0, 1e-9));
    CHECK_THAT((values[2] - values[1]) / 0.01, WithinAbs(-5.0, 1e-9));
}

TEST_CASE("curves reads stored settings of the curve shape as before", "[curves]") {
    const auto& parameter = *curves().declaration().find_parameter("points");
    // A set stored without the shape: monotone, the default before Akima. Readers of stored
    // sets start from the stored defaults.
    ParameterSet set = curves().stored_parameters();
    set.set_from_text("points", "0,0; 0.3,0.6; 1,1");
    CHECK(starbench::point_curve_of(parameter, set) == starbench::PointCurve::monotone_cubic);
    // A set made anew without the shape (a call, a new window): Akima.
    ParameterSet made = curves().default_parameters();
    made.set_from_text("points", "0,0; 0.3,0.6; 1,1");
    CHECK(starbench::point_curve_of(parameter, made) == starbench::PointCurve::akima_cubic);
    set.set_from_text("interpolation", "akima");
    CHECK(starbench::point_curve_of(parameter, set) == starbench::PointCurve::akima_cubic);
    set.set_from_text("interpolation", "spline");
    CHECK(starbench::point_curve_of(parameter, set) == starbench::PointCurve::natural_cubic);
    set.set_from_text("interpolation", "linear");
    CHECK(starbench::point_curve_of(parameter, set) == starbench::PointCurve::straight);
    // A set stored with each_channel, as every set of earlier versions.
    set.set_from_text("acts_on", "each_channel");
    CHECK(starbench::point_input_of(parameter, set) == starbench::PointInput::samples);
}

TEST_CASE("curves runs every target with every shape", "[curves]") {
    const PointList points{{0.0, 0.05}, {0.3, 0.45}, {0.6, 0.55}, {1.0, 0.95}};
    for (const char* mode : all_modes) {
        for (const char* shape : all_shapes) {
            CAPTURE(mode, shape);
            Image original = starbench::test::varied_image(19, 11, 3, 21);
            starbench::test::add_special_values(original, 21);
            ParameterSet set = curve(points, mode);
            set.set("interpolation", std::string(shape));
            Image image = original;
            curves().apply(image, set);
            // Pixels within 0 to 1 stay within it.
            const std::size_t plane = image.plane_size();
            std::size_t outside = 0;
            for (std::size_t i = 0; i < plane; ++i) {
                bool inside = true;
                for (std::size_t c = 0; c < 3; ++c) {
                    const float v = original.samples()[c * plane + i];
                    inside = inside && v >= 0.0F && v <= 1.0F;
                }
                for (std::size_t c = 0; c < 3 && inside; ++c) {
                    const float v = image.samples()[c * plane + i];
                    outside += v >= 0.0F && v <= 1.0F ? 0U : 1U;
                }
            }
            CHECK(outside == 0U);
        }
    }
}

TEST_CASE("curves on a* or b* moves that axis and keeps the other and L*", "[curves]") {
    for (const bool b_axis : {false, true}) {
        const char* mode = b_axis ? "lab_b" : "lab_a";
        for (const PointList& points :
             {PointList{{0.0, 0.0}, {0.5, 0.5}, {0.7, 0.8}, {1.0, 1.0}},
              PointList{{0.0, 0.0}, {0.5, 0.56}, {1.0, 1.0}}, PointList{{0.0, 0.2}, {1.0, 0.8}}}) {
            CAPTURE(mode, starbench::parameter_value_text(points));
            const Reference reference(points);
            const ParameterSet set = curve(points, mode);
            std::size_t kept = 0;
            std::size_t brought_back = 0;
            for (const auto& in : test_colours()) {
                CAPTURE(in[0], in[1], in[2]);
                const auto out = pixel_through(in, set);
                const Lab before = lab_of(in);
                const Lab after = lab_of(out);
                CHECK_THAT(after.l, WithinAbs(before.l, 1e-4));
                CHECK_THAT(b_axis ? after.a : after.b,
                           WithinAbs(b_axis ? before.a : before.b, 1e-4));
                for (const float sample : out) {
                    CHECK((sample >= 0.0F && sample <= 1.0F));
                }
                const double value = b_axis ? before.b : before.a;
                const double moved = b_axis ? after.b : after.a;
                const double expected = 256.0 * (reference(0.5 + value / 256.0) - 0.5);
                if (std::abs(moved - expected) < 1e-4) {
                    ++kept;
                } else {
                    // Towards the curve's value, as far as the range allows.
                    CHECK(on_edge(out));
                    CHECK(moved >= std::min(value, expected) - 1e-4);
                    CHECK(moved <= std::max(value, expected) + 1e-4);
                    ++brought_back;
                }
            }
            CHECK(kept > 100U);
            WARN(mode << " " << starbench::parameter_value_text(points) << ": kept " << kept
                      << ", brought back " << brought_back);
        }
    }
    // A grey stays bit for bit under a curve through the middle and takes a tint under one that
    // lifts the middle.
    const std::array<float, 3> grey{0.4F, 0.4F, 0.4F};
    CHECK(pixel_through(grey, curve({{0.0, 0.0}, {0.5, 0.5}, {0.7, 0.8}, {1.0, 1.0}}, "lab_a")) ==
          grey);
    const auto warmed = pixel_through(grey, curve({{0.0, 0.0}, {0.5, 0.55}, {1.0, 1.0}}, "lab_a"));
    CHECK_THAT(lab_of(warmed).a, WithinAbs(256.0 * 0.05, 1e-3));
    CHECK_THAT(lab_of(warmed).l, WithinAbs(lab_of(grey).l, 1e-4));
    const auto yellowed =
        pixel_through(grey, curve({{0.0, 0.0}, {0.5, 0.55}, {1.0, 1.0}}, "lab_b"));
    CHECK(lab_of(yellowed).b > 10.0);
    // Special values stay.
    const auto special =
        pixel_through({not_a_number, 0.5F, 0.2F}, curve({{0.0, 0.1}, {1.0, 0.9}}, "lab_b"));
    CHECK(std::isnan(special[0]));
    CHECK(special[1] == 0.5F);
    CHECK(special[2] == 0.2F);
}

TEST_CASE("curves on the HSV hue and saturation keeps the CIE lightness", "[curves]") {
    for (const bool hue : {true, false}) {
        const char* mode = hue ? "hue" : "saturation";
        for (const PointList& points :
             {PointList{{0.0, 0.0}, {0.3, 0.4}, {1.0, 1.0}},
              PointList{{0.0, 0.0}, {0.5, 0.35}, {1.0, 1.0}},
              PointList{{0.0, 0.0}, {0.2, 0.35}, {0.6, 0.9}, {1.0, 1.0}}}) {
            CAPTURE(mode, starbench::parameter_value_text(points));
            const Reference reference(points);
            const ParameterSet set = curve(points, mode);
            std::size_t kept = 0;
            std::size_t brought_back = 0;
            for (const auto& in : test_colours()) {
                CAPTURE(in[0], in[1], in[2]);
                const auto out = pixel_through(in, set);
                const Lab before = lab_of(in);
                const Lab after = lab_of(out);
                // L* stays, always.
                CHECK_THAT(after.l, WithinAbs(before.l, 1e-4));
                for (const float sample : out) {
                    CHECK((sample >= 0.0F && sample <= 1.0F));
                }
                const auto hsv_before = hsv_of(in);
                const auto hsv_after = hsv_of(out);
                if (!(hsv_before[1] > 0.0)) {
                    // A grey stays bit for bit.
                    CHECK(out == in);
                    continue;
                }
                const double expected_h =
                    hue ? reference(hsv_before[0]) - std::floor(reference(hsv_before[0]))
                        : hsv_before[0];
                const double expected_s = hue ? hsv_before[1] : reference(hsv_before[1]);
                const bool follows = turn_distance(hsv_after[0], expected_h) < 1e-5 &&
                                     std::abs(hsv_after[1] - expected_s) < 1e-5;
                if (follows || hsv_after[1] < 1e-3) {
                    ++kept;
                } else {
                    // Brought back into the range: less chroma, L* kept, on the edge.
                    CHECK(on_edge(out));
                    ++brought_back;
                }
            }
            CHECK(kept > 100U);
            WARN(mode << " " << starbench::parameter_value_text(points) << ": kept " << kept
                      << ", brought back " << brought_back);
        }
    }

    // The hue axis is a circle: a curve that ends at 1 gives the red of 0.
    const ParameterSet full_turn = curve({{0.0, 0.0}, {0.9, 1.0}, {1.0, 1.0}}, "hue");
    const std::array<float, 3> magenta_red{0.8F, 0.2F, 0.5F};
    const auto turned = hsv_of(pixel_through(magenta_red, full_turn));
    CHECK(turn_distance(turned[0], 0.0) < 1e-5);
    // Greys, black, pixels with a sample below 0 or not finite stay as they are.
    const ParameterSet boost = curve({{0.0, 0.0}, {0.3, 0.6}, {1.0, 1.0}}, "saturation");
    for (const std::array<float, 3>& kept :
         std::vector<std::array<float, 3>>{{0.4F, 0.4F, 0.4F},
                                           {0.0F, 0.0F, 0.0F},
                                           {0.5F, -0.01F, 0.2F},
                                           {not_a_number, 0.5F, 0.2F},
                                           {0.5F, infinite, 0.2F}}) {
        CAPTURE(kept[0], kept[1], kept[2]);
        const auto out = pixel_through(kept, boost);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::bit_cast<std::uint32_t>(out[c]) == std::bit_cast<std::uint32_t>(kept[c]));
        }
        const auto shifted = pixel_through(kept, curve({{0.0, 0.2}, {1.0, 0.7}}, "hue"));
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::bit_cast<std::uint32_t>(shifted[c]) ==
                  std::bit_cast<std::uint32_t>(kept[c]));
        }
    }
    // Without saturation every pixel becomes the grey of its lightness.
    const std::array<float, 3> orange{0.9F, 0.5F, 0.1F};
    const auto flat = pixel_through(orange, curve({{0.0, 0.0}, {1.0, 0.0}}, "saturation"));
    CHECK(flat[0] == flat[1]);
    CHECK(flat[1] == flat[2]);
    CHECK_THAT(lab_of(flat).l, WithinAbs(lab_of(orange).l, 1e-4));
    // A yellow turned to blue at the same S and V would be much darker: it keeps L*, and the
    // range takes most of its colour.
    const std::array<float, 3> yellow{0.9F, 0.9F, 0.1F};
    const auto blue = pixel_through(yellow, curve({{0.0, 0.5}, {1.0, 1.0}}, "hue"));
    CHECK_THAT(lab_of(blue).l, WithinAbs(lab_of(yellow).l, 1e-4));
    CHECK(lab_of(blue).chroma() < 0.5 * lab_of(yellow).chroma());
    CHECK(blue[2] > blue[0]);
}

namespace {

/// The linear samples of a colour of L*a*b*, by the inverse of lab_of's matrix (Cramer's rule).
std::array<double, 3> linear_of_lab(double l, double a, double b) {
    constexpr double delta = 6.0 / 29.0;
    const auto inverse = [](double t) {
        return t > delta ? t * t * t : 3.0 * delta * delta * (t - 4.0 / 29.0);
    };
    const double fy = (l + 16.0) / 116.0;
    const std::array<double, 3> xyz{0.9505 * inverse(fy + a / 500.0), inverse(fy),
                                    1.0890 * inverse(fy - b / 200.0)};
    const std::array<std::array<double, 3>, 3> m{
        {{0.4124, 0.3576, 0.1805}, {0.2126, 0.7152, 0.0722}, {0.0193, 0.1192, 0.9505}}};
    const auto determinant = [](const std::array<std::array<double, 3>, 3>& n) {
        return n[0][0] * (n[1][1] * n[2][2] - n[1][2] * n[2][1]) -
               n[0][1] * (n[1][0] * n[2][2] - n[1][2] * n[2][0]) +
               n[0][2] * (n[1][0] * n[2][1] - n[1][1] * n[2][0]);
    };
    const double whole = determinant(m);
    std::array<double, 3> linear{};
    for (std::size_t column = 0; column < 3; ++column) {
        auto replaced = m;
        for (std::size_t row = 0; row < 3; ++row) {
            replaced[row][column] = xyz[row];
        }
        linear[column] = determinant(replaced) / whole;
    }
    return linear;
}

/// The largest chroma of a colour of L* l and the hue angle h within linear samples 0 to 1,
/// apart from the process: steps of 0.05 out from the grey, then halving.
double reference_largest_chroma(double l, double h) {
    const auto inside = [l, h](double chroma) {
        const auto linear = linear_of_lab(l, chroma * std::cos(h), chroma * std::sin(h));
        return std::all_of(linear.begin(), linear.end(),
                           [](double v) { return v >= -1e-9 && v <= 1.0 + 1e-9; });
    };
    double good = 0.0;
    while (inside(good + 0.05)) {
        good += 0.05;
    }
    double bad = good + 0.05;
    for (int step = 0; step < 60; ++step) {
        const double middle = 0.5 * (good + bad);
        (inside(middle) ? good : bad) = middle;
    }
    return good;
}

double relative_chroma_input(const std::array<float, 3>& rgb) {
    return starbench::point_inputs(starbench::PointInput::relative_chroma, rgb).front();
}

} // namespace

TEST_CASE("curves in an approximation stays within float resolution of the exact result",
          "[curves]") {
    // The quick pass of a preview (ExecutionContext::approximate) stops the range rule's
    // bisection at about the resolution of a float; the exact result stays as it was.
    std::mt19937 random(11);
    std::uniform_real_distribution<float> dark(-0.0005F, 0.004F);
    std::uniform_real_distribution<float> any(0.0F, 1.0F);
    std::uniform_int_distribution<int> kind(0, 3);
    Image image(48, 48, 3);
    for (float& sample : image.samples()) {
        switch (kind(random)) {
        case 0:
            sample = std::max(0.0F, dark(random));
            break;
        case 1:
            sample = 1.0F;
            break;
        case 2:
            sample = 0.0F;
            break;
        default:
            sample = any(random);
            break;
        }
    }
    for (const char* mode :
         {"lightness", "lab_a", "lab_b", "chroma", "hue", "saturation", "relative_chroma"}) {
        for (const PointList& points : {PointList{{0.0, 0.0}, {0.5, 0.62}, {1.0, 1.0}},
                                        PointList{{0.0, 0.0}, {0.5, 0.38}, {1.0, 1.0}}}) {
            CAPTURE(mode, starbench::parameter_value_text(points));
            const ParameterSet set = curve(points, mode);
            Image exact = image;
            curves().apply(exact, set);
            Image quick = image;
            ExecutionContext context;
            context.approximate = true;
            curves().apply(quick, set, context);
            for (std::size_t i = 0; i < exact.sample_count(); ++i) {
                CHECK_THAT(quick.samples()[i], WithinAbs(exact.samples()[i], 1e-6));
            }
        }
    }
}

TEST_CASE("curves on the relative chroma keeps L*, the hue angle and the range", "[curves]") {
    // The share against an edge computed apart from the process.
    for (const auto& in : test_colours()) {
        const Lab lab = lab_of(in);
        if (lab.chroma() < 0.5 || lab.l < 1.0 || lab.l > 99.0 ||
            std::any_of(in.begin(), in.end(), [](float v) { return v < 0.0F || v > 1.0F; })) {
            continue;
        }
        CAPTURE(in[0], in[1], in[2]);
        // A colour of the range beyond where the line from the grey first leaves it (bright
        // yellows) is the edge itself.
        const double share =
            std::min(1.0, lab.chroma() / reference_largest_chroma(lab.l, lab.hue()));
        CHECK_THAT(relative_chroma_input(in), WithinAbs(share, 2e-3));
    }
    for (const PointList& points :
         {PointList{{0.0, 0.0}, {0.2, 0.35}, {1.0, 1.0}},
          PointList{{0.0, 0.0}, {0.5, 0.25}, {1.0, 1.0}}, PointList{{0.0, 0.0}, {1.0, 0.0}},
          PointList{{0.0, 0.0}, {0.0001, 1.0}, {1.0, 1.0}}}) {
        CAPTURE(starbench::parameter_value_text(points));
        const Reference reference(points);
        const ParameterSet set = curve(points, "relative_chroma");
        for (const auto& in : test_colours()) {
            CAPTURE(in[0], in[1], in[2]);
            const auto out = pixel_through(in, set);
            const Lab before = lab_of(in);
            const Lab after = lab_of(out);
            CHECK_THAT(after.l, WithinAbs(before.l, 1e-4));
            for (const float sample : out) {
                // Never out of the range: the curve asks for at most the largest chroma.
                CHECK((sample >= 0.0F && sample <= 1.0F));
            }
            if (before.chroma() < 1e-3) {
                CHECK(out == in);
                continue;
            }
            if (after.chroma() > 0.1) {
                CHECK(angle_between(after.hue(), before.hue()) < 1e-4);
            }
            // The share follows the curve, within the rounding of the samples; nothing is
            // brought back.
            const double x = relative_chroma_input(in);
            if (before.l > 1.0 && before.l < 99.0) {
                CHECK_THAT(relative_chroma_input(out), WithinAbs(reference(x), 1e-4));
            }
        }
    }
    // The most chroma there is: every colour on the edge of the range, its L* and hue kept.
    const auto purest = pixel_through(
        {0.6F, 0.3F, 0.2F}, curve({{0.0, 0.0}, {0.0001, 1.0}, {1.0, 1.0}}, "relative_chroma"));
    CHECK(on_edge(purest));
    // A bright yellow: the line of its L* and hue from the grey leaves the range (red above 1)
    // and comes back to it. It counts as the edge; a lower share is brought back into the
    // range with its L* and hue.
    for (const std::array<float, 3> yellow :
         {std::array<float, 3>{1.0F, 1.0F, 0.0F}, std::array<float, 3>{1.0F, 0.96F, 0.0F}}) {
        CAPTURE(yellow[1]);
        CHECK(relative_chroma_input(yellow) == 1.0);
        const auto paler =
            pixel_through(yellow, curve({{0.0, 0.0}, {1.0, 0.6}}, "relative_chroma"));
        for (const float sample : paler) {
            CHECK((sample >= 0.0F && sample <= 1.0F));
        }
        CHECK_THAT(lab_of(paler).l, WithinAbs(lab_of(yellow).l, 1e-4));
        CHECK(angle_between(lab_of(paler).hue(), lab_of(yellow).hue()) < 1e-4);
        CHECK(lab_of(paler).chroma() < lab_of(yellow).chroma());
    }
    // Greys, black, white, special values and pixels whose luminance is beyond 0 to 1 stay
    // bit for bit.
    const ParameterSet boost = curve({{0.0, 0.0}, {0.3, 0.6}, {1.0, 1.0}}, "relative_chroma");
    for (const std::array<float, 3>& kept :
         std::vector<std::array<float, 3>>{{0.4F, 0.4F, 0.4F},
                                           {0.0F, 0.0F, 0.0F},
                                           {1.0F, 1.0F, 1.0F},
                                           {1.3F, 1.2F, 1.1F},
                                           {not_a_number, 0.5F, 0.2F},
                                           {0.5F, infinite, 0.2F}}) {
        CAPTURE(kept[0], kept[1], kept[2]);
        const auto out = pixel_through(kept, boost);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::bit_cast<std::uint32_t>(out[c]) == std::bit_cast<std::uint32_t>(kept[c]));
        }
    }
    // A pixel beyond the range (a sample below 0) has a share above 1: a curve that ends at
    // (1, 1) continues there with slope 1 and keeps it; one that ends lower takes colour away
    // within the range of its own samples, L* and the hue kept.
    const std::array<float, 3> beyond{0.6F, -0.05F, 0.3F};
    CHECK(relative_chroma_input(beyond) > 1.0);
    CHECK(pixel_through(beyond, boost) == beyond);
    const auto weaker = pixel_through(beyond, curve({{0.0, 0.0}, {1.0, 0.5}}, "relative_chroma"));
    CHECK_THAT(lab_of(weaker).l, WithinAbs(lab_of(beyond).l, 1e-4));
    CHECK(angle_between(lab_of(weaker).hue(), lab_of(beyond).hue()) < 1e-4);
    CHECK(lab_of(weaker).chroma() < lab_of(beyond).chroma());
    for (const float sample : weaker) {
        CHECK((sample >= -0.05F && sample <= 1.0F));
    }
}

TEST_CASE("curves on the relative chroma counts dark colour noise for less than HSV does",
          "[curves]") {
    // A dark pixel with a little colour noise and a brighter one with more chroma (the case of
    // the HSV saturation's description): the HSV saturation rates the dark one 3.5 times as
    // saturated, the relative chroma a little over twice. Near black little colour fits, so
    // that the share of the dark pixel is still the larger.
    const std::array<float, 3> dark{0.010F, 0.012F, 0.011F};
    const std::array<float, 3> brighter{0.2F, 0.21F, 0.205F};
    REQUIRE(lab_of(dark).chroma() < lab_of(brighter).chroma());
    const auto hsv_saturation = [](const std::array<float, 3>& rgb) {
        return starbench::point_inputs(starbench::PointInput::saturation, rgb).front();
    };
    const double hsv_ratio = hsv_saturation(dark) / hsv_saturation(brighter);
    const double relative_ratio = relative_chroma_input(dark) / relative_chroma_input(brighter);
    CHECK(hsv_ratio > 3.0);
    CHECK(relative_ratio < 2.5);
    CHECK(relative_ratio > 1.0);
    // A boost that leaves weak colour (shares up to 0.1) alone and strengthens the rest lifts
    // the chroma of the dark pixel less on the relative chroma than on the HSV saturation.
    const PointList protecting{{0.0, 0.0}, {0.1, 0.1}, {0.3, 0.5}, {1.0, 1.0}};
    const auto chroma_gain = [&](const char* mode) {
        return lab_of(pixel_through(dark, curve(protecting, mode))).chroma() /
               lab_of(dark).chroma();
    };
    const double hsv_gain = chroma_gain("saturation");
    const double relative_gain = chroma_gain("relative_chroma");
    WARN("chroma of the dark pixel times " << hsv_gain << " (HSV saturation), " << relative_gain
                                           << " (relative chroma)");
    CHECK(relative_gain < hsv_gain);
    // A boost that starts at 0 with a slope above 1 lifts small shares of both by about that
    // slope: both measures are proportional to the chroma there.
    const PointList from_zero{{0.0, 0.0}, {0.4, 0.5}, {1.0, 1.0}};
    const double hsv_lift = lab_of(pixel_through(dark, curve(from_zero, "saturation"))).chroma() /
                            lab_of(dark).chroma();
    const double relative_lift =
        lab_of(pixel_through(dark, curve(from_zero, "relative_chroma"))).chroma() /
        lab_of(dark).chroma();
    WARN("with a boost from 0: times " << hsv_lift << " (HSV saturation), " << relative_lift
                                       << " (relative chroma)");
    CHECK(relative_lift > 1.0);
    CHECK(hsv_lift > 1.0);
}

TEST_CASE("curves refuses the colour targets on an image without three channels", "[curves]") {
    for (const char* mode : {"chroma", "lab_a", "lab_b", "hue", "saturation", "relative_chroma"}) {
        const ParameterSet set = curve({{0.0, 0.0}, {0.2, 0.35}, {1.0, 1.0}}, mode);
        for (const std::size_t channels : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
            CAPTURE(mode, channels);
            const auto problem = curves().check_for(set, starbench::ImageSize{10, 10, channels});
            REQUIRE(problem.has_value());
            CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("three channels"));
        }
        CHECK_THAT(*curves().check_for(set, starbench::ImageSize{10, 10, 1}),
                   Catch::Matchers::ContainsSubstring("grey image"));
        CHECK_FALSE(curves().check_for(set, starbench::ImageSize{10, 10, 3}).has_value());
    }
}

// --- several targets in one step ------------------------------------------------------------

namespace {

/// The list of a target by its option of acts_on.
std::string list_of(const std::string& mode) {
    return mode == "each_channel" ? std::string("points") : "points_" + mode;
}

/// The targets in the order the process applies them.
constexpr std::array<const char*, 12> applied_order{
    "red",   "green", "blue",   "each_channel",    "luminance", "lightness",
    "lab_a", "lab_b", "chroma", "relative_chroma", "hue",       "saturation"};

/// A curve of each target that changes it noticeably, as its own list.
PointList changing_curve(std::size_t index) {
    const double bend = 0.04 * static_cast<double>(index % 5);
    return {{0.0, 0.02}, {0.3, 0.38 - bend}, {0.7, 0.62 + bend}, {1.0, 0.97}};
}

/// A set of the defaults with one list.
ParameterSet alone(const std::string& mode, const PointList& points, const char* shape = "akima") {
    ParameterSet set = curves().default_parameters();
    set.set(list_of(mode), points);
    set.set("interpolation", std::string(shape));
    return set;
}

} // namespace

TEST_CASE("curves reads acts_on with points as the list of that target", "[curves]") {
    Image original = starbench::test::varied_image(37, 23, 3, 41);
    starbench::test::add_special_values(original, 41);
    const PointList points{{0.0, 0.0}, {0.25, 0.4}, {0.7, 0.8}, {1.0, 1.0}};
    for (const char* mode : all_modes) {
        for (const char* shape : all_shapes) {
            CAPTURE(mode, shape);
            ParameterSet old_form = curve(points, mode);
            old_form.set("interpolation", std::string(shape));
            Image a = original;
            Image b = original;
            curves().apply(a, old_form);
            curves().apply(b, alone(mode, points, shape));
            CHECK(starbench::test::identical(a, b));
        }
    }
    // acts_on naming a target whose own list is changed too is refused, with the reason.
    ParameterSet both = curve(points, "lightness");
    both.set("points_lightness", points);
    const auto problem = curves().check_for(both, starbench::ImageSize{10, 10, 3});
    REQUIRE(problem.has_value());
    CHECK_THAT(*problem, Catch::Matchers::ContainsSubstring("points_lightness"));
    // So is a changed list beside acts_on naming its target with the straight line in points:
    // points would replace it. With both straight, nothing changes.
    ParameterSet straight = alone("lightness", points);
    straight.set("acts_on", std::string("lightness"));
    CHECK(curves().check_for(straight, starbench::ImageSize{10, 10, 3}).has_value());
    straight.set("points_lightness", PointList{{0.0, 0.0}, {1.0, 1.0}});
    CHECK_FALSE(curves().check_for(straight, starbench::ImageSize{10, 10, 3}).has_value());
}

TEST_CASE("curves applies several curves as the single curves one after another", "[curves]") {
    Image original = starbench::test::varied_image(53, 31, 3, 42);
    starbench::test::add_special_values(original, 42);
    // All targets, and each pair of neighbours in the order of application.
    std::vector<std::vector<std::size_t>> groups(1);
    for (std::size_t i = 0; i < applied_order.size(); ++i) {
        groups.front().push_back(i);
        if (i + 1 < applied_order.size()) {
            groups.push_back({i, i + 1});
        }
    }
    for (const char* shape : all_shapes) {
        for (const auto& group : groups) {
            CAPTURE(shape, group.size(), group.front());
            ParameterSet together = curves().default_parameters();
            together.set("interpolation", std::string(shape));
            Image expected = original;
            for (const std::size_t i : group) {
                together.set(list_of(applied_order[i]), changing_curve(i));
                curves().apply(expected, alone(applied_order[i], changing_curve(i), shape));
            }
            Image result = original;
            curves().apply(result, together);
            CHECK(starbench::test::identical(result, expected));
        }
    }
}

TEST_CASE("curves applies its targets in a fixed order", "[curves]") {
    // The red channel before RGB, luminance before lightness, lightness before saturation: the
    // other order gives other samples, so that the order is the documented one.
    const Image original = starbench::test::varied_image(29, 17, 3, 43);
    const PointList a{{0.0, 0.0}, {0.4, 0.7}, {1.0, 1.0}};
    const PointList b{{0.0, 0.1}, {0.5, 0.3}, {1.0, 0.9}};
    for (const auto& [first, second] :
         {std::pair{"red", "each_channel"}, std::pair{"luminance", "lightness"},
          std::pair{"lightness", "saturation"}}) {
        CAPTURE(first, second);
        ParameterSet together = alone(second, b);
        together.set(list_of(first), a);
        Image in_order = original;
        curves().apply(in_order, alone(first, a));
        curves().apply(in_order, alone(second, b));
        Image reversed = original;
        curves().apply(reversed, alone(second, b));
        curves().apply(reversed, alone(first, a));
        Image result = original;
        curves().apply(result, together);
        CHECK(starbench::test::identical(result, in_order));
        CHECK_FALSE(starbench::test::identical(result, reversed));
    }
}

TEST_CASE("curves applies several curves to images of other channel counts", "[curves]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
        CAPTURE(channels);
        Image original = starbench::test::varied_image(31, 19, channels, 44);
        starbench::test::add_special_values(original, 44);
        constexpr std::uint32_t signalling_nan = 0x7F800001U;
        original.samples()[0] = std::bit_cast<float>(signalling_nan);
        ParameterSet together = curves().default_parameters();
        Image expected = original;
        std::size_t index = 0;
        for (const char* mode : {"green", "each_channel", "luminance", "lightness"}) {
            together.set(list_of(mode), changing_curve(++index));
            curves().apply(expected, alone(mode, changing_curve(index)));
            CHECK(std::bit_cast<std::uint32_t>(expected.samples()[0]) == signalling_nan);
        }
        Image result = original;
        curves().apply(result, together);
        CHECK(starbench::test::identical(result, expected));
        // A colour curve, even beside the others, needs three channels.
        together.set("points_hue", changing_curve(3));
        CHECK(curves().check_for(together, starbench::ImageSize{10, 10, channels}).has_value());
    }
}

TEST_CASE("curves with several curves does not depend on the threads and fits a layer",
          "[curves]") {
    Image original = starbench::test::varied_image(311, 207, 3, 45);
    starbench::test::add_special_values(original, 45);
    ParameterSet set = curves().default_parameters();
    for (std::size_t i = 0; i < applied_order.size(); i += 2) {
        set.set(list_of(applied_order[i]), changing_curve(i));
    }
    Image single = original;
    ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    curves().apply(single, set, one_thread);
    for (const unsigned threads : {3U, 0U}) {
        CAPTURE(threads);
        Image multi = original;
        ExecutionContext context;
        context.thread_limit = threads;
        curves().apply(multi, set, context);
        CHECK(starbench::test::identical(single, multi));
    }
    // A layer shows what a step gives (on finite samples, as the layers of single curves).
    const Image plain = starbench::test::varied_image(61, 43, 3, 45);
    starbench::Document document(plain);
    document.add_adjustment_layer(curves(), set, "Curves", 1);
    const auto rendered = document.render();
    REQUIRE(rendered != nullptr);
    Image applied = plain;
    curves().apply(applied, set);
    // The samples; the metadata of a rendered layer is the document's.
    REQUIRE(rendered->sample_count() == applied.sample_count());
    for (std::size_t i = 0; i < applied.sample_count(); ++i) {
        const float a = rendered->samples()[i];
        const float b = applied.samples()[i];
        CHECK((std::isnan(a) ? std::isnan(b) : a == b));
    }
}

TEST_CASE("curves keeps Monotone for history steps stored without the shape", "[curves]") {
    const PointList points{{0.0, 0.0}, {0.2, 0.6}, {0.5, 0.55}, {1.0, 1.0}};
    // A step of an earlier version: points and acts_on only.
    starbench::ProcessStep old_step;
    old_step.process = "curves";
    old_step.parameters = {{"points", starbench::ParameterValue(points)},
                           {"acts_on", starbench::ParameterValue(std::string("luminance"))}};
    const ParameterSet read = old_step.parameter_set(curves());
    CHECK(read.choice("interpolation") == "monotone");
    CHECK(read == curve(points, "luminance"));
    // A step with the shape keeps it.
    starbench::ProcessStep with_shape = old_step;
    with_shape.parameters.push_back(
        {"interpolation", starbench::ParameterValue(std::string("spline"))});
    CHECK(with_shape.parameter_set(curves()).choice("interpolation") == "spline");
    // A step written now has every value and reads back as it was written.
    const ParameterSet now = alone("hue", points);
    const auto written = starbench::ProcessStep::from_parameters(now, "Curves");
    CHECK(written.parameter_set(curves()) == now);
    CHECK(written.parameter_set(curves()).choice("interpolation") == "akima");
    // The straight line gives the same bits with every shape.
    Image original = starbench::test::varied_image(19, 13, 3, 46);
    starbench::test::add_special_values(original, 46);
    for (const char* shape : all_shapes) {
        CAPTURE(shape);
        ParameterSet straight = curves().default_parameters();
        straight.set("interpolation", std::string(shape));
        Image image = original;
        curves().apply(image, straight);
        CHECK(starbench::test::identical(image, original));
    }
}

// --- The range of tones ----------------------------------------------------------------------

namespace {

/// The parameters of a range on a set of curves.
void limit(ParameterSet& set, double lower, double upper, double softness, bool invert = false,
           const char* source = "luminance") {
    set.set("range_lower", lower);
    set.set("range_upper", upper);
    set.set("range_softness", softness);
    set.set("range_invert", invert);
    set.set("range_source", std::string(source));
}

/// The mixing rule at the top of starbench/document.h, written out here: below + (above -
/// below) w, exact at the ends, NaN and infinities decided without arithmetic.
float reference_mix(float below, float above, double weight) {
    if (weight == 0.0) {
        return below;
    }
    if (weight == 1.0) {
        return above;
    }
    if (std::isnan(above)) {
        return above;
    }
    if (std::isnan(below)) {
        return below;
    }
    if (std::isinf(above) && std::isinf(below)) {
        return above == below ? above : std::numeric_limits<float>::quiet_NaN();
    }
    if (std::isinf(above)) {
        return above;
    }
    if (std::isinf(below)) {
        return below;
    }
    return static_cast<float>(static_cast<double>(below) +
                              (static_cast<double>(above) - static_cast<double>(below)) * weight);
}

/// The names of the range's parameters, as the curves declare them.
const starbench::PointRange& range_names() {
    const auto* points = curves().declaration().find_parameter("points");
    REQUIRE(points != nullptr);
    const auto& kind = std::get<starbench::PointListParameter>(points->kind);
    REQUIRE(kind.range.has_value());
    return *kind.range;
}

/// The weights Range Selection gives the pixels of the image for the range of the curves.
Image range_selection_weights_of(const Image& image, const ParameterSet& set) {
    const Process* selection = starbench::find_process("brightness_selection");
    REQUIRE(selection != nullptr);
    Image weights = image;
    selection->apply(weights, starbench::range_selection_of(range_names(), set));
    REQUIRE(weights.channels() == 1);
    return weights;
}

/// The expected result of curves with a range: the result without the range, mixed with the
/// input by Range Selection's weights.
Image expected_with_range(const Image& image, const ParameterSet& set) {
    ParameterSet whole = set;
    whole.set("range_lower", 0.0);
    whole.set("range_upper", 1.0);
    whole.set("range_invert", false);
    Image curved = image;
    curves().apply(curved, whole);
    const Image weights = range_selection_weights_of(image, set);
    Image expected = image;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            expected.plane(c)[i] = reference_mix(image.plane(c)[i], curved.plane(c)[i],
                                                 static_cast<double>(weights.plane(0)[i]));
        }
    }
    return expected;
}

/// Samples whose bits differ, NaN matching any NaN.
std::size_t differing_samples(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        const float x = a.samples()[i];
        const float y = b.samples()[i];
        if (std::isnan(x) ? !std::isnan(y)
                          : std::bit_cast<std::uint32_t>(x) != std::bit_cast<std::uint32_t>(y)) {
            ++count;
        }
    }
    return count;
}

constexpr std::array<const char*, 8> range_sources{
    "luminance", "lightness", "red", "green", "blue", "maximum", "minimum", "saturation"};

} // namespace

TEST_CASE("curves declares a range of tones that every curve names", "[curves][range]") {
    const starbench::ProcessDeclaration& declaration = curves().declaration();
    for (const char* identifier :
         {"range_lower", "range_upper", "range_softness", "range_source", "range_invert"}) {
        CAPTURE(identifier);
        const auto* parameter = declaration.find_parameter(identifier);
        REQUIRE(parameter != nullptr);
        CHECK(parameter->group == "Range");
        CHECK_FALSE(parameter->advanced);
    }
    const ParameterSet defaults = curves().default_parameters();
    CHECK(defaults.real("range_lower") == 0.0);
    CHECK(defaults.real("range_upper") == 1.0);
    CHECK(defaults.real("range_softness") == 0.1);
    CHECK_FALSE(defaults.boolean("range_invert"));
    CHECK(defaults.choice("range_source") == "luminance");
    CHECK(starbench::tone_range_of(range_names(), defaults) == starbench::ToneRange{});
    CHECK_FALSE(starbench::tone_range_of(range_names(), defaults).limits());
    // Every list of a target names the range; its choices are Range Selection's.
    std::size_t lists = 0;
    for (const auto& parameter : declaration.parameters) {
        if (const auto* list = std::get_if<starbench::PointListParameter>(&parameter.kind)) {
            REQUIRE(list->range.has_value());
            CHECK(list->range->lower == "range_lower");
            CHECK(list->range->upper == "range_upper");
            CHECK(list->range->softness == "range_softness");
            CHECK(list->range->invert == "range_invert");
            CHECK(list->range->source == "range_source");
            ++lists;
        }
    }
    CHECK(lists == applied_order.size());
    const auto* selection = starbench::find_process("brightness_selection");
    REQUIRE(selection != nullptr);
    const auto& theirs = std::get<starbench::ChoiceParameter>(
        selection->declaration().find_parameter("source")->kind);
    const auto& ours =
        std::get<starbench::ChoiceParameter>(declaration.find_parameter("range_source")->kind);
    REQUIRE(ours.options.size() == theirs.options.size());
    for (std::size_t i = 0; i < ours.options.size(); ++i) {
        CHECK(ours.options[i].identifier == theirs.options[i].identifier);
        CHECK(ours.options[i].label == theirs.options[i].label);
        CHECK(ours.options[i].identifier == range_sources[i]);
    }
}

TEST_CASE("curves over the whole range gives the bits it gives without a range",
          "[curves][range]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        Image input = starbench::test::varied_image(37, 23, channels, 61);
        starbench::test::add_special_values(input, 61);
        for (const char* mode : {"each_channel", "luminance", "hue"}) {
            if (channels == 1 && mode[0] == 'h') {
                continue;
            }
            const ParameterSet plain = curve({{0.0, 0.1}, {0.4, 0.7}, {1.0, 0.95}}, mode);
            Image expected = input;
            curves().apply(expected, plain);
            for (const char* source : range_sources) {
                CAPTURE(channels, mode, source);
                // The softness and the source change nothing while the range takes in all.
                ParameterSet set = plain;
                limit(set, 0.0, 1.0, 0.37, false, source);
                Image image = input;
                curves().apply(image, set);
                CHECK(starbench::test::identical(image, expected));
            }
        }
    }
}

TEST_CASE("curves limited to a range mixes its result by Range Selection's weights",
          "[curves][range]") {
    struct Case {
        double lower;
        double upper;
        double softness;
        bool invert;
    };
    const std::array<Case, 6> cases{{{0.2, 0.6, 0.1, false},
                                     {0.3, 0.3, 0.0, false},
                                     {0.0, 0.25, 0.5, false},
                                     {0.7, 1.0, 0.05, false},
                                     {0.2, 0.6, 0.1, true},
                                     {0.0, 1.0, 0.1, true}}};
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        Image input = starbench::test::varied_image(41, 29, channels, 63);
        starbench::test::add_special_values(input, 63);
        for (const Case& range : cases) {
            for (const char* source : range_sources) {
                for (const char* mode : {"each_channel", "luminance", "saturation"}) {
                    if (channels == 1 && mode[0] == 's') {
                        continue;
                    }
                    CAPTURE(channels, range.lower, range.upper, range.softness, range.invert,
                            source, mode);
                    ParameterSet set = curve({{0.0, 0.1}, {0.4, 0.7}, {1.0, 0.95}}, mode);
                    // A second curve: the range limits the whole step.
                    set.set("points_red", PointList{{0.0, 0.0}, {0.5, 0.4}, {1.0, 1.0}});
                    limit(set, range.lower, range.upper, range.softness, range.invert, source);
                    Image image = input;
                    curves().apply(image, set);
                    CHECK(differing_samples(image, expected_with_range(input, set)) == 0);
                }
            }
        }
    }
}

TEST_CASE("curves leaves pixels outside a hard range and pixels without a value as they are",
          "[curves][range]") {
    ParameterSet set = curve({{0.0, 0.5}, {1.0, 0.5}});
    limit(set, 0.4, 0.6, 0.0);
    // The limits hold for the values as floats: 0.4F lies above 0.4, 0.6F above 0.6.
    const std::vector<float> values{0.1F,  0.39F, 0.4F, 0.5F,
                                    0.59F, 0.6F,  0.9F, std::numeric_limits<float>::quiet_NaN()};
    const std::vector<float> result = through(values, set);
    CHECK(result[0] == 0.1F);
    CHECK(result[1] == 0.39F);
    CHECK(result[2] == 0.5F);
    CHECK(result[3] == 0.5F);
    CHECK(result[4] == 0.5F);
    CHECK(result[5] == 0.6F);
    CHECK(result[6] == 0.9F);
    CHECK(std::isnan(result[7]));
    // Inverted, the pixels outside change and those inside stay.
    set.set("range_invert", true);
    const std::vector<float> inverted = through(values, set);
    CHECK(inverted[0] == 0.5F);
    CHECK(inverted[2] == 0.4F);
    CHECK(inverted[4] == 0.59F);
    CHECK(inverted[5] == 0.5F);
    CHECK(inverted[6] == 0.5F);
}

TEST_CASE("curves refuses a range whose lower limit is above its upper limit", "[curves][range]") {
    ParameterSet set = curve({{0.0, 0.1}, {1.0, 0.9}});
    limit(set, 0.6, 0.4, 0.1);
    const auto message = curves().check(set);
    REQUIRE(message.has_value());
    CHECK_THAT(*message, Catch::Matchers::ContainsSubstring("Lower limit of the range (0.6)"));
    Image image = starbench::test::varied_image(9, 7, 3, 64);
    const Image before = image;
    CHECK_THROWS_AS(curves().apply(image, set), starbench::ParameterError);
    CHECK(starbench::test::identical(image, before));
    limit(set, 0.4, 0.4, 0.0);
    CHECK_FALSE(curves().check(set).has_value());
}

TEST_CASE("the weights of a range are Range Selection's for the same numbers", "[curves][range]") {
    std::vector<double> values;
    for (int i = -20; i <= 120; ++i) {
        values.push_back(static_cast<double>(i) / 100.0);
    }
    values.push_back(std::numeric_limits<double>::quiet_NaN());
    values.push_back(std::numeric_limits<double>::infinity());
    const auto* selection = starbench::find_process("brightness_selection");
    REQUIRE(selection != nullptr);
    for (const bool invert : {false, true}) {
        for (const auto& [lower, upper, softness] :
             {std::array{0.2, 0.6, 0.15}, std::array{0.5, 0.5, 0.0}, std::array{0.0, 0.1, 0.5}}) {
            const starbench::ToneRange range{
                .lower = lower, .upper = upper, .softness = softness, .invert = invert};
            ParameterSet parameters = selection->default_parameters();
            parameters.set("lower", lower);
            parameters.set("upper", upper);
            parameters.set("softness", softness);
            parameters.set("invert", invert);
            parameters.set("screening", false);
            const auto theirs = starbench::range_selection_weights(parameters, values);
            const auto ours = starbench::tone_range_weights(range, values);
            REQUIRE(theirs.size() == ours.size());
            for (std::size_t i = 0; i < ours.size(); ++i) {
                CAPTURE(values[i], lower, upper, softness, invert);
                CHECK(std::bit_cast<std::uint64_t>(ours[i]) ==
                      std::bit_cast<std::uint64_t>(theirs[i]));
            }
        }
    }
}

TEST_CASE("curves with a range gives on chosen pixels what it gives on the whole image",
          "[curves][range]") {
    Image input = starbench::test::varied_image(40, 30, 3, 65);
    starbench::test::add_special_values(input, 65);
    for (const char* source : range_sources) {
        CAPTURE(source);
        ParameterSet set = curve({{0.0, 0.1}, {0.4, 0.7}, {1.0, 0.95}}, "luminance");
        limit(set, 0.25, 0.55, 0.2, false, source);
        REQUIRE(starbench::pointwise_with(set));
        Image whole = input;
        curves().apply(whole, set);
        // Every third pixel of every other row, as a quick pass takes them.
        Image chosen(14, 15, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < 15; ++y) {
                for (std::size_t x = 0; x < 14; ++x) {
                    chosen.at(x, y, c) = input.at(3 * x, 2 * y, c);
                }
            }
        }
        Image expected = chosen;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t y = 0; y < 15; ++y) {
                for (std::size_t x = 0; x < 14; ++x) {
                    expected.at(x, y, c) = whole.at(3 * x, 2 * y, c);
                }
            }
        }
        curves().apply(chosen, set);
        CHECK(differing_samples(chosen, expected) == 0);
    }
}

TEST_CASE("curves with a range does not depend on the threads", "[curves][range]") {
    Image input = starbench::test::varied_image(311, 207, 3, 66);
    starbench::test::add_special_values(input, 66);
    ParameterSet set = curve({{0.0, 0.1}, {0.4, 0.7}, {1.0, 0.95}}, "luminance");
    set.set("points_blue", PointList{{0.0, 0.0}, {0.5, 0.6}, {1.0, 1.0}});
    limit(set, 0.3, 0.5, 0.2, false, "lightness");
    Image single = input;
    ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    curves().apply(single, set, one_thread);
    for (const unsigned threads : {3U, 0U}) {
        CAPTURE(threads);
        Image multi = input;
        ExecutionContext context;
        context.thread_limit = threads;
        curves().apply(multi, set, context);
        CHECK(starbench::test::identical(single, multi));
    }
}

TEST_CASE("a range multiplies with the selection and with the mask of a layer", "[curves][range]") {
    const Image input = starbench::test::varied_image(31, 19, 3, 67);
    ParameterSet set = curve({{0.0, 0.1}, {0.4, 0.7}, {1.0, 0.95}}, "luminance");
    limit(set, 0.2, 0.5, 0.2);
    Image with_range = input;
    curves().apply(with_range, set);
    Image weights(31, 19, 1);
    for (std::size_t i = 0; i < weights.plane_size(); ++i) {
        weights.plane(0)[i] = static_cast<float>(i % 11) / 10.0F;
    }
    // Mixed once more by the weights, as a selection or a mask mixes any result.
    Image expected = input;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < input.plane_size(); ++i) {
            expected.plane(c)[i] = reference_mix(input.plane(c)[i], with_range.plane(c)[i],
                                                 static_cast<double>(weights.plane(0)[i]));
        }
    }
    {
        // Applied as a step within a selection; undone and done again, the same bits.
        starbench::Document document(input);
        document.set_selection(weights);
        document.apply(curves(), set);
        const auto rendered = document.render();
        REQUIRE(rendered != nullptr);
        CHECK(differing_samples(*rendered, expected) == 0);
        document.undo();
        document.redo();
        const auto again = document.render();
        REQUIRE(again != nullptr);
        CHECK(differing_samples(*again, expected) == 0);
    }
    {
        // As an adjustment layer with a mask.
        starbench::Document document(input);
        const auto layer = document.add_adjustment_layer(curves(), set, "Curves", 1);
        document.set_layer_mask(layer, weights);
        const auto rendered = document.render();
        REQUIRE(rendered != nullptr);
        CHECK(differing_samples(*rendered, expected) == 0);
    }
    {
        // As an adjustment layer without a mask: what the step gives.
        starbench::Document document(input);
        document.add_adjustment_layer(curves(), set, "Curves", 1);
        const auto rendered = document.render();
        REQUIRE(rendered != nullptr);
        CHECK(differing_samples(*rendered, with_range) == 0);
    }
}

TEST_CASE("curves reads settings stored without a range as before", "[curves][range]") {
    const PointList points{{0.0, 0.0}, {0.3, 0.5}, {1.0, 1.0}};
    starbench::ProcessStep old_step;
    old_step.process = "curves";
    old_step.parameters = {{"points", starbench::ParameterValue(points)},
                           {"acts_on", starbench::ParameterValue(std::string("each_channel"))}};
    const ParameterSet read = old_step.parameter_set(curves());
    CHECK(read.real("range_lower") == 0.0);
    CHECK(read.real("range_upper") == 1.0);
    CHECK_FALSE(read.boolean("range_invert"));
    CHECK(read.choice("range_source") == "luminance");
    CHECK(curves().stored_parameters().real("range_upper") == 1.0);
    // A step with a range keeps it, through its text as well.
    ParameterSet limited = curve(points);
    limit(limited, 0.1, 0.45, 0.05, true, "maximum");
    const auto written = starbench::ProcessStep::from_parameters(limited, "Curves");
    CHECK(written.parameter_set(curves()) == limited);
    ParameterSet from_text = curves().default_parameters();
    for (const char* identifier :
         {"range_lower", "range_upper", "range_softness", "range_invert", "range_source"}) {
        from_text.set_from_text(identifier, limited.to_text(identifier));
    }
    CHECK(from_text.real("range_upper") == 0.45);
    CHECK(from_text.real("range_softness") == 0.05);
    CHECK(from_text.choice("range_source") == "maximum");
    CHECK(from_text.boolean("range_invert"));
}

TEST_CASE("curves and Show Range replay mask edits on the current range", "[curves][range]") {
    using starbench::MaskAction;
    using starbench::MaskStroke;
    Image image(13, 9, 1);
    std::ranges::fill(image.samples(), 0.25F);
    auto set = curves().default_parameters();
    set.set("points", PointList{{0.0, 1.0}, {1.0, 1.0}});
    set.set("range_softness", 0.0);
    const std::vector<MaskStroke> edits{
        {MaskAction::add, {{{2.5, 2.5}, {9.5, 2.5}}, {3, 1, 1, 1}}},
        {MaskAction::remove, {{{5.5, 2.5}}, {2, 1, 1, 1}}},
        {MaskAction::restore, {{{8.5, 2.5}}, {2, 1, 1, 1}}},
        {MaskAction::remove, {{{4.5, 7.5}}, {2, 1, 0.5, 1}}}};
    const auto text = starbench::mask_strokes_text(edits);
    REQUIRE(starbench::read_mask_strokes(text) == edits);
    set.set(starbench::mask_strokes_key, text);
    CHECK_FALSE(starbench::pointwise_with(set));
    for (const double lower : {0.5, 0.0}) {
        set.set("range_lower", lower);
        const auto weights = range_selection_weights_of(image, set);
        Image result = image;
        curves().apply(result, set);
        CHECK(result.at(2, 2) == 1.0F);
        CHECK(result.at(5, 2) == 0.25F);
        CHECK(result.at(8, 2) == (lower == 0.5 ? 0.25F : 1.0F));
        CHECK(result.at(4, 7) == (lower == 0.5 ? 0.25F : 0.625F));
        for (std::size_t i = 0; i < image.plane_size(); ++i) {
            CHECK(result.samples()[i] == 0.25F + 0.75F * weights.samples()[i]);
        }
    }
    set.set(starbench::mask_strokes_key, std::string("+ 3 1 1 1 2 4 5"));
    CHECK(curves().check(set).has_value());
}
