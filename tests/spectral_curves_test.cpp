// SPDX-License-Identifier: GPL-3.0-or-later

// Curves over wavelength and synthetic photometry: the rules of a curve, its values, integrals
// against analytic ones (with the error of a spectrum sampled every 2 nm), products, the curves
// from formulas and the built-in collection, the import of every accepted file layout and its
// errors with line numbers, and the folder of imported curves.

#include "test_support.h"

#include <starbench/spectral_curves.h>
#include <starbench/synthetic_photometry.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using starbench::ChannelResponse;
using starbench::Curve;
using starbench::CurveError;
using starbench::CurveImportOptions;
using starbench::CurveInfo;
using starbench::CurveKind;
using starbench::CurvePoint;
using starbench::Detector;
using starbench::SyntheticPhotometry;

namespace {

CurveInfo info(CurveKind kind = CurveKind::filter, std::string identifier = "test") {
    return CurveInfo{
        .identifier = std::move(identifier), .name = "Test", .kind = kind, .source = "test"};
}

/// The error message of reading text, or empty if it reads.
std::string import_error(std::string_view text, CurveKind kind = CurveKind::filter,
                         std::size_t* line = nullptr, std::size_t column = 2) {
    try {
        CurveImportOptions options;
        options.kind = kind;
        options.column = column;
        (void)starbench::read_curve_text(text, options, "file.csv");
    } catch (const CurveError& error) {
        if (line != nullptr) {
            *line = error.line();
        }
        return error.what();
    }
    return {};
}

Curve read(std::string_view text, CurveKind kind = CurveKind::filter, std::size_t column = 2) {
    CurveImportOptions options;
    options.kind = kind;
    options.column = column;
    return starbench::read_curve_text(text, options, "my filter.csv");
}

bool contains(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

/// A white reference sampled from a function every step nm from lower to upper.
template <typename Function>
Curve sampled(double lower, double upper, double step, const Function& function) {
    std::vector<CurvePoint> points;
    const auto count = static_cast<std::size_t>(std::lround((upper - lower) / step));
    for (std::size_t i = 0; i <= count; ++i) {
        const double wavelength = lower + step * static_cast<double>(i);
        points.push_back({wavelength, function(wavelength)});
    }
    return Curve(info(CurveKind::white_reference, "sampled"), std::move(points));
}

} // namespace

TEST_CASE("A curve checks its points", "[spectral_curves]") {
    CHECK_NOTHROW(Curve(info(), {{400.0, 0.0}, {500.0, 1.0}}));
    CHECK_THROWS_AS(Curve(info(), {{400.0, 1.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{500.0, 1.0}, {400.0, 1.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{400.0, 0.0}, {400.0, 1.0}, {400.0, 0.5}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{400.0, -0.1}, {500.0, 1.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{400.0, 0.5}, {500.0, 1.5}}), CurveError);
    CHECK_NOTHROW(Curve(info(CurveKind::white_reference), {{400.0, 0.5}, {500.0, 1.5}}));
    CHECK_THROWS_AS(Curve(info(), {{50.0, 0.5}, {500.0, 1.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{400.0, 0.0}, {500.0, 0.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(), {{400.0, NAN}, {500.0, 1.0}}), CurveError);
    CHECK_THROWS_AS(Curve(info(CurveKind::filter, "Upper"), {{400.0, 1.0}, {500.0, 1.0}}),
                    CurveError);
    CHECK_THROWS_AS(Curve(info(CurveKind::filter, ""), {{400.0, 1.0}, {500.0, 1.0}}), CurveError);
    CurveInfo two_lines = info();
    two_lines.name = "a\nb";
    CHECK_THROWS_AS(Curve(two_lines, {{400.0, 1.0}, {500.0, 1.0}}), CurveError);
    CHECK(Curve().empty());
}

TEST_CASE("A curve's values, steps and integral", "[spectral_curves]") {
    // A step at 500 nm: 0.2 before, 0.8 after.
    const Curve curve(info(), {{400.0, 0.0}, {500.0, 0.2}, {500.0, 0.8}, {600.0, 0.4}});
    CHECK(curve.value_at(399.0) == 0.0);
    CHECK(curve.value_at(601.0) == 0.0);
    CHECK(curve.value_at(450.0) == Catch::Approx(0.1));
    CHECK(curve.value_at(500.0) == 0.8);
    CHECK(curve.value_at(550.0) == Catch::Approx(0.6));
    CHECK(curve.value_at(600.0) == 0.4);
    CHECK(curve.peak() == 0.8);
    CHECK(curve.integral() == Catch::Approx(0.5 * 0.2 * 100.0 + 0.5 * (0.8 + 0.4) * 100.0));

    const std::vector<double> grid{350.0, 450.0, 550.0, 650.0};
    const Curve resampled = curve.resampled(grid);
    REQUIRE(resampled.points().size() == 4);
    CHECK(resampled.points()[1].value == Catch::Approx(0.1));
    CHECK(resampled.points()[3].value == 0.0);
    CHECK(resampled.identifier() == "test");
    CHECK_THROWS_AS(curve.resampled(std::vector<double>{500.0}), CurveError);
}

TEST_CASE("Products of curves are exact at their points and keep steps", "[spectral_curves]") {
    const Curve ramp(info(), {{400.0, 0.0}, {600.0, 1.0}});
    const Curve band = starbench::band_pass(450.0, 550.0);
    const std::vector<Curve> both{ramp, band};
    const Curve product = starbench::curve_product(both, info(CurveKind::filter, "product"), 10.0);
    CHECK(product.first_wavelength() == 450.0);
    CHECK(product.last_wavelength() == 550.0);
    for (const CurvePoint& point : product.points()) {
        CHECK(point.value == Catch::Approx((point.wavelength - 400.0) / 200.0));
    }
    // The product of a ramp and itself is a parabola; points every 1 nm.
    const std::vector<Curve> square{ramp, ramp};
    const Curve parabola = starbench::curve_product(square, info(CurveKind::filter, "square"), 1.0);
    CHECK(parabola.points().size() == 201);
    CHECK(parabola.value_at(500.0) == Catch::Approx(0.25));
    // Exact integral of t^2 over 200 nm: 200 / 3; the straight lines add h^2/12 * 200 * f''.
    CHECK(parabola.integral() ==
          Catch::Approx(200.0 / 3.0 + 1.0 / 12.0 * 200.0 * 2.0 / (200.0 * 200.0)).epsilon(1e-9));
    const std::vector<Curve> apart{starbench::band_pass(400.0, 450.0),
                                   starbench::band_pass(500.0, 550.0)};
    CHECK_THROWS_AS(starbench::curve_product(apart, info(), 1.0), CurveError);

    // A step inside the range of the other curve stays a step.
    const Curve stepped(info(), {{400.0, 0.5}, {500.0, 0.5}, {500.0, 1.0}, {600.0, 1.0}});
    const std::vector<Curve> with_step{ramp, stepped};
    const Curve kept = starbench::curve_product(with_step, info(CurveKind::filter, "kept"), 50.0);
    CHECK(kept.value_at(499.999) == Catch::Approx(0.25).epsilon(1e-4));
    CHECK(kept.value_at(500.0) == Catch::Approx(0.5));
}

TEST_CASE("Synthetic photometry integrates exactly and as stated for sampled spectra",
          "[spectral_curves]") {
    const ChannelResponse band{"band", {starbench::band_pass(400.0, 700.0)}};
    const Curve none;

    // Exact for straight-line spectra: F = lambda / 1000 through a flat band, energy and photons.
    const Curve line = sampled(300.0, 800.0, 50.0, [](double w) { return w / 1000.0; });
    CHECK(starbench::synthetic_signal(line, band, none, Detector::energy_integrating) ==
          Catch::Approx((700.0 * 700.0 - 400.0 * 400.0) / 2000.0).epsilon(1e-13));
    CHECK(starbench::synthetic_signal(line, band, none, Detector::photon_counting) *
              starbench::photon_energy_nm ==
          Catch::Approx((700.0 * 700.0 * 700.0 - 400.0 * 400.0 * 400.0) / 3000.0).epsilon(1e-13));

    // A smooth spectrum sampled every 2 nm: F = exp(-lambda / 300). The integral of the straight
    // lines differs from the true one by h^2 / 12 (f'(b) - f'(a)) to leading order.
    const auto f = [](double w) { return std::exp(-w / 300.0); };
    const Curve smooth = sampled(336.0, 1020.0, 2.0, f);
    const double exact = 300.0 * (f(400.0) - f(700.0));
    const double predicted = 4.0 / 12.0 * (-f(700.0) / 300.0 + f(400.0) / 300.0);
    const double energy =
        starbench::synthetic_signal(smooth, band, none, Detector::energy_integrating);
    CHECK(energy - exact == Catch::Approx(predicted).epsilon(1e-3));
    CHECK(std::abs(energy / exact - 1.0) < 4e-6);

    // A black body of 5772 K, sampled every 2 nm, against the integral of Planck's law by
    // Simpson's rule every 0.01 nm: within 5e-6.
    const Curve body = starbench::black_body(5772.0);
    const auto planck = [](double w) {
        const double c2 = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9;
        return std::pow(w / 550.0, -5.0) / std::expm1(c2 / (w * 5772.0)) /
               (1.0 / std::expm1(c2 / (550.0 * 5772.0)));
    };
    double simpson = 0.0;
    const double h = 0.01;
    for (int i = 0; i < 30000; i += 2) {
        const double a = 400.0 + h * i;
        simpson +=
            h / 3.0 *
            (planck(a) * a + 4.0 * planck(a + h) * (a + h) + planck(a + 2.0 * h) * (a + 2.0 * h));
    }
    const double photons =
        starbench::synthetic_signal(body, band, none) * starbench::photon_energy_nm;
    CHECK(std::abs(photons / simpson - 1.0) < 5e-6);
}

TEST_CASE("Weights on a grid give the signals of the sampled curve", "[spectral_curves]") {
    const starbench::SpectrumGrid grid = starbench::gaia_xp_wavelengths();
    REQUIRE(grid.size() == 343);
    CHECK(grid.front() == 336.0);
    CHECK(grid.back() == 1020.0);
    const Curve qe(info(CurveKind::sensor, "qe"), {{350.0, 0.3}, {550.0, 0.8}, {1000.0, 0.2}});
    std::vector<ChannelResponse> channels{
        {"red", {starbench::find_curve("ideal_red").value()}},
        {"overlap",
         {Curve(info(CurveKind::filter, "tri"), {{401.3, 0.0}, {555.5, 0.9}, {700.7, 0.0}})}},
        {"near infrared", {starbench::band_pass(900.0, 1100.0)}},
    };
    const SyntheticPhotometry photometry(grid, channels, qe);
    const Curve body = starbench::black_body(4200.0).resampled(grid);
    std::vector<double> fluxes;
    for (const CurvePoint& point : body.points()) {
        fluxes.push_back(point.value);
    }
    const std::vector<double> signals = photometry.signals(fluxes);
    for (std::size_t c = 0; c < channels.size(); ++c) {
        CHECK(signals[c] ==
              Catch::Approx(starbench::synthetic_signal(body, channels[c], qe)).epsilon(1e-12));
    }
    // The sensor ends at 1000 nm, before the grid does: nothing of the third channel is lost.
    CHECK(photometry.uncovered_share(0) == 0.0);
    CHECK(photometry.uncovered_share(2) == Catch::Approx(0.0).margin(1e-12));
    CHECK_THROWS_AS(photometry.signals(std::vector<double>(10, 1.0)), CurveError);
    CHECK_THROWS_AS(
        SyntheticPhotometry(grid, {{"far", {starbench::band_pass(1500.0, 1600.0)}}}, Curve()),
        CurveError);

    // The scale of a spectrum scales its signals and nothing else.
    std::vector<double> scaled = fluxes;
    for (double& value : scaled) {
        value *= 1e-17;
    }
    const std::vector<double> small = photometry.signals(scaled);
    CHECK(small[0] / small[1] == Catch::Approx(signals[0] / signals[1]).epsilon(1e-14));
}

TEST_CASE("The uncovered share of a channel beyond the grid", "[spectral_curves]") {
    const SyntheticPhotometry photometry(starbench::gaia_xp_wavelengths(),
                                         {{"band", {starbench::band_pass(900.0, 1100.0)}}},
                                         Curve());
    CHECK(photometry.uncovered_share(0) == Catch::Approx(80.0 / 200.0).epsilon(1e-12));
}

TEST_CASE("Curves from formulas and the built-in collection", "[spectral_curves]") {
    const Curve narrow = starbench::narrowband_filter(656.28, 3.0);
    CHECK(narrow.first_wavelength() == Catch::Approx(654.78));
    CHECK(narrow.last_wavelength() == Catch::Approx(657.78));
    CHECK(narrow.integral() == Catch::Approx(3.0));
    CHECK_THROWS_AS(starbench::narrowband_filter(656.0, 0.0), CurveError);
    CHECK_THROWS_AS(starbench::black_body(500.0), CurveError);

    // Wien's displacement law: the peak of F_lambda at 2.897771955e6 nm K / T.
    for (const double temperature : {4000.0, 5772.0, 9000.0}) {
        const Curve body = starbench::black_body(temperature);
        double peak_wavelength = 0.0;
        double peak = 0.0;
        for (const CurvePoint& point : body.points()) {
            if (point.value > peak) {
                peak = point.value;
                peak_wavelength = point.wavelength;
            }
        }
        CHECK(std::abs(peak_wavelength - 2.897771955e6 / temperature) <= 2.0);
        CHECK(body.value_at(550.0) == Catch::Approx(1.0));
    }
    const Curve photons = starbench::flat_spectrum(starbench::FlatSpectrum::photons);
    CHECK(photons.value_at(1100.0) == Catch::Approx(0.5));
    const Curve frequency = starbench::flat_spectrum(starbench::FlatSpectrum::frequency);
    CHECK(frequency.value_at(1100.0) == Catch::Approx(0.25));

    std::set<std::string> identifiers;
    for (const Curve& curve : starbench::builtin_curves()) {
        CHECK(!curve.empty());
        CHECK(!curve.source().empty());
        CHECK(identifiers.insert(curve.identifier()).second);
    }
    for (const char* identifier :
         {"ideal_red", "ideal_green", "ideal_blue", "ideal_luminance", "narrowband_ha_3nm",
          "narrowband_oiii_7nm", "narrowband_sii_3nm", "flat_qe", "black_body_5772", "flat_energy",
          "flat_photons", "flat_frequency"}) {
        CHECK(identifiers.count(identifier) == 1);
    }
    CHECK(starbench::find_curve("ideal_red")->kind() == CurveKind::filter);
    CHECK(starbench::find_curve("flat_qe")->kind() == CurveKind::sensor);
    CHECK(starbench::find_curve("black_body_5772")->kind() == CurveKind::white_reference);
}

TEST_CASE("The measured white references", "[spectral_curves]") {
    struct Expected {
        const char* identifier;
        double last;
        // Values of the table at 300, 550 and 656 nm and at its last point, exactly as
        // make_measured_spectra.py wrote them: a regenerated table that differs fails here.
        std::array<double, 4> values;
    };
    const std::array<Expected, 5> expected{{
        {"sun_measured", 1100.0, {0.254319, 1.01542, 0.795495, 0.314375}},
        {"galaxy_elliptical", 992.0, {0.075202, 0.975361, 1.07738, 1.07344}},
        {"galaxy_s0", 992.0, {0.138171, 1.03784, 1.07838, 1.0546}},
        {"galaxy_sa", 992.0, {0.205411, 1.03157, 1.18437, 0.987264}},
        {"galaxy_sb", 992.0, {0.307172, 1.01334, 1.16712, 0.99903}},
    }};
    for (const Expected& entry : expected) {
        CAPTURE(entry.identifier);
        const std::optional<Curve> found = starbench::find_curve(entry.identifier, "/nonexistent");
        REQUIRE(found.has_value());
        const Curve& curve = *found;
        CHECK(curve.kind() == CurveKind::white_reference);
        CHECK(contains(curve.source(), "doi:10.17909/t9-khb7-4049"));
        CHECK(contains(curve.source(), "CC BY 4.0"));
        CHECK(contains(curve.source(), "Changed for Starbench"));
        // Every 2 nm from 300 nm, ahead of the Gaia grid's 336 nm, to the end of the data.
        CHECK(curve.first_wavelength() == 300.0);
        CHECK(curve.last_wavelength() == entry.last);
        const std::span<const CurvePoint> points = curve.points();
        REQUIRE(points.size() == static_cast<std::size_t>((entry.last - 300.0) / 2.0) + 1);
        double band = 0.0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            CHECK(points[i].wavelength == 300.0 + 2.0 * static_cast<double>(i));
            CHECK(points[i].value > 0.0);
            if (i > 0 && points[i].wavelength > 500.0 && points[i].wavelength <= 600.0) {
                band += (points[i - 1].value + points[i].value);
            }
        }
        // A mean of 1 from 500 to 600 nm, up to the six digits of the table.
        CHECK(band / 100.0 == Catch::Approx(1.0).epsilon(1e-5));
        CHECK(points[0].value == entry.values[0]);
        CHECK(points[125].value == entry.values[1]);
        CHECK(points[178].value == entry.values[2]);
        CHECK(points.back().value == entry.values[3]);
    }
    // The light of galaxies ends at 992 nm, before the end of the Gaia grid; the Sun's covers it.
    CHECK(starbench::find_curve("sun_measured", "/nonexistent")->last_wavelength() >= 1020.0);

    const std::optional<Curve> standard =
        starbench::find_curve(starbench::default_white_reference, "/nonexistent");
    REQUIRE(standard.has_value());
    CHECK(standard->identifier() == "galaxy_sb");
    CHECK(standard->kind() == CurveKind::white_reference);

    // Colours through the ideal bands with a flat quantum efficiency: ln(red / green) and
    // ln(blue / green) of the photon counts.
    const auto colours = [](const Curve& spectrum) {
        const Curve qe = starbench::flat_quantum_efficiency();
        const auto count = [&](const char* band) {
            return starbench::synthetic_signal(
                spectrum, ChannelResponse{band, {*starbench::find_curve(band, "/nonexistent")}},
                qe);
        };
        const double green = count("ideal_green");
        return std::array<double, 2>{std::log(count("ideal_red") / green),
                                     std::log(count("ideal_blue") / green)};
    };
    const auto colour_of = [&](const char* identifier) {
        return colours(*starbench::find_curve(identifier, "/nonexistent"));
    };
    // The measured Sun lies near a black body of its effective temperature, 5772 K: within 0.06
    // in both logarithms (about 3 % apart, from the Sun's absorption lines; a black body of
    // 5000 K is 0.13 and 0.18 away).
    const std::array<double, 2> sun = colour_of("sun_measured");
    const std::array<double, 2> body = colour_of("black_body_5772");
    CHECK(std::abs(sun[0] - body[0]) < 0.06);
    CHECK(std::abs(sun[1] - body[1]) < 0.06);
    // Galaxies are redder than the Sun, and an elliptical, of old stars only, is redder than a
    // spiral with young blue stars, in both colours; the old stars of E and S0 give clearly less
    // blue than the spirals.
    const std::array<double, 2> elliptical = colour_of("galaxy_elliptical");
    const std::array<double, 2> lenticular = colour_of("galaxy_s0");
    const std::array<double, 2> early = colour_of("galaxy_sa");
    const std::array<double, 2> spiral = colour_of("galaxy_sb");
    for (const auto& galaxy : {elliptical, lenticular, early, spiral}) {
        CHECK(galaxy[0] > sun[0]);
        CHECK(galaxy[1] < sun[1]);
    }
    CHECK(elliptical[0] > spiral[0]);
    CHECK(elliptical[1] < spiral[1]);
    for (const auto& old : {elliptical, lenticular}) {
        CHECK(old[1] < early[1] - 0.05);
        CHECK(old[1] < spiral[1] - 0.05);
    }
}

TEST_CASE("Curve files in every accepted layout", "[spectral_curves]") {
    const auto check = [](const Curve& curve, std::vector<CurvePoint> expected) {
        REQUIRE(curve.points().size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK(curve.points()[i].wavelength == Catch::Approx(expected[i].wavelength));
            CHECK(curve.points()[i].value == Catch::Approx(expected[i].value));
        }
    };
    const std::vector<CurvePoint> basic{{400.0, 0.1}, {500.0, 0.5}, {600.0, 0.2}};
    // Comma separated, with and without spaces; fractions and percent.
    check(read("400,0.1\n500,0.5\n600,0.2\n"), basic);
    check(read("400, 10\n500, 50\n600, 20"), basic);
    check(read("400 ,10\n500 , 50\n600,20\n"), basic);
    // Semicolon with decimal commas and a header in percent.
    check(read("Wavelength (nm);Transmission (%)\n400;10\n500;50,0\n600;20\n"), basic);
    check(read("Wavelength;T\n400;0,1\n500;0,5\n600;0,2\n"), basic);
    // Tabs and spaces, with decimal points and decimal commas.
    check(read("lambda\tT\n400\t0,1\n500\t0.5\n600\t0,2\n"), basic);
    check(read("  400   0.1\n500 0.5\n\n600    0.2   \n"), basic);
    check(read("400 0,1\n500 0,5\n600 0,2\n"), basic);
    // Exponents, comments, Windows line ends and a byte order mark.
    check(read("\xEF\xBB\xBF# a comment\r\n4e2,1E-1\r\n\r\n5.0e+2,5e-1\r\n# more\r\n600,0.2\r\n"),
          basic);
    // Percent said in words.
    check(read("wavelength nm,transmission percent\n400,10\n500,50\n600,20\n"), basic);
    // Units of wavelength from the header, and by the rule without one.
    check(read("Wavelength (A),T\n4000,0.1\n5000,0.5\n6000,0.2\n"), basic);
    check(read("Wavelength (\xC3\x85),T\n4000,0.1\n5000,0.5\n6000,0.2\n"), basic);
    check(read("Wavelength [\xC2\xB5m],T\n0.4,0.1\n0.5,0.5\n0.6,0.2\n"), basic);
    check(read("wavelength_um,T\n0.4,0.1\n0.5,0.5\n0.6,0.2\n"), basic);
    check(read("4000,0.1\n5000,0.5\n6000,0.2\n"), basic);
    check(read("0.4,0.1\n0.5,0.5\n0.6,0.2\n"), basic);
    check(read("Wavelength (nm),T\n1600,0.1\n1700,0.5\n"), {{1600.0, 0.1}, {1700.0, 0.5}});
    // Several value columns: the one asked for.
    check(read("nm,red,green,blue\n400,0.3,0.1,0.9\n500,0.2,0.5,0.4\n600,0.9,0.2,0.1\n",
               CurveKind::filter, 3),
          basic);
    // A header whose columns are separated in another way than the numbers still gives the units.
    const std::vector<CurvePoint> small{{400.0, 0.001}, {500.0, 0.005}, {600.0, 0.002}};
    check(read("Wavelength (nm),Transmission (%)\n400;0.1\n500;0.5\n600;0.2\n"), small);
    check(read("Wavelength (nm);Transmission (%)\n400,0.1\n500,0.5\n600,0.2\n"), small);
    check(read("Wavelength (nm),Transmission (%)\n400 0.1\n500 0.5\n600 0.2\n"), small);
    check(read("Wavelength (nm);T\n1600,0.1\n1700,0.5\n"), {{1600.0, 0.1}, {1700.0, 0.5}});
    // A title in front of the numbers has no columns, and its words are no units.
    check(read("A percent\n400,0.1\n500,0.5\n600,0.2\n"), basic);
    // White references keep their values, whatever their scale.
    check(read("400,5\n500,25\n", CurveKind::white_reference), {{400.0, 5.0}, {500.0, 25.0}});

    const Curve curve = read("400,0.1\n500,0.5\n");
    CHECK(curve.identifier() == "my_filter");
    CHECK(curve.name() == "my filter");
    CHECK(curve.source() == "Imported from my filter.csv");
}

TEST_CASE("Curve files with errors are refused with their line", "[spectral_curves]") {
    std::size_t line = 0;
    CHECK(contains(import_error("400,0.1\n500,abc\n", CurveKind::filter, &line),
                   "line 2: 'abc' in column 2 is not a number"));
    CHECK(line == 2);
    CHECK(contains(import_error("# c\n400,0.1\n300,0.2\n", CurveKind::filter, &line), "line 3:"));
    CHECK(contains(import_error("400,0.1\n300,0.2\n"), "must rise"));
    CHECK(contains(import_error("400\n500\n", CurveKind::filter, &line), "1 column"));
    CHECK(line == 1);
    CHECK(contains(import_error("400,-0.1\n500,0.2\n", CurveKind::filter, &line), "below 0"));
    CHECK(line == 1);
    CHECK(contains(import_error("400,50\n500,150\n", CurveKind::filter, &line), "above 100 %"));
    CHECK(line == 2);
    CHECK(contains(import_error("# only a comment\n\n"), "no lines of numbers"));
    CHECK(contains(import_error("400,0.1\n"), "fewer than two points"));
    CHECK(contains(import_error("400;1.000,5\n500;0,5\n", CurveKind::filter, &line),
                   "is not a number"));
    CHECK(line == 1);
    CHECK(contains(import_error("50,0.1\n60,0.2\n", CurveKind::filter, &line), "outside"));
    CHECK(contains(import_error("wavelength nm um,T\n400,0.1\n500,0.2\n", CurveKind::filter, &line),
                   "more than one unit"));
    CHECK(line == 1);
    CHECK(contains(import_error("400,0.1\n500,0.2\n", CurveKind::filter, nullptr, 1),
                   "column of the values"));
    CHECK(contains(import_error("400,0.1\n500,0.2\n", CurveKind::filter, nullptr, 3), "line 1:"));
    CHECK(contains(import_error("400,0\n500,0\n"), "0 everywhere"));
}

TEST_CASE("Imported curves are stored, listed, found, replaced and removed", "[spectral_curves]") {
    const std::filesystem::path folder = starbench::test::fresh_directory("spectral_curves");
    const std::filesystem::path source_folder = folder / "source";
    const std::filesystem::path store = folder / "store";
    std::filesystem::create_directories(source_folder);
    starbench::test::write_file(source_folder / "Night Red.txt",
                                "Wavelength (nm);T (%)\n580;0\n600;95,5\n700;96\n720;0\n");

    CurveImportOptions options;
    const Curve imported =
        starbench::import_curve_file(source_folder / "Night Red.txt", options, false, store);
    CHECK(imported.identifier() == "night_red");
    CHECK(imported.points()[1].value == Catch::Approx(0.955));
    CHECK(std::filesystem::exists(store / "night_red.csv"));

    // The stored text reads back as the same curve.
    CHECK(starbench::read_stored_curve(starbench::curve_text(imported), "night_red.csv") ==
          imported);

    std::vector<std::string> problems;
    const std::vector<Curve> all = starbench::available_curves(store, &problems);
    CHECK(problems.empty());
    CHECK(all.size() ==
          starbench::builtin_curves().size() + starbench::collection_curves().size() + 1);
    CHECK(all.back() == imported);
    CHECK(starbench::find_curve("night_red", store) == imported);
    CHECK(!starbench::find_curve("night_red", folder / "elsewhere"));

    // Once only, unless replaced; never over a built-in curve.
    CHECK_THROWS_AS(
        starbench::import_curve_file(source_folder / "Night Red.txt", options, false, store),
        CurveError);
    options.name = "Night red, measured";
    CHECK(starbench::import_curve_file(source_folder / "Night Red.txt", options, true, store)
              .name() == "Night red, measured");
    options.identifier = "ideal_red";
    CHECK_THROWS_AS(
        starbench::import_curve_file(source_folder / "Night Red.txt", options, false, store),
        CurveError);
    // Nor over a curve of the collections.
    REQUIRE_FALSE(starbench::collection_curves().empty());
    options.identifier = starbench::collection_curves().front().identifier();
    CHECK_THROWS_AS(
        starbench::import_curve_file(source_folder / "Night Red.txt", options, false, store),
        CurveError);
    CHECK_THROWS_AS(
        starbench::import_curve_file(source_folder / "missing.txt", options, false, store),
        CurveError);

    // Whose response the curve is, where the import says it: kept in the file, in a line that
    // versions before it skip as they skip any other.
    using starbench::CurveResponse;
    options = {};
    CHECK_FALSE(imported.info().response);
    CHECK(starbench::curve_text(imported).find("# response") == std::string::npos);
    for (const CurveResponse response : {CurveResponse::filter, CurveResponse::colour_sensor}) {
        options.response = response;
        const Curve marked =
            starbench::import_curve_file(source_folder / "Night Red.txt", options, true, store);
        CHECK(marked.info().response == response);
        CHECK(starbench::colour_sensor_channel(marked) ==
              (response == CurveResponse::colour_sensor));
        CHECK(starbench::find_curve("night_red", store) == marked);
        CHECK(std::ranges::equal(marked.points(), imported.points()));
    }
    CHECK(starbench::curve_text(*starbench::find_curve("night_red", store))
              .find("# response: colour_sensor\n") != std::string::npos);
    options.kind = CurveKind::sensor;
    CHECK_THROWS_AS(
        starbench::import_curve_file(source_folder / "Night Red.txt", options, true, store),
        CurveError);
    // A value of a later version is left out, not refused.
    CHECK_FALSE(
        starbench::read_stored_curve(
            "# identifier: a\n# kind: filter\n# response: other\n400,0.1\n500,0.2\n", "a.csv")
            .info()
            .response);

    // A file that cannot be read is left out with a problem.
    starbench::test::write_file(store / "broken.csv", "# identifier: broken\n400,x\n");
    problems.clear();
    CHECK(starbench::imported_curves(store, &problems).size() == 1);
    CHECK(problems.size() == 1);

    CHECK(starbench::remove_imported_curve("night_red", store));
    CHECK(!starbench::remove_imported_curve("night_red", store));
    CHECK(!starbench::remove_imported_curve("../source/Night Red", store));
    CHECK(!starbench::find_curve("night_red", store));

    // The folder that is set is used by default.
    starbench::set_curve_folder(store);
    CHECK(starbench::curve_folder() == store);
    starbench::set_curve_folder({});
    CHECK(starbench::curve_folder() != store);
}
