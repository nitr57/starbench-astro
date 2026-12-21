// SPDX-License-Identifier: GPL-3.0-or-later

// The colours of stars without a spectrum (starbench/star_colour.h): black bodies through curves
// against an independent integration and against the limits of Planck's law, the temperature
// of a ratio of two channels there and back from 2500 to 40000 K, the colour-temperature
// relation and its local table importer, the check of BP and RP against G, and the field's
// relation on made-up stars.

#include <starbench/process.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_colour.h>
#include <starbench/synthetic_photometry.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

using namespace starbench;

namespace {

std::vector<ChannelResponse> ideal_channels() {
    return {ChannelResponse{"red", {*find_curve("ideal_red")}},
            ChannelResponse{"green", {*find_curve("ideal_green")}},
            ChannelResponse{"blue", {*find_curve("ideal_blue")}}};
}

/// A sensor whose efficiency changes between its points, so that the integrand is a product
/// of lines and Planck's law.
Curve sloped_sensor() {
    return Curve(
        CurveInfo{.identifier = "test_sensor",
                  .name = "Test sensor",
                  .kind = CurveKind::sensor,
                  .source = ""},
        {{350.0, 0.2}, {450.0, 0.7}, {530.0, 0.8}, {650.0, 0.5}, {800.0, 0.2}, {1000.0, 0.05}});
}

/// The signal by composite Simpson's rule on steps of 0.01 nm between every point of the
/// curves: written apart from the photometry, for its check.
double simpson_signal(const std::vector<const Curve*>& curves, double temperature, bool photons) {
    double lower = 0.0;
    double upper = 1e9;
    std::vector<double> bounds;
    for (const Curve* curve : curves) {
        lower = std::max(lower, curve->first_wavelength());
        upper = std::min(upper, curve->last_wavelength());
    }
    for (const Curve* curve : curves) {
        for (const CurvePoint& point : curve->points()) {
            if (point.wavelength > lower && point.wavelength < upper) {
                bounds.push_back(point.wavelength);
            }
        }
    }
    bounds.push_back(lower);
    bounds.push_back(upper);
    std::sort(bounds.begin(), bounds.end());
    bounds.erase(std::unique(bounds.begin(), bounds.end()), bounds.end());
    const double c2 = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9;
    const double c1 = 2.0 * 6.62607015e-34 * 299792458.0 * 299792458.0 * 1e36;
    const double energy = 6.62607015e-34 * 299792458.0 / 1e-9;
    double total = 0.0;
    for (std::size_t piece = 0; piece + 1 < bounds.size(); ++piece) {
        const double from = bounds[piece];
        const double to = bounds[piece + 1];
        // Inside the piece, so that a step of a curve at its end does not count twice.
        const auto integrand = [&](double w, bool at_end) {
            double product = 1.0;
            const double inside = at_end ? (w == from ? from + 1e-9 : to - 1e-9) : w;
            for (const Curve* curve : curves) {
                product *= curve->value_at(inside);
            }
            const double planck = c1 / std::pow(w, 5.0) / (std::exp(c2 / (w * temperature)) - 1.0);
            return product * planck * (photons ? w / energy : 1.0);
        };
        auto steps = static_cast<std::size_t>(std::ceil((to - from) / 0.01));
        steps += steps % 2;
        const double h = (to - from) / static_cast<double>(steps);
        double sum = integrand(from, true) + integrand(to, true);
        for (std::size_t k = 1; k < steps; ++k) {
            sum += (k % 2 == 1 ? 4.0 : 2.0) * integrand(from + h * static_cast<double>(k), false);
        }
        total += sum * h / 3.0;
    }
    return total;
}

} // namespace

TEST_CASE("Planck's law and its slope") {
    // The Sun's temperature at 500 nm: 2 h c^2 / lambda^5 / (e^x - 1).
    const double x = second_radiation_constant_nm / (500.0 * 5772.0);
    const double expected = 1.1910429723971884e20 / std::pow(500.0, 5.0) / std::expm1(x);
    CHECK(planck_radiance(500.0, 5772.0) == Catch::Approx(expected).epsilon(1e-14));
    // About 2.6e4 W m^-2 sr^-1 nm^-1 there.
    CHECK(planck_radiance(500.0, 5772.0) == Catch::Approx(2.63e4).epsilon(0.01));
    // Far on the Wien side the exponential overflows: 0, not NaN.
    CHECK(planck_radiance(10.0, 500.0) == 0.0);
    CHECK(planck_radiance_slope(10.0, 500.0) == 0.0);
    // The slope against a central difference.
    for (const double t : {1000.0, 5772.0, 40000.0}) {
        const double h = t * 1e-5;
        const double numeric =
            (planck_radiance(600.0, t + h) - planck_radiance(600.0, t - h)) / (2.0 * h);
        CHECK(planck_radiance_slope(600.0, t) == Catch::Approx(numeric).epsilon(1e-8));
    }
}

TEST_CASE("Black bodies through curves agree with an independent integration") {
    const Curve sensor = sloped_sensor();
    std::vector<ChannelResponse> channels = ideal_channels();
    channels.push_back(ChannelResponse{"hydrogen alpha", {narrowband_filter(656.28, 7.0)}});
    for (const Detector detector : {Detector::photon_counting, Detector::energy_integrating}) {
        const BlackBodyPhotometry photometry(channels, sensor, detector);
        REQUIRE(photometry.channel_count() == 4);
        for (const double t : {1000.0, 2500.0, 5772.0, 12000.0, 40000.0, 100000.0}) {
            const std::vector<double> signals = photometry.signals(t);
            for (std::size_t c = 0; c < channels.size(); ++c) {
                std::vector<const Curve*> curves;
                for (const Curve& filter : channels[c].filters) {
                    curves.push_back(&filter);
                }
                curves.push_back(&sensor);
                const double reference =
                    simpson_signal(curves, t, detector == Detector::photon_counting);
                INFO("channel " << c << " at " << t << " K");
                // Simpson on 0.01 nm is good to far better than 1e-9 here.
                CHECK(signals[c] == Catch::Approx(reference).epsilon(1e-9));
            }
        }
    }
}

TEST_CASE("Black bodies through curves agree with synthetic photometry of their spectra") {
    // A spectrum of Planck's law on Gaia's grid, integrated by SyntheticPhotometry (straight
    // lines between the samples), against the exact integral over the same range: the grid's
    // 2 nm leave an error of the order of 1e-5.
    const SpectrumGrid grid = gaia_xp_wavelengths();
    const std::vector<ChannelResponse> channels = ideal_channels();
    const SyntheticPhotometry synthetic(grid, channels, flat_quantum_efficiency(),
                                        Detector::photon_counting);
    const BlackBodyPhotometry black_body(channels, flat_quantum_efficiency(),
                                         Detector::photon_counting, Curve(), grid.front(),
                                         grid.back());
    for (const double t : {3000.0, 6000.0, 15000.0}) {
        std::vector<double> fluxes;
        for (const double w : grid) {
            fluxes.push_back(planck_radiance(w, t));
        }
        const std::vector<double> sampled = synthetic.signals(fluxes);
        const std::vector<double> exact = black_body.signals(t);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(exact[c] == Catch::Approx(sampled[c]).epsilon(1e-4));
        }
    }
}

TEST_CASE("Black bodies reach the limits of Planck's law") {
    const BlackBodyPhotometry photometry(ideal_channels(), flat_quantum_efficiency(),
                                         Detector::energy_integrating);
    // Hot: the Rayleigh-Jeans law 2 c k T / lambda^4, to which Planck's law comes within
    // x / 2 = h c / (2 lambda k T), 1.8 % at 400 nm and 1e6 K.
    const double k = 1.380649e-23;
    const double c = 299792458.0;
    for (std::size_t channel = 0; channel < 3; ++channel) {
        const double lower = 600.0 - 100.0 * static_cast<double>(channel);
        const double upper = lower + 100.0;
        // The integral of 2 c k T lambda^-4 from lower to upper, in the units of
        // planck_radiance (lambda in nm: 1e27).
        const double rayleigh_jeans = 2.0 * c * k * hottest_black_body * 1e27 / 3.0 *
                                      (std::pow(lower, -3.0) - std::pow(upper, -3.0));
        const double signal = photometry.signals(hottest_black_body)[channel];
        CHECK(signal < rayleigh_jeans);
        CHECK(signal == Catch::Approx(rayleigh_jeans).epsilon(0.02));
    }
    // So the colours of very hot black bodies hardly change any more.
    const std::vector<double> a = photometry.signals(5e5);
    const std::vector<double> b = photometry.signals(hottest_black_body);
    CHECK(b[2] / b[1] == Catch::Approx(a[2] / a[1]).epsilon(0.01));

    // Cool: Wien's law 2 h c^2 / lambda^5 e^(-x), which Planck's law equals within e^(-x), far
    // below 1e-15 at 500 K; the signals are tiny but neither 0 nor NaN.
    const double cool = coolest_black_body;
    const std::vector<double> signals = photometry.signals(cool);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        CHECK(std::isfinite(signals[channel]));
        CHECK(signals[channel] > 0.0);
    }
    // Each channel: Wien's law integrated by Simpson's rule on 0.001 nm.
    for (std::size_t channel = 0; channel < 3; ++channel) {
        const double lower = 600.0 - 100.0 * static_cast<double>(channel);
        const auto wien = [&](double w) {
            return first_radiation_constant_nm / std::pow(w, 5.0) *
                   std::exp(-second_radiation_constant_nm / (w * cool));
        };
        const std::size_t steps = 100000;
        const double h = 100.0 / static_cast<double>(steps);
        double sum = wien(lower) + wien(lower + 100.0);
        for (std::size_t s = 1; s < steps; ++s) {
            sum += (s % 2 == 1 ? 4.0 : 2.0) * wien(lower + h * static_cast<double>(s));
        }
        CHECK(signals[channel] == Catch::Approx(sum * h / 3.0).epsilon(1e-8));
    }
    // Cooler black bodies are redder, without end.
    CHECK(signals[0] / signals[1] > photometry.signals(1000.0)[0] / photometry.signals(1000.0)[1]);

    CHECK_THROWS_AS(photometry.signals(400.0), ParameterError);
    CHECK_THROWS_AS(photometry.signals(2e6), ParameterError);
    CHECK_THROWS_AS(photometry.relative_signals(5000.0), CurveError);
}

TEST_CASE("Black bodies relative to a white reference") {
    const BlackBodyPhotometry photometry(ideal_channels(), flat_quantum_efficiency(),
                                         Detector::photon_counting, black_body(5800.0));
    const std::vector<double> relative = photometry.relative_signals(5800.0);
    // The reference is the black body of 5800 K itself, up to its curve's own sampling.
    CHECK(relative[0] / relative[1] == Catch::Approx(1.0).epsilon(1e-4));
    CHECK(relative[2] / relative[1] == Catch::Approx(1.0).epsilon(1e-4));
    CHECK(photometry.white_signals().size() == 3);
    const BlackBodyPhotometry limited(ideal_channels(), flat_quantum_efficiency(),
                                      Detector::photon_counting, black_body(5800.0), 450.0, 650.0);
    const auto ratios = limited.relative_signals(5800.0);
    CHECK(ratios[0] / ratios[1] == Catch::Approx(1.0).epsilon(1e-4));
    CHECK(ratios[2] / ratios[1] == Catch::Approx(1.0).epsilon(1e-4));
    CHECK_THROWS_AS(BlackBodyPhotometry({}, flat_quantum_efficiency()), CurveError);
    CHECK_THROWS_AS(BlackBodyPhotometry(ideal_channels(), flat_quantum_efficiency(),
                                        Detector::photon_counting, Curve(), 1100.0, 1200.0),
                    CurveError);
}

TEST_CASE("The temperature of a ratio and back, from 2500 to 40000 K") {
    const Curve sensor = sloped_sensor();
    const BlackBodyPhotometry photometry(ideal_channels(), sensor, Detector::photon_counting,
                                         *find_curve("sun_measured"));
    for (const SignalScale scale : {SignalScale::absolute, SignalScale::relative_to_white}) {
        // Blue over red rises with the temperature, red over blue falls.
        for (const auto& [numerator, denominator] :
             std::vector<std::array<std::size_t, 2>>{{2, 0}, {0, 2}, {0, 1}, {2, 1}}) {
            const RatioTemperature thermometer(photometry, numerator, denominator, scale);
            for (double t = 2500.0; t <= 40000.0 * 1.0001; t *= 1.05) {
                const double ratio = thermometer.ratio(t);
                const TemperatureEstimate estimate = thermometer.temperature(ratio, 0.0);
                INFO("ratio " << numerator << "/" << denominator << " at " << t << " K");
                // The bisection stops at 1e-12 in ln T; the ratio there is exact.
                CHECK(estimate.temperature == Catch::Approx(t).epsilon(1e-9));
                CHECK(estimate.range == ColourRange::inside);
                CHECK(estimate.variance == 0.0);
                // The slope against a central difference of the ratio.
                const double h = 1e-4;
                const double numeric = (std::log(thermometer.ratio(t * std::exp(h))) -
                                        std::log(thermometer.ratio(t * std::exp(-h)))) /
                                       (2.0 * h);
                CHECK(estimate.log_slope == Catch::Approx(numeric).epsilon(1e-6));
            }
        }
    }
    // The variance: a ratio known to 1 % (standard deviation) gives the temperature to
    // 1 % / |d ln r / d ln T|, as a ratio 1 % off shows.
    const RatioTemperature thermometer(photometry, 2, 0);
    const double t = 6000.0;
    const double ratio = thermometer.ratio(t);
    const TemperatureEstimate estimate = thermometer.temperature(ratio, 1e-4 * ratio * ratio);
    const double spread = std::sqrt(estimate.variance);
    const double shifted = thermometer.temperature(ratio * std::exp(0.01)).temperature;
    CHECK(spread == Catch::Approx(shifted - t).epsilon(0.01));
    CHECK(spread == Catch::Approx(t * 0.01 / std::abs(estimate.log_slope)).epsilon(1e-12));
}

TEST_CASE("A ratio beyond black bodies is held at the end of the range") {
    const BlackBodyPhotometry photometry(ideal_channels(), flat_quantum_efficiency());
    const RatioTemperature thermometer(photometry, 2, 0);
    CHECK(thermometer.hot_ratio() > thermometer.cool_ratio());
    const TemperatureEstimate hot = thermometer.temperature(thermometer.hot_ratio() * 2.0);
    CHECK(hot.temperature == Catch::Approx(highest_ratio_temperature));
    CHECK(hot.range == ColourRange::bluer);
    const TemperatureEstimate cool = thermometer.temperature(thermometer.cool_ratio() / 2.0);
    CHECK(cool.temperature == Catch::Approx(lowest_ratio_temperature));
    CHECK(cool.range == ColourRange::redder);
    CHECK_THROWS_AS(thermometer.temperature(0.0), ParameterError);
    CHECK_THROWS_AS(thermometer.temperature(1.0, -1.0), ParameterError);
    // Two channels that see the same light.
    const BlackBodyPhotometry twins({ChannelResponse{"a", {*find_curve("ideal_green")}},
                                     ChannelResponse{"b", {*find_curve("ideal_green")}}},
                                    flat_quantum_efficiency());
    CHECK_THROWS_AS(RatioTemperature(twins, 0, 1), CurveError);
    CHECK_THROWS_AS(RatioTemperature(photometry, 0, 0), ParameterError);
    CHECK_THROWS_AS(RatioTemperature(photometry, 0, 3), ParameterError);
    CHECK_THROWS_AS(RatioTemperature(photometry, 0, 1, SignalScale::relative_to_white), CurveError);
}

TEST_CASE("A local colour-temperature table preserves both directions and logarithmic slopes") {
    const auto table = TemperatureScale::parse(
        "# synthetic test\nBP-RP,Teff\r\n-0.12,10700\n0.4,8000\n1.4,5000\n4.86,2570\n");
    REQUIRE(table.size() == 4);
    CHECK(table.temperature(0.4).temperature == Catch::Approx(8000.0));
    const auto midway = table.temperature(0.9);
    CHECK(midway.temperature == Catch::Approx(std::sqrt(8000.0 * 5000.0)));
    CHECK(midway.slope == Catch::Approx(midway.temperature * std::log(5000.0 / 8000.0)));
    CHECK(table.colour(midway.temperature) == Catch::Approx(0.9));
    CHECK(TemperatureScale::parse(table.text()).text() == table.text());
    for (const auto* invalid :
         {"", "0 8800\n", "-0.12 10700\n0 7000\n0 6800\n4.86 2570\n",
          "-0.12 10700\n1 4300\n2 4400\n4.86 2570\n", "-0.12 10700\n1 NaN\n4.86 2570\n",
          "-0.12,10700,1\n4.86,2570\n", "-0.12 10700\n4.86 2800\n", "#SpT Teff Bp-Rp\n"}) {
        CHECK_THROWS_AS(TemperatureScale::parse(invalid), CurveError);
    }
}

TEST_CASE("The colour-temperature reader recognises a full dwarf sequence by its columns") {
    std::string input = "#SpT Teff a b c d e f g h i Bp-Rp other\n"
                        "B8V ...\nB9V 10700 a b c d e f g h i -0.12 ...\n";
    for (int i = 0; i < 58; ++i) {
        input += "Test " + std::to_string(9900 - i * 120) + " a b c d e f g h i " +
                 std::to_string(i * 0.08) + " ...\n";
    }
    CHECK_THROWS_AS(TemperatureScale::parse(input), CurveError);
    input += "M8V 2570 a b c d e f g h i 4.86 ...\nM9V ...\nNotes\n";
    const auto table = TemperatureScale::parse(input);
    REQUIRE(table.size() == 60);
    CHECK(table.temperature(0.0).temperature == Catch::Approx(9900.0));
    CHECK(table.colour(9780.0) == Catch::Approx(0.08));
}

TEST_CASE("The default colour-temperature relation is monotone and has a consistent slope") {
    const TemperatureScale formula;
    for (double x : {0.6, 1.0, 1.5, 2.75, 3.99}) {
        const double reference = 9453.14 - 6859.40 * x + 3542.16 * x * x -
                                 1053.09 * std::pow(x, 3) + 165.635 * std::pow(x, 4) -
                                 10.5672 * std::pow(x, 5);
        CHECK(formula.temperature(x).temperature == Catch::Approx(reference).margin(1e-8));
    }
    CHECK(formula.temperature(bluest_bp_rp).temperature ==
          Catch::Approx(hottest_bp_rp_temperature));
    CHECK(formula.temperature(reddest_bp_rp).temperature ==
          Catch::Approx(coolest_bp_rp_temperature));
    for (double x : {-0.1, 0.0, 0.5, 0.7, 1.8, 3.9, 4.0, 4.5, 4.85}) {
        const double h = 1e-6;
        const double slope =
            (formula.temperature(x + h).temperature - formula.temperature(x - h).temperature) /
            (2 * h);
        CHECK(formula.temperature(x).slope < 0);
        CHECK(formula.temperature(x).slope == Catch::Approx(slope).margin(0.01));
    }
    // Held at the ends, and said so.
    const ColourTemperature blue = temperature_from_bp_rp(-0.4);
    CHECK(blue.temperature == hottest_bp_rp_temperature);
    CHECK(blue.range == ColourRange::bluer);
    CHECK(blue.slope == 0.0);
    const ColourTemperature red = temperature_from_bp_rp(6.0);
    CHECK(red.temperature == coolest_bp_rp_temperature);
    CHECK(red.range == ColourRange::redder);
    CHECK(bp_rp_from_temperature(30000.0) == bluest_bp_rp);
    CHECK(bp_rp_from_temperature(1500.0) == reddest_bp_rp);
    // Monotonic through the whole range, and the inverse there and back.
    double previous = temperature_from_bp_rp(bluest_bp_rp).temperature;
    for (double colour = bluest_bp_rp + 0.01; colour <= reddest_bp_rp; colour += 0.01) {
        const double t = temperature_from_bp_rp(colour).temperature;
        CHECK(t < previous);
        CHECK(bp_rp_from_temperature(t) == Catch::Approx(colour).margin(1e-9));
        previous = t;
    }
    CHECK_THROWS_AS(temperature_from_bp_rp(std::nan("")), ParameterError);
    CHECK_THROWS_AS(bp_rp_from_temperature(0.0), ParameterError);
}

TEST_CASE("BP and RP checked against G") {
    // The expected excess of Riello et al. (2021), table 2, at BP - RP = 1:
    // 1.162004 + 0.011464 + 0.049255 - 0.005879.
    const std::array<double, 2> sun_like = consistent_bp_rp(12.0, 1.0);
    CHECK(sun_like[0] - sun_like[1] == Catch::Approx(1.0).margin(1e-12));
    const BpRpExcess check = bp_rp_excess(12.0, sun_like[0], sun_like[1]);
    CHECK(check.excess == Catch::Approx(1.216844).epsilon(1e-12));
    CHECK(check.corrected == Catch::Approx(0.0).margin(1e-12));
    CHECK(check.reliable);
    // sigma(G) of section 9.4.
    CHECK(check.sigma ==
          Catch::Approx(0.0059898 + 8.817481e-12 * std::pow(12.0, 7.618399)).epsilon(1e-12));
    // All three pieces of f, through their ends.
    for (const double colour : {-0.5, 0.49, 0.5, 2.0, 3.99, 4.0, 6.0}) {
        const std::array<double, 2> m = consistent_bp_rp(14.0, colour);
        CHECK(bp_rp_excess(14.0, m[0], m[1]).corrected == Catch::Approx(0.0).margin(1e-12));
    }
    // A neighbour in the window of BP and RP: 10 % more light in both is 0.12 in C, far more
    // than 3 sigma.
    const double brighter = 2.5 * std::log10(1.1);
    const BpRpExcess blended = bp_rp_excess(12.0, sun_like[0] - brighter, sun_like[1] - brighter);
    CHECK(blended.corrected == Catch::Approx(0.1 * 1.216844).epsilon(1e-9));
    CHECK_FALSE(blended.reliable);
    // Brighter than G = 4 the check is left out; missing magnitudes are not to be trusted.
    const std::array<double, 2> bright = consistent_bp_rp(3.5, 1.0);
    CHECK(bp_rp_excess(3.5, bright[0] - 0.2, bright[1] - 0.2).reliable);
    const BpRpExcess missing = bp_rp_excess(12.0, std::nan(""), 11.0);
    CHECK_FALSE(missing.reliable);
    CHECK(std::isnan(missing.corrected));
}

TEST_CASE("The field's relation from made-up stars") {
    // Differences that follow a parabola in BP - RP, with a little scatter and some stars far
    // off (blends the check of BP and RP missed).
    const auto truth = [](double colour) {
        return std::array<double, 2>{0.02 - 0.03 * (colour - 1.0) +
                                         0.015 * (colour - 1.0) * (colour - 1.0),
                                     -0.05 + 0.04 * (colour - 1.0)};
    };
    std::vector<ColourRelationStar> stars;
    for (std::size_t i = 0; i < 120; ++i) {
        const double colour = 0.2 + 2.4 * static_cast<double>(i) / 119.0;
        const std::array<double, 2> d = truth(colour);
        // A fixed pattern of +-0.005 as scatter.
        const double wobble = 0.005 * std::sin(static_cast<double>(i) * 2.3999632297);
        ColourRelationStar star{colour, {d[0] + wobble, d[1] - wobble}};
        if (i % 17 == 3) {
            star.difference[0] += 0.4;
            star.difference[1] -= 0.3;
        }
        stars.push_back(star);
    }
    const ColourRelation relation = fit_colour_relation(stars);
    REQUIRE(relation.fitted);
    CHECK(relation.degree == 2);
    CHECK(relation.stars == 120);
    CHECK(relation.used == 120 - 7);
    for (double colour = 0.3; colour < 2.5; colour += 0.1) {
        CHECK(relation.difference(0, colour) == Catch::Approx(truth(colour)[0]).margin(0.003));
        CHECK(relation.difference(1, colour) == Catch::Approx(truth(colour)[1]).margin(0.003));
    }
    CHECK(relation.scatter[0] < 0.006);
    CHECK(relation.black_body_scatter[0] > relation.scatter[0]);
    // Held at the ends of the stars' colours.
    CHECK(relation.difference(0, 5.0) == relation.difference(0, relation.highest));
    CHECK(relation.difference(1, -1.0) == relation.difference(1, relation.lowest));

    // The order of the stars does not matter.
    std::vector<ColourRelationStar> reversed(stars.rbegin(), stars.rend());
    const ColourRelation again = fit_colour_relation(reversed);
    CHECK(again.coefficients == relation.coefficients);
    CHECK(again.scatter == relation.scatter);

    // A narrow range of colours gives a line, a narrower one an offset.
    std::vector<ColourRelationStar> narrow;
    for (std::size_t i = 0; i < 30; ++i) {
        const double colour = 0.8 + 0.4 * static_cast<double>(i) / 29.0;
        narrow.push_back({colour, {truth(colour)[0], truth(colour)[1]}});
    }
    CHECK(fit_colour_relation(narrow).degree == 1);
    for (ColourRelationStar& star : narrow) {
        star.bp_rp = 0.9 + (star.bp_rp - 0.8) * 0.25;
    }
    CHECK(fit_colour_relation(narrow).degree == 0);

    // Too few stars: no relation, and why.
    const std::vector<ColourRelationStar> few(stars.begin(), stars.begin() + 19);
    const ColourRelation none = fit_colour_relation(few);
    CHECK_FALSE(none.fitted);
    CHECK_FALSE(none.reason.empty());
    CHECK(none.difference(0, 1.0) == 0.0);
    CHECK(none.black_body_scatter.size() == 2);
    CHECK_FALSE(fit_colour_relation({}).fitted);
    const std::vector<ColourRelationStar> broken{{std::nan(""), {0.0, 0.0}}};
    CHECK_THROWS_AS(fit_colour_relation(broken), ParameterError);
}
