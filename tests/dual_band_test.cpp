// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of the dual-band separation (starbench/dual_band.h, the process dual_band_separation)
// with synthetic truth: maps of H-alpha and O III with regions of one line only, mixed through
// the matrix of a made-up camera and filter, with a sky level per channel, stars of black-body
// spectra through the same curves and noise of a different level per channel. The separation
// must give each line back to the noise its solution predicts, leave no trace of a region of
// one line in the other result beyond that noise, and keep the mean of the background where it
// says. Also: the matrix against a hand computation, the given coefficients, the lines of each
// band, the refusals and warnings, the weights measured on a debayered mosaic, threads,
// cancellation, special values and the header of the results.
//
// Noise comes from the tests' own generator: splitmix64 (S. Vigna, a fixed public-domain
// sequence) turned into Gaussian deviates by the Box-Muller transform.

#include "test_support.h"

#include <starbench/dual_band.h>
#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_curves.h>
#include <starbench/synthetic_photometry.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::Curve;
using starbench::CurveInfo;
using starbench::CurveKind;
using starbench::CurvePoint;
using starbench::DualBandCurves;
using starbench::DualBandMatrix;
using starbench::DualBandSolution;
using starbench::Image;
using starbench::ParameterSet;

namespace {

/// Deterministic deviates.
class Deviates {
  public:
    explicit Deviates(std::uint64_t seed) : state_(seed) {}

    /// Uniform in (0, 1).
    double uniform() {
        state_ += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state_;
        z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
        z ^= z >> 31U;
        return (static_cast<double>(z >> 11U) + 0.5) / 9007199254740992.0;
    }

    /// Standard Gaussian.
    double gaussian() {
        const double u = uniform();
        const double v = uniform();
        return std::sqrt(-2.0 * std::log(u)) * std::cos(2.0 * std::numbers::pi * v);
    }

  private:
    std::uint64_t state_;
};

/// A made-up channel curve: a Gaussian of the height at the centre and width (standard
/// deviation), plus a floor, every 2 nm from 380 to 720 nm.
struct Shape {
    double height = 0.0;
    double centre = 0.0;
    double width = 0.0;
    double floor = 0.0;

    /// The value at a wavelength.
    [[nodiscard]] double at(double wavelength) const {
        const double x = (wavelength - centre) / width;
        return height * std::exp(-0.5 * x * x) + floor;
    }

    /// The value of the curve made from it at a wavelength, by straight-line interpolation
    /// between its points, computed here without the engine.
    [[nodiscard]] double by_hand(double wavelength) const {
        const double below = 2.0 * std::floor(wavelength / 2.0);
        const double t = (wavelength - below) / 2.0;
        return (1.0 - t) * at(below) + t * at(below + 2.0);
    }
};

/// The channels of the camera of the tests: overlapping, with floors, so that every channel sees
/// both lines, about as much as the channels of real colour sensors do.
constexpr std::array<Shape, 3> shapes{
    {{0.85, 615.0, 40.0, 0.05}, {0.9, 530.0, 40.0, 0.06}, {0.8, 460.0, 35.0, 0.03}}};

Curve channel_curve(const std::string& identifier, const Shape& shape) {
    std::vector<CurvePoint> points;
    for (int w = 380; w <= 720; w += 2) {
        points.push_back({static_cast<double>(w), shape.at(static_cast<double>(w))});
    }
    return Curve(CurveInfo{.identifier = identifier,
                           .name = identifier,
                           .kind = CurveKind::filter,
                           .source = "Made up for the tests."},
                 std::move(points));
}

/// The camera of the tests behind a dual-band filter of 7 nm at H-alpha and the given width at
/// O III.
DualBandCurves made_up_camera(double oiii_width = 12.0) {
    DualBandCurves curves;
    curves.sensor = starbench::flat_quantum_efficiency();
    curves.channels = {channel_curve("test_red", shapes[0]), channel_curve("test_green", shapes[1]),
                       channel_curve("test_blue", shapes[2])};
    curves.filter = starbench::dual_band_filter(656.28, 7.0, 500.68, oiii_width);
    return curves;
}

/// The matrix of the camera of the tests, by hand: r_c(l) = l x channel(l), since the filter is
/// 1 in its bands and the sensor 1; [O III] 495.9 nm at 1 / 2.98 of 500.7 nm and H-beta at
/// 1 / decrement of H-alpha where the filter passes them; scaled to a largest entry of 1.
std::array<std::array<double, 2>, 3> matrix_by_hand(bool weak_oiii, bool h_beta,
                                                    double decrement = 2.86) {
    std::array<std::array<double, 2>, 3> raw{};
    double largest = 0.0;
    for (std::size_t c = 0; c < 3; ++c) {
        const Shape& s = shapes[c];
        raw[c][0] = 656.28 * s.by_hand(656.28);
        if (h_beta) {
            raw[c][0] += 486.13 * s.by_hand(486.13) / decrement;
        }
        raw[c][1] = 500.68 * s.by_hand(500.68);
        if (weak_oiii) {
            raw[c][1] += 495.89 * s.by_hand(495.89) / 2.98;
        }
        largest = std::max({largest, raw[c][0], raw[c][1]});
    }
    for (auto& row : raw) {
        row[0] /= largest;
        row[1] /= largest;
    }
    return raw;
}

/// The integral of l x channel(l) over a band, by Simpson's rule between the points of the curve
/// and the ends of the band: exact, as the curve is straight between its points.
double band_by_hand(const Shape& shape, double low, double high) {
    double sum = 0.0;
    for (double from = low; from < high;) {
        const double to = std::min(high, 2.0 * std::floor(from / 2.0) + 2.0);
        const double middle = 0.5 * (from + to);
        sum += (to - from) / 6.0 *
               (from * shape.by_hand(from) + 4.0 * middle * shape.by_hand(middle) +
                to * shape.by_hand(to));
        from = to;
    }
    return sum;
}

/// How much noisier a flat continuum solved for as a third unknown is than it would be alone, for
/// the camera of the tests with its 12 nm O III band: 1 / sqrt(1 - R^2), with R^2 the share of the
/// continuum's column that a weighted mixture of the two lines' columns explains.
double continuum_cost_by_hand(const std::array<double, 3>& weights) {
    const auto lines = matrix_by_hand(true, false);
    std::array<double, 3> h{};
    std::array<double, 3> o{};
    std::array<double, 3> k{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double root = std::sqrt(weights[c]);
        h[c] = root * lines[c][0];
        o[c] = root * lines[c][1];
        k[c] = root * (band_by_hand(shapes[c], 500.68 - 6.0, 500.68 + 6.0) +
                       band_by_hand(shapes[c], 656.28 - 3.5, 656.28 + 3.5));
    }
    // Three channels: what is left of the continuum's column is its part along the normal of the
    // plane of the other two.
    const std::array<double, 3> normal{h[1] * o[2] - h[2] * o[1], h[2] * o[0] - h[0] * o[2],
                                       h[0] * o[1] - h[1] * o[0]};
    const double along = normal[0] * k[0] + normal[1] * k[1] + normal[2] * k[2];
    return std::hypot(normal[0], normal[1], normal[2]) * std::hypot(k[0], k[1], k[2]) /
           std::abs(along);
}

/// A bump of height 1 at the centre falling to 0 at radius, cos^2.
double bump(double distance, double radius) {
    if (distance >= radius) {
        return 0.0;
    }
    const double c = std::cos(0.5 * std::numbers::pi * distance / radius);
    return c * c;
}

constexpr std::size_t size = 256;
constexpr std::array<double, 3> sky{0.010, 0.012, 0.008};
constexpr std::array<double, 3> sigma{0.0010, 0.0007, 0.0010};

struct Star {
    double x = 0.0;
    double y = 0.0;
    double amplitude = 0.0;
    std::array<double, 3> response{};
};

/// The synthetic field and its truth.
struct Field {
    Image image;
    std::vector<double> h_alpha;
    std::vector<double> oiii;
    std::vector<Star> stars;
    /// Pixels far from every star.
    std::vector<bool> starless;
};

double h_alpha_at(double x, double y) {
    return 0.02 * bump(std::hypot(x - 64.0, y - 80.0), 40.0) +
           0.01 * bump(std::hypot(x - 128.0, y - 190.0), 30.0);
}

double oiii_at(double x, double y) {
    return 0.015 * bump(std::abs(std::hypot(x - 192.0, y - 80.0) - 30.0), 10.0) +
           0.01 * bump(std::hypot(x - 128.0, y - 190.0), 30.0);
}

/// The field: H-alpha in a disc, O III in a ring, both in a second disc, a sky level per
/// channel, 40 stars of black bodies from 3000 to 12000 K seen through the same curves (Gaussian
/// profiles of the given widths per channel; a refractor focused for one colour blurs the others
/// a little), and Gaussian noise of a level per channel.
Field make_field(const DualBandCurves& curves, const DualBandMatrix& matrix,
                 const std::array<double, 3>& star_width = {1.5, 1.5, 1.5},
                 std::uint64_t seed = 7) {
    Field field;
    field.image = Image(size, size, 3);
    field.h_alpha.resize(size * size);
    field.oiii.resize(size * size);
    field.starless.assign(size * size, true);
    Deviates deviates(seed);
    for (int s = 0; s < 40; ++s) {
        Star star;
        star.x = 8.0 + deviates.uniform() * (size - 16.0);
        star.y = 8.0 + deviates.uniform() * (size - 16.0);
        const double temperature = 3000.0 + deviates.uniform() * 9000.0;
        const Curve spectrum = starbench::black_body(temperature);
        std::array<double, 3> signal{};
        for (std::size_t c = 0; c < 3; ++c) {
            const starbench::ChannelResponse channel{
                .name = "c", .filters = {curves.channels[c], curves.filter}};
            signal[c] = starbench::synthetic_signal(spectrum, channel, curves.sensor);
        }
        const double brightest = std::max({signal[0], signal[1], signal[2]});
        for (std::size_t c = 0; c < 3; ++c) {
            star.response[c] = signal[c] / brightest;
        }
        star.amplitude = 0.005 + deviates.uniform() * 0.1;
        field.stars.push_back(star);
    }
    for (std::size_t y = 0; y < size; ++y) {
        for (std::size_t x = 0; x < size; ++x) {
            const std::size_t i = y * size + x;
            const double h = h_alpha_at(static_cast<double>(x), static_cast<double>(y));
            const double o = oiii_at(static_cast<double>(x), static_cast<double>(y));
            field.h_alpha[i] = h;
            field.oiii[i] = o;
            std::array<double, 3> value{};
            for (std::size_t c = 0; c < 3; ++c) {
                value[c] = sky[c] + matrix.response[c][0] * h + matrix.response[c][1] * o;
            }
            for (const Star& star : field.stars) {
                const double dx = static_cast<double>(x) - star.x;
                const double dy = static_cast<double>(y) - star.y;
                const double r2 = dx * dx + dy * dy;
                if (r2 < 144.0) {
                    field.starless[i] = false;
                }
                for (std::size_t c = 0; c < 3; ++c) {
                    // The same light in every channel's profile, whatever its width.
                    const double w2 = star_width[c] * star_width[c];
                    value[c] += star.amplitude * star.response[c] * (1.5 * 1.5 / w2) *
                                std::exp(-0.5 * r2 / w2);
                }
            }
            for (std::size_t c = 0; c < 3; ++c) {
                field.image.plane(c)[i] =
                    static_cast<float>(value[c] + sigma[c] * deviates.gaussian());
            }
        }
    }
    return field;
}

struct Moments {
    double mean = 0.0;
    double deviation = 0.0;
    std::size_t count = 0;
};

template <typename Select, typename Value> Moments moments(Select select, Value value) {
    double sum = 0.0;
    double squares = 0.0;
    std::size_t count = 0;
    for (std::size_t i = 0; i < size * size; ++i) {
        if (select(i)) {
            const double v = value(i);
            sum += v;
            squares += v * v;
            ++count;
        }
    }
    Moments m;
    m.count = count;
    if (count > 1) {
        m.mean = sum / static_cast<double>(count);
        m.deviation =
            std::sqrt(std::max(0.0, squares / static_cast<double>(count) - m.mean * m.mean));
    }
    return m;
}

const starbench::Process& process() {
    const starbench::Process* found = starbench::find_process(starbench::dual_band_identifier);
    REQUIRE(found != nullptr);
    return *found;
}

ParameterSet coefficients(const DualBandMatrix& matrix) {
    ParameterSet parameters = process().default_parameters();
    parameters.set("matrix", std::string("coefficients"));
    constexpr std::array<const char*, 3> rows{"red", "green", "blue"};
    for (std::size_t c = 0; c < 3; ++c) {
        parameters.set(std::string(rows[c]) + "_ha", matrix.response[c][0]);
        parameters.set(std::string(rows[c]) + "_oiii", matrix.response[c][1]);
    }
    return parameters;
}

bool printing() {
    return starbench::test::environment("STARBENCH_PRINT_DUAL_BAND") == "1";
}

} // namespace

TEST_CASE("dual band: the matrix of the curves agrees with a hand computation", "[dual_band]") {
    // The 12 nm O III band (494.68 to 506.68 nm) passes 495.89 nm too; a 7 nm one does not.
    for (const double oiii_width : {12.0, 7.0}) {
        CAPTURE(oiii_width);
        const DualBandMatrix matrix = starbench::dual_band_matrix(made_up_camera(oiii_width));
        const auto expected = matrix_by_hand(oiii_width > 10.0, false);
        for (std::size_t c = 0; c < 3; ++c) {
            CAPTURE(c);
            CHECK(matrix.response[c][0] == Catch::Approx(expected[c][0]).epsilon(1e-12));
            CHECK(matrix.response[c][1] == Catch::Approx(expected[c][1]).epsilon(1e-12));
            // Every channel sees both lines.
            CHECK(matrix.response[c][0] > 0.01);
            CHECK(matrix.response[c][1] > 0.01);
        }
        CHECK(std::max({matrix.response[0][0], matrix.response[1][1], matrix.response[2][1]}) ==
              1.0);
        REQUIRE(matrix.continuum.has_value());
        CHECK(matrix.balmer_decrement == starbench::default_balmer_decrement);
    }

    // The lines the filter passes, and how each is counted.
    const DualBandMatrix matrix = starbench::dual_band_matrix(made_up_camera(12.0));
    std::vector<std::string> passed;
    for (const starbench::PassedLine& line : matrix.passed) {
        passed.emplace_back(line.line.name);
    }
    CHECK(passed == std::vector<std::string>{"[O III] 495.9 nm", "[O III] 500.7 nm",
                                             "[N II] 654.8 nm", "H-alpha 656.3 nm",
                                             "[N II] 658.3 nm"});
    for (const starbench::PassedLine& line : matrix.passed) {
        CAPTURE(line.line.name);
        CHECK(line.transmission == 1.0);
        const bool nitrogen = line.line.name.starts_with("[N II]");
        CHECK((line.line.treatment == starbench::LineTreatment::with_h_alpha) == nitrogen);
    }
    const DualBandMatrix narrow = starbench::dual_band_matrix(made_up_camera(7.0));
    CHECK(std::none_of(narrow.passed.begin(), narrow.passed.end(),
                       [](const starbench::PassedLine& line) {
                           return line.line.wavelength == starbench::oiii_weak_wavelength;
                       }));

    // The table of lines: the two bands' own, those counted with H-alpha and the rest.
    std::size_t h_alpha = 0;
    std::size_t oiii = 0;
    for (const starbench::NebularLine& line : starbench::dual_band_lines()) {
        h_alpha += line.treatment == starbench::LineTreatment::h_alpha ? 1 : 0;
        oiii += line.treatment == starbench::LineTreatment::oiii ? 1 : 0;
    }
    CHECK(h_alpha == 2); // H-alpha and H-beta
    CHECK(oiii == 2);    // 500.7 and 495.9 nm
}

TEST_CASE("dual band: H-beta in the O III band counts as H-alpha at the Balmer decrement",
          "[dual_band]") {
    DualBandCurves curves = made_up_camera();
    // An O III band from 482 to 503 nm passes H-beta and both [O III] lines.
    curves.filter = starbench::dual_band_filter(656.28, 7.0, 492.5, 21.0);
    for (const double decrement : {2.86, 5.0}) {
        CAPTURE(decrement);
        curves.balmer_decrement = decrement;
        const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
        const auto expected = matrix_by_hand(true, true, decrement);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(matrix.response[c][0] == Catch::Approx(expected[c][0]).epsilon(1e-12));
            CHECK(matrix.response[c][1] == Catch::Approx(expected[c][1]).epsilon(1e-12));
        }
        CHECK(std::any_of(matrix.passed.begin(), matrix.passed.end(),
                          [](const starbench::PassedLine& line) {
                              return line.line.treatment == starbench::LineTreatment::h_alpha &&
                                     line.line.wavelength == starbench::h_beta_wavelength;
                          }));
    }
}

TEST_CASE("dual band: given coefficients are scaled to a largest of 1 and checked", "[dual_band]") {
    const DualBandMatrix matrix = starbench::dual_band_matrix(
        std::array<std::array<double, 2>, 3>{{{0.8, 0.02}, {0.08, 0.85}, {0.02, 0.5}}});
    CHECK(matrix.response[1][1] == 1.0);
    CHECK(matrix.response[0][0] == Catch::Approx(0.8 / 0.85).epsilon(1e-15));
    CHECK_FALSE(matrix.continuum.has_value());
    CHECK(matrix.passed.empty());
    CHECK_THROWS_WITH(starbench::dual_band_matrix(std::array<std::array<double, 2>, 3>{
                          {{1.0, 0.0}, {0.5, 0.0}, {0.2, 0.0}}}),
                      ContainsSubstring("no channel sees O III"));
    CHECK_THROWS_AS(starbench::dual_band_matrix(std::array<std::array<double, 2>, 3>{
                        {{1.0, -0.1}, {0.5, 1.0}, {0.2, 1.0}}}),
                    starbench::ProcessError);
    // The parameters give the same matrix.
    const DualBandMatrix again = starbench::dual_band_matrix_of(coefficients(matrix));
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(again.response[c][0] == Catch::Approx(matrix.response[c][0]).epsilon(1e-15));
        CHECK(again.response[c][1] == Catch::Approx(matrix.response[c][1]).epsilon(1e-15));
    }
    // The filter's bands must not overlap; the process says so before it runs.
    CHECK_THROWS_AS(starbench::dual_band_filter(656.28, 7.0, 655.0, 7.0), starbench::CurveError);
    ParameterSet overlapping = process().default_parameters();
    overlapping.set("matrix", std::string("filter_bands"));
    overlapping.set("oiii_centre", 650.0);
    REQUIRE(process().check(overlapping).has_value());
    CHECK_THAT(*process().check(overlapping), ContainsSubstring("O III band must lie below"));
    ParameterSet blind = coefficients(matrix);
    for (const char* name : {"red_ha", "green_ha", "blue_ha"}) {
        blind.set(name, 0.0);
    }
    REQUIRE(process().check(blind).has_value());
    CHECK_THAT(*process().check(blind), ContainsSubstring("must see H-alpha"));
    // Curves under which no channel sees H-alpha: blue for red.
    ParameterSet no_red = process().default_parameters();
    no_red.set("matrix", std::string("filter_bands"));
    no_red.set("red_filter", std::string("ideal_blue"));
    REQUIRE(process().check(no_red).has_value());
    CHECK_THAT(*process().check(no_red), ContainsSubstring("no channel sees H-alpha"));
    // The defaults (each line in its own channels) and the ideal channels behind a filter of two
    // 7 nm bands work.
    CHECK_FALSE(process().check(process().default_parameters()).has_value());
    ParameterSet ideal = process().default_parameters();
    ideal.set("matrix", std::string("filter_bands"));
    CHECK_FALSE(process().check(ideal).has_value());
    const DualBandMatrix plain = starbench::dual_band_matrix_of(process().default_parameters());
    CHECK(plain.response == std::array<std::array<double, 2>, 3>{{{1, 0}, {0, 1}, {0, 1}}});
}

TEST_CASE("dual band: the lines come back to the predicted noise, without traces of each other",
          "[dual_band]") {
    const DualBandCurves curves = made_up_camera();
    const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
    const Field field = make_field(curves, matrix);
    const DualBandSolution solution = starbench::solve_dual_band(field.image, matrix);
    const std::array<Image, 2> lines = starbench::apply_dual_band(field.image, solution);

    // The measurement. The backgrounds: within 0.15 of the noise (the clipped median of a sky
    // with nebulae and stars over a fifth of it lies a little above the sky). The noise of a
    // pixel within 8 % (the faint wings of the nebulae widen it a little) and of the blocks within
    // 10 %; the weights in the ratio of the variances, within 25 % (a weight that is off by that
    // much costs the least-squares solution less than 3 % of its noise).
    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        CHECK(std::abs(solution.background[c] - sky[c]) < 0.15 * sigma[c]);
        CHECK(solution.pixel_noise[c] == Catch::Approx(sigma[c]).epsilon(0.08));
        CHECK(solution.noise[c] == Catch::Approx(sigma[c]).epsilon(0.1));
        CHECK(solution.weights[c] ==
              Catch::Approx(sigma[1] * sigma[1] / (sigma[c] * sigma[c])).epsilon(0.25));
        CHECK(std::abs(solution.correlation[c]) < 0.15);
    }
    CHECK(solution.noise_scale == 8);
    CHECK(solution.amplification[0] >= 1.0);
    CHECK(solution.amplification[0] < 1.2);
    CHECK(solution.amplification[1] < 1.2);
    // A flat continuum cannot be told from the lines: its noise would grow many times over. By
    // hand with the weights the solution measured, to the rounding of an inverse whose terms
    // cancel to about 1 / 57^2; with the true noise of the channels it is 57.3, and the weights
    // may be off by 25 % (above), which moves it by up to about a tenth.
    REQUIRE(solution.continuum_amplification.has_value());
    CHECK(*solution.continuum_amplification ==
          Catch::Approx(continuum_cost_by_hand(solution.weights)).epsilon(1e-8));
    CHECK(*solution.continuum_amplification == Catch::Approx(57.3).epsilon(0.1));
    CHECK(solution.pedestal ==
          Catch::Approx(5.0 * std::max(solution.result_noise[0], solution.result_noise[1])));

    // The noise each result has with the true noise of the channels, and the offset the error of
    // the measured backgrounds gives it.
    std::array<double, 2> true_noise{};
    std::array<double, 2> offset{};
    for (std::size_t k = 0; k < 2; ++k) {
        double variance = 0.0;
        for (std::size_t c = 0; c < 3; ++c) {
            variance += solution.solve[k][c] * solution.solve[k][c] * sigma[c] * sigma[c];
            offset[k] -= solution.solve[k][c] * (solution.background[c] - sky[c]);
        }
        true_noise[k] = std::sqrt(variance);
        // The stated noise is that of the measured pixel noise.
        CHECK(solution.result_noise[k] == Catch::Approx(true_noise[k]).epsilon(0.08));
    }

    const auto residual = [&](std::size_t k) {
        return [&, k](std::size_t i) {
            const double truth = k == 0 ? field.h_alpha[i] : field.oiii[i];
            return static_cast<double>(lines[k].plane(0)[i]) - solution.pedestal - truth;
        };
    };
    const auto h_only = [&](std::size_t i) {
        return field.starless[i] && field.h_alpha[i] > 0.0 && field.oiii[i] == 0.0;
    };
    const auto o_only = [&](std::size_t i) {
        return field.starless[i] && field.oiii[i] > 0.0 && field.h_alpha[i] == 0.0;
    };
    const auto both = [&](std::size_t i) {
        return field.starless[i] && field.oiii[i] > 0.0 && field.h_alpha[i] > 0.0;
    };
    const auto empty = [&](std::size_t i) {
        return field.starless[i] && field.oiii[i] == 0.0 && field.h_alpha[i] == 0.0;
    };
    const std::array<const char*, 4> region_names{"H-alpha only", "O III only", "both", "sky"};
    const std::array<std::function<bool(std::size_t)>, 4> regions{h_only, o_only, both, empty};
    for (std::size_t k = 0; k < 2; ++k) {
        const Moments sky_moments = moments(empty, residual(k));
        // The background: unbiased but for the offset of the measured backgrounds, within 4
        // standard errors.
        const double sky_error = true_noise[k] / std::sqrt(static_cast<double>(sky_moments.count));
        CHECK(std::abs(sky_moments.mean - offset[k]) < 4.0 * sky_error);
        CHECK(std::abs(offset[k]) < 0.15 * true_noise[k]);
        for (std::size_t r = 0; r < regions.size(); ++r) {
            CAPTURE(region_names[r], k);
            const Moments m = moments(regions[r], residual(k));
            REQUIRE(m.count > 500);
            // The scatter is the noise the channels' noise gives through the solution, within
            // 4 %.
            CHECK(m.deviation == Catch::Approx(true_noise[k]).epsilon(0.04));
            // No trace of the other line: the mean residual differs from that of the sky by
            // less than 4 standard errors of the difference.
            const double error =
                std::hypot(true_noise[k] / std::sqrt(static_cast<double>(m.count)), sky_error);
            CHECK(std::abs(m.mean - sky_moments.mean) < 4.0 * error + 1e-12);
            if (printing()) {
                std::cout << "separated " << (k == 0 ? "Ha" : "OIII") << " in " << region_names[r]
                          << ": trace " << m.mean - sky_moments.mean << " (bound " << 4.0 * error
                          << "), scatter " << m.deviation << " (predicted " << true_noise[k]
                          << ", stated " << solution.result_noise[k] << ")\n";
            }
        }
    }

    // The plain assignment on the same field, scaled to the same units: H-alpha = red, O III =
    // the mean of green and blue, each less its measured background.
    const auto& a = matrix.response;
    const auto plain = [&](std::size_t k) {
        return [&, k](std::size_t i) {
            const double r = field.image.plane(0)[i] - solution.background[0];
            const double g = field.image.plane(1)[i] - solution.background[1];
            const double b = field.image.plane(2)[i] - solution.background[2];
            if (k == 0) {
                return r / a[0][0] - field.h_alpha[i];
            }
            return (g + b) / (a[1][1] + a[2][1]) - field.oiii[i];
        };
    };
    const auto trace = [&](const auto& region, const auto& value) {
        return moments(region, value).mean - moments(empty, value).mean;
    };
    const double o_level = moments(o_only, [&](std::size_t i) { return field.oiii[i]; }).mean;
    const double h_level = moments(h_only, [&](std::size_t i) { return field.h_alpha[i]; }).mean;
    const double plain_h_in_o = trace(o_only, plain(0));
    const double plain_o_in_h = trace(h_only, plain(1));
    // The plain assignment leaks each line into the other by the crosstalk of the matrix.
    CHECK(plain_h_in_o / o_level == Catch::Approx(a[0][1] / a[0][0]).epsilon(0.05));
    CHECK(plain_o_in_h / h_level ==
          Catch::Approx((a[1][0] + a[2][0]) / (a[1][1] + a[2][1])).epsilon(0.05));
    if (printing()) {
        const Moments plain_sky_h = moments(empty, plain(0));
        const Moments plain_sky_o = moments(empty, plain(1));
        std::cout << "matrix: " << a[0][0] << ' ' << a[0][1] << " / " << a[1][0] << ' ' << a[1][1]
                  << " / " << a[2][0] << ' ' << a[2][1] << '\n'
                  << "plain: Ha in OIII-only region " << plain_h_in_o << " ("
                  << plain_h_in_o / o_level << " of OIII " << o_level
                  << "), OIII in Ha-only region " << plain_o_in_h << " (" << plain_o_in_h / h_level
                  << " of Ha " << h_level << ")\n"
                  << "separated: Ha in OIII-only " << trace(o_only, residual(0))
                  << ", OIII in Ha-only " << trace(h_only, residual(1)) << '\n'
                  << "noise of the sky: plain Ha " << plain_sky_h.deviation << ", plain OIII "
                  << plain_sky_o.deviation << "; separated " << true_noise[0] << ", "
                  << true_noise[1] << " (amplification " << solution.amplification[0] << ", "
                  << solution.amplification[1] << "; continuum "
                  << *solution.continuum_amplification << ")\n";
        for (const std::string& sentence : starbench::dual_band_report(solution)) {
            std::cout << sentence << '\n';
        }
    }

    // Stars: through the dual-band filter their light is that of the two bands, which the
    // separation keeps apart as a mono camera with the two filters would. With the same profile
    // in every channel, a star leaves no ring: the deepest pixel around it is noise.
    for (const Star& star : field.stars) {
        const auto cx = static_cast<std::size_t>(std::lround(star.x));
        const auto cy = static_cast<std::size_t>(std::lround(star.y));
        for (std::size_t k = 0; k < 2; ++k) {
            double lowest = std::numeric_limits<double>::infinity();
            for (std::size_t y = cy - 6; y <= cy + 6; ++y) {
                for (std::size_t x = cx - 6; x <= cx + 6; ++x) {
                    lowest = std::min(lowest, residual(k)(y * size + x) - offset[k]);
                }
            }
            CHECK(lowest > -4.5 * true_noise[k]);
        }
    }
}

TEST_CASE("dual band: stars with wider profiles in green and blue against the plain assignment",
          "[dual_band]") {
    // A refractor focused in red blurs the stars of green and blue a little: the separation,
    // which takes a little green and blue from H-alpha, leaves a faint dark ring around stars in
    // H-alpha, which the plain assignment (H-alpha = red) does not. It must stay faint: below the
    // crosstalk of the matrix times the star.
    const DualBandCurves curves = made_up_camera();
    const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
    const Field field = make_field(curves, matrix, {1.5, 1.9, 2.1});
    const DualBandSolution solution = starbench::solve_dual_band(field.image, matrix);
    const std::array<Image, 2> lines = starbench::apply_dual_band(field.image, solution);
    double deepest_separated = 0.0;
    double deepest_plain = 0.0;
    std::size_t bright = 0;
    for (const Star& star : field.stars) {
        const auto cx = static_cast<std::size_t>(std::lround(star.x));
        const auto cy = static_cast<std::size_t>(std::lround(star.y));
        // Stars bright enough for their rings to rise above the noise.
        if (star.amplitude < 0.04 || cx < 9 || cy < 9 || cx + 9 >= size || cy + 9 >= size) {
            continue;
        }
        ++bright;
        // Rings of 1 pixel from 2 to 7 pixels around the star: their means against the sky, in
        // units of the star's peak in its brightest channel.
        constexpr std::size_t rings = 5;
        std::array<double, rings> separated{};
        std::array<double, rings> plain{};
        std::array<std::size_t, rings> count{};
        for (std::size_t y = cy - 8; y <= cy + 8; ++y) {
            for (std::size_t x = cx - 8; x <= cx + 8; ++x) {
                const double r =
                    std::hypot(static_cast<double>(x) - star.x, static_cast<double>(y) - star.y);
                if (r < 2.0 || r >= 7.0) {
                    continue;
                }
                const auto ring = static_cast<std::size_t>(r - 2.0);
                const std::size_t i = y * size + x;
                separated[ring] += lines[0].plane(0)[i] - solution.pedestal - field.h_alpha[i];
                plain[ring] +=
                    (field.image.plane(0)[i] - solution.background[0]) / matrix.response[0][0] -
                    field.h_alpha[i];
                ++count[ring];
            }
        }
        for (std::size_t ring = 0; ring < rings; ++ring) {
            const double scale = static_cast<double>(count[ring]) * star.amplitude;
            deepest_separated = std::min(deepest_separated, separated[ring] / scale);
            deepest_plain = std::min(deepest_plain, plain[ring] / scale);
        }
    }
    REQUIRE(bright >= 10);
    if (printing()) {
        std::cout << "stars with wider green and blue (" << bright
                  << " bright stars): deepest ring in H-alpha, separated " << deepest_separated
                  << ", plain " << deepest_plain << " (of the star's peak)\n";
    }
    // No ring deeper than 1 % of the star's peak beyond what the plain assignment shows (noise
    // and the bias of the measured backgrounds).
    CHECK(deepest_separated > deepest_plain - 0.01);
}

TEST_CASE("dual band: the process with the coefficients gives the same lines as the engine",
          "[dual_band]") {
    const DualBandCurves curves = made_up_camera();
    const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
    const Field field = make_field(curves, matrix);
    const std::array<Image, 2> lines =
        starbench::apply_dual_band(field.image, starbench::solve_dual_band(field.image, matrix));
    Image image = field.image;
    std::vector<std::string> messages;
    std::shared_ptr<const DualBandSolution> found;
    starbench::ExecutionContext context;
    context.messages = [&](std::string_view message) { messages.emplace_back(message); };
    context.findings = [&](const std::any& value) {
        if (const auto* solution = std::any_cast<std::shared_ptr<const DualBandSolution>>(&value)) {
            found = *solution;
        }
    };
    process().apply(image, coefficients(matrix), context);
    REQUIRE(image.channels() == 3);
    for (std::size_t i = 0; i < size * size; ++i) {
        REQUIRE(image.plane(0)[i] == lines[0].plane(0)[i]);
        REQUIRE(image.plane(1)[i] == lines[1].plane(0)[i]);
        REQUIRE(image.plane(2)[i] == lines[1].plane(0)[i]);
    }
    CHECK(image.metadata() == field.image.metadata());
    REQUIRE(found != nullptr);
    CHECK_FALSE(found->continuum_amplification.has_value());
    REQUIRE(messages.size() >= 5);
    CHECK_THAT(messages[0], ContainsSubstring("Mixing matrix"));
    CHECK_THAT(messages[3], ContainsSubstring("times what it would be without O III"));
}

TEST_CASE("dual band: ill-conditioned and degenerate matrices are refused or warned about",
          "[dual_band]") {
    const DualBandCurves curves = made_up_camera();
    const Field field = make_field(curves, starbench::dual_band_matrix(curves));
    const auto given = [](std::array<std::array<double, 2>, 3> rows) {
        return starbench::dual_band_matrix(rows);
    };
    // Every channel sees the lines in the same ratio.
    CHECK_THROWS_WITH(
        starbench::solve_dual_band(field.image, given({{{1.0, 0.5}, {0.5, 0.25}, {0.2, 0.1}}})),
        ContainsSubstring("do not tell H-alpha and O III apart"));
    // Nearly the same ratio: the noise would grow more than tenfold.
    CHECK_THROWS_WITH(
        starbench::solve_dual_band(field.image, given({{{1.0, 0.5}, {0.5, 0.25}, {0.2, 0.102}}})),
        ContainsSubstring("times what it would be with one line alone"));
    // The same through the process, which leaves the image as it was.
    Image image = field.image;
    ParameterSet parameters = coefficients(given({{{1.0, 0.5}, {0.5, 0.25}, {0.2, 0.1}}}));
    CHECK_THROWS_AS(process().apply(image, parameters), starbench::ProcessError);
    CHECK(image.plane(0)[0] == field.image.plane(0)[0]);

    // Poorly told apart: a warning with the amplification.
    const DualBandSolution poor =
        starbench::solve_dual_band(field.image, given({{{1.0, 0.6}, {0.6, 1.0}, {0.8, 0.8}}}));
    CHECK(poor.amplification[0] > 2.0);
    CHECK(poor.amplification[0] < 10.0);
    CHECK(std::any_of(poor.warnings.begin(), poor.warnings.end(), [](const std::string& text) {
        return text.find("tell the lines apart poorly") != std::string::npos;
    }));
    // A channel that sees neither line takes no part, with a warning.
    const DualBandSolution blind =
        starbench::solve_dual_band(field.image, given({{{1.0, 0.05}, {0.05, 1.0}, {0.0, 0.0}}}));
    CHECK(blind.solve[0][2] == 0.0);
    CHECK(blind.solve[1][2] == 0.0);
    const auto weak_blue = [](const std::string& text) {
        return text.find("blue channel's response to each line is below 1 %") != std::string::npos;
    };
    CHECK(std::any_of(blind.warnings.begin(), blind.warnings.end(), weak_blue));
    // A weak but nonzero response still enters the solution.
    const DualBandSolution weak =
        starbench::solve_dual_band(field.image, given({{{1.0, 0.05}, {0.05, 1.0}, {0.005, 0.0}}}));
    CHECK(weak.solve[0][2] != 0.0);
    CHECK(std::any_of(weak.warnings.begin(), weak.warnings.end(), weak_blue));
}

TEST_CASE("dual band: a mono image is refused with a clear message", "[dual_band]") {
    Image mono(16, 16, 1);
    const std::string expected = "needs a colour image of three channels";
    CHECK_THROWS_WITH(starbench::separate_dual_band(mono, "M42", process().default_parameters()),
                      ContainsSubstring(expected) && ContainsSubstring("'M42'"));
    CHECK_THROWS_WITH(process().apply(mono, process().default_parameters()),
                      ContainsSubstring(expected));
    REQUIRE(process().check_for(process().default_parameters(), {16, 16, 1}).has_value());
    CHECK_THAT(*process().check_for(process().default_parameters(), {16, 16, 1}),
               ContainsSubstring("A mono camera takes each line through its own filter"));
    CHECK_FALSE(process().check_for(process().default_parameters(), {16, 16, 3}).has_value());
}

TEST_CASE("dual band: the weights follow the noise of a debayered mosaic, not of its pixels",
          "[dual_band]") {
    // A Bayer mosaic (RGGB) of white noise of one level, debayered by bilinear interpolation:
    // each red and blue sample comes from a quarter of the photosites, green from half. The
    // noise of a pixel is about the same in every channel (lower in red and blue, whose pixels
    // are interpolated more), but the light each channel collected, and the noise of anything
    // larger than a pixel, is that of twice as many photosites in green.
    constexpr std::size_t n = 256;
    Deviates deviates(11);
    std::vector<double> raw(n * n);
    for (double& value : raw) {
        value = 0.01 + 0.001 * deviates.gaussian();
    }
    const auto colour_at = [](std::size_t x, std::size_t y) -> std::size_t {
        if (y % 2 == 0) {
            return x % 2 == 0 ? 0 : 1;
        }
        return x % 2 == 0 ? 1 : 2;
    };
    Image image(n, n, 3);
    for (std::size_t y = 0; y < n; ++y) {
        for (std::size_t x = 0; x < n; ++x) {
            for (std::size_t c = 0; c < 3; ++c) {
                double sum = 0.0;
                double weight = 0.0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const auto xx = static_cast<std::size_t>(std::clamp<long>(
                            static_cast<long>(x) + dx, 0, static_cast<long>(n) - 1));
                        const auto yy = static_cast<std::size_t>(std::clamp<long>(
                            static_cast<long>(y) + dy, 0, static_cast<long>(n) - 1));
                        if (colour_at(xx, yy) != c) {
                            continue;
                        }
                        const double w = (dx == 0 ? 2.0 : 1.0) * (dy == 0 ? 2.0 : 1.0);
                        sum += w * raw[yy * n + xx];
                        weight += w;
                    }
                }
                image.plane(c)[y * n + x] = static_cast<float>(sum / weight);
            }
        }
    }
    const DualBandSolution solution = starbench::solve_dual_band(
        image, starbench::dual_band_matrix(
                   std::array<std::array<double, 2>, 3>{{{1.0, 0.05}, {0.05, 1.0}, {0.02, 0.6}}}));
    // The weights from blocks of 8 x 8 pixels give green about twice the weight of red and blue
    // (exactly twice for blocks far larger than the interpolation).
    CHECK(solution.weights[1] == 1.0);
    CHECK(solution.weights[0] == Catch::Approx(0.5).margin(0.12));
    CHECK(solution.weights[2] == Catch::Approx(0.5).margin(0.12));
    if (printing()) {
        std::cout << "debayered: pixel noise " << solution.pixel_noise[0] << ' '
                  << solution.pixel_noise[1] << ' ' << solution.pixel_noise[2] << ", weights "
                  << solution.weights[0] << ' ' << solution.weights[1] << ' ' << solution.weights[2]
                  << '\n';
    }
}

TEST_CASE("dual band: strongly correlated noise of two channels is warned about", "[dual_band]") {
    Deviates deviates(5);
    Image image(128, 128, 3);
    for (std::size_t i = 0; i < 128 * 128; ++i) {
        const double shared = deviates.gaussian();
        image.plane(0)[i] = static_cast<float>(0.01 + 0.001 * deviates.gaussian());
        image.plane(1)[i] = static_cast<float>(0.01 + 0.001 * shared);
        image.plane(2)[i] =
            static_cast<float>(0.01 + 0.001 * (0.9 * shared + 0.436 * deviates.gaussian()));
    }
    const DualBandSolution solution = starbench::solve_dual_band(
        image, starbench::dual_band_matrix(
                   std::array<std::array<double, 2>, 3>{{{1.0, 0.05}, {0.05, 1.0}, {0.02, 0.6}}}));
    CHECK(solution.correlation[2] == Catch::Approx(0.9).margin(0.05));
    CHECK(std::abs(solution.correlation[0]) < 0.1);
    CHECK(std::any_of(
        solution.warnings.begin(), solution.warnings.end(), [](const std::string& text) {
            return text.find("green and blue channels is strongly correlated") != std::string::npos;
        }));
}

TEST_CASE("dual band: threads, cancellation and special values", "[dual_band]") {
    const DualBandCurves curves = made_up_camera();
    const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
    Field field = make_field(curves, matrix);
    // Special values in some pixels: NaN and infinities in one channel make both results NaN.
    field.image.plane(0)[100] = std::numeric_limits<float>::quiet_NaN();
    field.image.plane(1)[200] = std::numeric_limits<float>::infinity();
    field.image.plane(2)[300] = -std::numeric_limits<float>::infinity();
    field.image.plane(1)[400] = -0.0F;
    field.image.plane(2)[500] = std::numeric_limits<float>::max();

    const ParameterSet parameters = coefficients(matrix);
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    Image single = field.image;
    process().apply(single, parameters, one);
    for (const unsigned threads : {0U, 3U, 8U}) {
        CAPTURE(threads);
        starbench::ExecutionContext many;
        many.thread_limit = threads;
        Image image = field.image;
        process().apply(image, parameters, many);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t i = 0; i < size * size; ++i) {
                const float a = single.plane(c)[i];
                const float b = image.plane(c)[i];
                REQUIRE(((std::isnan(a) && std::isnan(b)) || a == b));
            }
        }
    }
    for (const std::size_t i : {std::size_t{100}, std::size_t{200}, std::size_t{300}}) {
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(std::isnan(single.plane(c)[i]));
        }
    }
    CHECK(std::isfinite(single.plane(0)[400]));
    // The largest float times the solution stays finite or becomes infinite, never NaN.
    CHECK_FALSE(std::isnan(single.plane(1)[500]));

    std::atomic<bool> cancel{true};
    starbench::ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    Image image = field.image;
    CHECK_THROWS_AS(process().apply(image, parameters, cancelled), starbench::ProcessCancelled);
    CHECK_THROWS_AS(starbench::separate_dual_band(field.image, "M42", parameters, cancelled),
                    starbench::ProcessCancelled);
    // Progress rises to 1.
    std::vector<double> fractions;
    starbench::ExecutionContext watched;
    watched.progress = [&](double fraction) { fractions.push_back(fraction); };
    image = field.image;
    process().apply(image, parameters, watched);
    REQUIRE_FALSE(fractions.empty());
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    CHECK(fractions.back() == 1.0);
}

TEST_CASE("dual band: the separated images carry the header, the solution and their filters",
          "[dual_band]") {
    const DualBandCurves curves = made_up_camera();
    const DualBandMatrix matrix = starbench::dual_band_matrix(curves);
    Field field = make_field(curves, matrix);
    starbench::ImageMetadata& metadata = field.image.metadata();
    metadata.keywords = {{"OBJECT", std::string("NGC 7000"), ""},
                         {"FILTER", std::string("DualBand"), ""},
                         {"EXPTIME", 300.0, "s"}};
    const starbench::WorldCoordinates wcs =
        starbench::WorldCoordinates::from_pointing({314.0, 44.0}, size, size, 2.0, 10.0, false);
    starbench::write_world_coordinates(metadata, wcs);

    const starbench::DualBandSeparation separated =
        starbench::separate_dual_band(field.image, "NGC 7000", coefficients(matrix));
    const std::array<const Image*, 2> results{&separated.h_alpha, &separated.oiii};
    const std::array<std::string, 2> filters{"Ha", "OIII"};
    const std::array<std::string, 2> words{"H-alpha", "O III"};
    for (std::size_t k = 0; k < 2; ++k) {
        CAPTURE(k);
        const Image& result = *results[k];
        CHECK(result.channels() == 1);
        CHECK(result.width() == size);
        const auto read = starbench::read_world_coordinates(result.metadata());
        REQUIRE(read.solution.has_value());
        CHECK(*read.solution == *starbench::read_world_coordinates(metadata).solution);
        std::vector<std::string> filter_values;
        std::vector<std::string> history;
        bool object = false;
        for (const starbench::HeaderKeyword& keyword : result.metadata().keywords) {
            if (keyword.name == "FILTER") {
                filter_values.push_back(std::get<std::string>(keyword.value));
            } else if (keyword.name == "HISTORY") {
                history.push_back(keyword.comment);
            } else if (keyword.name == "OBJECT") {
                object = true;
            }
        }
        CHECK(filter_values == std::vector<std::string>{filters[k]});
        CHECK(object);
        REQUIRE_FALSE(history.empty());
        CHECK(history.back() == "Starbench separate_dual_band: " + words[k] + " of NGC 7000");
    }
    // The same pixels as the process puts into the colour image.
    Image image = field.image;
    process().apply(image, coefficients(matrix));
    for (std::size_t i = 0; i < size * size; i += 97) {
        CHECK(image.plane(0)[i] == separated.h_alpha.plane(0)[i]);
        CHECK(image.plane(1)[i] == separated.oiii.plane(0)[i]);
    }
}
