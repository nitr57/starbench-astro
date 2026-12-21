// SPDX-License-Identifier: GPL-3.0-or-later

// The spectrophotometric colour calibration with synthetic data: the fit on arrays (exact
// without noise, within its tolerance with noise and outliers, refusals), the photometry of
// stars at given positions (fluxes, saturation, neighbours, edges), and the whole calibration of
// images of black-body stars rendered with known channel gains through ideal and overlapping
// filters, with noise, outliers and saturated stars, which must give those gains back; and the
// same results with any number of threads.
//
// Noise comes from the tests' own generator: splitmix64 (S. Vigna, a fixed public-domain
// sequence) turned into Gaussian deviates by the Box-Muller transform.

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/spectral_calibration.h>
#include <starbench/spectral_curves.h>
#include <starbench/star_photometry.h>
#include <starbench/synthetic_photometry.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

using starbench::CameraResponse;
using starbench::ColourFitOptions;
using starbench::ColourFitResult;
using starbench::ColourFitStar;
using starbench::Curve;
using starbench::CurveInfo;
using starbench::CurveKind;
using starbench::CurvePoint;
using starbench::Image;
using starbench::SpectralColourReport;
using starbench::SpectralStar;
using starbench::StarPhotometryResult;
using starbench::StarPosition;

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

/// F_lambda of a black body on a grid, times a scale.
std::vector<double> black_body_fluxes(const starbench::SpectrumGrid& grid, double temperature,
                                      double scale) {
    const double c2 = 6.62607015e-34 * 299792458.0 / 1.380649e-23 * 1e9;
    std::vector<double> fluxes;
    for (const double w : grid) {
        fluxes.push_back(scale * std::pow(w / 500.0, -5.0) / std::expm1(c2 / (w * temperature)));
    }
    return fluxes;
}

/// A filter with a Gaussian profile, every 5 nm, cut where it falls below 1e-4.
Curve gaussian_filter(const std::string& identifier, double centre, double width) {
    std::vector<CurvePoint> points;
    for (double w = 340.0; w <= 900.0; w += 5.0) {
        const double t = std::exp(-0.5 * (w - centre) * (w - centre) / (width * width));
        points.push_back({w, t < 1e-4 ? 0.0 : 0.95 * t});
    }
    return Curve(CurveInfo{.identifier = identifier,
                           .name = identifier,
                           .kind = CurveKind::filter,
                           .source = "test"},
                 points);
}

CameraResponse ideal_camera() {
    CameraResponse camera;
    camera.channels = {starbench::ChannelResponse{"red", {*starbench::find_curve("ideal_red")}},
                       starbench::ChannelResponse{"green", {*starbench::find_curve("ideal_green")}},
                       starbench::ChannelResponse{"blue", {*starbench::find_curve("ideal_blue")}}};
    camera.sensor = starbench::flat_quantum_efficiency();
    return camera;
}

/// A colour sensor whose channels overlap, with a sensor curve of its own.
CameraResponse overlapping_camera() {
    CameraResponse camera;
    camera.channels = {starbench::ChannelResponse{"red", {gaussian_filter("r", 610.0, 45.0)}},
                       starbench::ChannelResponse{"green", {gaussian_filter("g", 535.0, 40.0)}},
                       starbench::ChannelResponse{"blue", {gaussian_filter("b", 465.0, 35.0)}}};
    camera.sensor =
        Curve(CurveInfo{.identifier = "qe", .name = "qe", .kind = CurveKind::sensor, .source = ""},
              {{340.0, 0.3}, {550.0, 0.8}, {1000.0, 0.2}});
    return camera;
}

/// One rendered star.
struct Truth {
    double x = 0.0;
    double y = 0.0;
    double temperature = 0.0;
    /// The temperature of the spectrum given to the calibration (another for a wrong match).
    double given_temperature = 0.0;
    std::array<double, 3> flux{};
};

struct Scene {
    Image image;
    std::vector<Truth> stars;
};

struct SceneSettings {
    std::size_t size = 512;
    std::size_t grid = 11;
    double fwhm = 3.2;
    std::array<double, 3> gains{0.7, 1.0, 0.55};
    std::array<double, 3> sky{0.02, 0.03, 0.015};
    double noise = 0.0005;
    std::uint64_t seed = 7;
    /// Every n-th star is given the spectrum of a very different star (0: none).
    std::size_t wrong_every = 0;
    /// Every n-th star is made bright enough to clip at 1 (0: none).
    std::size_t saturated_every = 0;
};

starbench::SyntheticPhotometry photometry_of(const CameraResponse& camera) {
    return {starbench::gaia_xp_wavelengths(),
            {camera.channels.begin(), camera.channels.end()},
            camera.sensor,
            camera.detector};
}

/// The fluxes of a black-body star through the camera's curves with the channel gains, green
/// as given.
std::array<double, 3> star_fluxes(const starbench::SyntheticPhotometry& photometry,
                                  double temperature, double green,
                                  const std::array<double, 3>& gains) {
    const std::vector<double> signals =
        photometry.signals(black_body_fluxes(starbench::gaia_xp_wavelengths(), temperature, 1.0));
    std::array<double, 3> flux{};
    for (std::size_t c = 0; c < 3; ++c) {
        flux[c] = green * gains[c] * signals[c] / (gains[1] * signals[1]);
    }
    return flux;
}

/// Black-body stars on a jittered grid.
std::vector<Truth> make_stars(const CameraResponse& camera, const SceneSettings& settings) {
    const starbench::SyntheticPhotometry photometry = photometry_of(camera);
    Deviates deviates(settings.seed);
    std::vector<Truth> stars;
    const double spacing = static_cast<double>(settings.size) / static_cast<double>(settings.grid);
    std::size_t count = 0;
    for (std::size_t row = 0; row < settings.grid; ++row) {
        for (std::size_t column = 0; column < settings.grid; ++column) {
            ++count;
            Truth star;
            star.x =
                (static_cast<double>(column) + 0.5 + 0.3 * (deviates.uniform() - 0.5)) * spacing;
            star.y = (static_cast<double>(row) + 0.5 + 0.3 * (deviates.uniform() - 0.5)) * spacing;
            star.temperature = 3200.0 * std::pow(12000.0 / 3200.0, deviates.uniform());
            star.given_temperature = star.temperature;
            if (settings.wrong_every != 0 && count % settings.wrong_every == 0) {
                star.given_temperature = star.temperature < 5500.0 ? 11000.0 : 3300.0;
            }
            double green = 0.4 * std::pow(20.0, deviates.uniform());
            if (settings.saturated_every != 0 && count % settings.saturated_every == 0) {
                green = 60.0;
            }
            star.flux = star_fluxes(photometry, star.temperature, green, settings.gains);
            stars.push_back(star);
        }
    }
    return stars;
}

/// The stars as Gaussians integrated over each pixel, on the sky of each channel, with noise,
/// clipped at 1.
Image draw(const std::vector<Truth>& stars, const SceneSettings& settings) {
    Deviates deviates(settings.seed + 1000);
    Image image(settings.size, settings.size, 3);
    const double sigma = settings.fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
    const double scale = 1.0 / (sigma * std::sqrt(2.0));
    const auto size = static_cast<std::ptrdiff_t>(settings.size);
    const auto share = [&](std::ptrdiff_t pixel, double centre) {
        return 0.5 * (std::erf((static_cast<double>(pixel) + 1.0 - centre) * scale) -
                      std::erf((static_cast<double>(pixel) - centre) * scale));
    };
    for (std::size_t c = 0; c < 3; ++c) {
        const std::span<float> plane = image.plane(c);
        std::vector<double> values(plane.size(), settings.sky[c]);
        for (const Truth& star : stars) {
            const auto cx = static_cast<std::ptrdiff_t>(star.x);
            const auto cy = static_cast<std::ptrdiff_t>(star.y);
            for (std::ptrdiff_t py = std::max<std::ptrdiff_t>(0, cy - 12);
                 py <= std::min<std::ptrdiff_t>(size - 1, cy + 12); ++py) {
                const double gy = share(py, star.y);
                for (std::ptrdiff_t px = std::max<std::ptrdiff_t>(0, cx - 12);
                     px <= std::min<std::ptrdiff_t>(size - 1, cx + 12); ++px) {
                    values[static_cast<std::size_t>(py * size + px)] +=
                        star.flux[c] * share(px, star.x) * gy;
                }
            }
        }
        for (std::size_t i = 0; i < values.size(); ++i) {
            plane[i] =
                static_cast<float>(std::min(values[i] + settings.noise * deviates.gaussian(), 1.0));
        }
    }
    return image;
}

Scene render(const CameraResponse& camera, const SceneSettings& settings) {
    Scene scene;
    scene.stars = make_stars(camera, settings);
    scene.image = draw(scene.stars, settings);
    return scene;
}

std::vector<SpectralStar> spectral_stars(const Scene& scene, double scale = 1e-3) {
    const starbench::SpectrumGrid grid = starbench::gaia_xp_wavelengths();
    std::vector<SpectralStar> stars;
    for (const Truth& truth : scene.stars) {
        stars.push_back(
            {{truth.x, truth.y}, black_body_fluxes(grid, truth.given_temperature, scale)});
    }
    return stars;
}

/// The factors that make the white reference neutral, green 1, from the true gains.
std::array<double, 3> true_factors(const CameraResponse& camera, const Curve& white,
                                   const std::array<double, 3>& gains) {
    const std::vector<double> w = photometry_of(camera).curve_signals(white);
    return {gains[1] * w[1] / (gains[0] * w[0]), 1.0, gains[1] * w[1] / (gains[2] * w[2])};
}

/// Stars for the fit: expected signals of black bodies, measured ones with gains, noise and
/// outliers.
std::vector<ColourFitStar> fit_stars(std::size_t count, const std::array<double, 3>& gains,
                                     double noise, std::size_t outlier_every, std::uint64_t seed) {
    const CameraResponse camera = overlapping_camera();
    const starbench::SyntheticPhotometry photometry(
        starbench::gaia_xp_wavelengths(), {camera.channels.begin(), camera.channels.end()},
        camera.sensor);
    Deviates deviates(seed);
    std::vector<ColourFitStar> stars;
    for (std::size_t i = 0; i < count; ++i) {
        const double temperature = 3200.0 * std::pow(12000.0 / 3200.0, deviates.uniform());
        const std::vector<double> signals = photometry.signals(
            black_body_fluxes(starbench::gaia_xp_wavelengths(), temperature, 1.0));
        ColourFitStar star;
        for (std::size_t c = 0; c < 3; ++c) {
            star.expected[c] = signals[c];
            star.measured[c] = 1000.0 * gains[c] * signals[c] * (1.0 + noise * deviates.gaussian());
            star.uncertainty[c] = noise * star.measured[c];
        }
        if (outlier_every != 0 && i % outlier_every == 0) {
            star.measured[deviates.uniform() < 0.5 ? 0 : 2] *= 1.6;
        }
        stars.push_back(star);
    }
    return stars;
}

void check_factors(const std::array<double, 3>& factors, const std::array<double, 3>& truth,
                   double tolerance) {
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(factors[c] == Catch::Approx(truth[c]).epsilon(tolerance));
    }
}

} // namespace

TEST_CASE("The fit gives the gains back exactly without noise", "[spectral_calibration]") {
    const std::array<double, 3> gains{0.8, 1.0, 0.6};
    const std::vector<ColourFitStar> stars = fit_stars(40, gains, 0.0, 0, 1);
    const Curve white = *starbench::find_curve("black_body_5772");
    const std::array<double, 3> truth = true_factors(overlapping_camera(), white, gains);
    const CameraResponse camera = overlapping_camera();
    const starbench::SyntheticPhotometry photometry(
        starbench::gaia_xp_wavelengths(), {camera.channels.begin(), camera.channels.end()},
        camera.sensor);
    const std::vector<double> w = photometry.curve_signals(white);
    const ColourFitResult fit = starbench::fit_colour(stars, {w[0], w[1], w[2]});
    // The full response is inside the grid. The original, unrestricted integral gives
    // exactly the same factors.
    std::array<double, 3> limited{};
    for (std::size_t c = 0; c < 3; ++c) {
        limited[c] =
            starbench::synthetic_signal(white, camera.channels[c], camera.sensor, camera.detector,
                                        photometry.grid().front(), photometry.grid().back());
    }
    CHECK(fit.factors == starbench::fit_colour(stars, limited).factors);
    REQUIRE(!fit.refusal);
    check_factors(fit.factors, truth, 1e-9);
    CHECK(fit.lines[0].slope == Catch::Approx(1.0).epsilon(1e-9));
    CHECK(fit.lines[1].slope == Catch::Approx(1.0).epsilon(1e-9));
    CHECK(fit.used == 40);
    CHECK(fit.rejected == 0);

    // The largest factor 1 instead of green.
    ColourFitOptions largest;
    largest.normalisation = starbench::FactorNormalisation::largest;
    const ColourFitResult other = starbench::fit_colour(stars, {w[0], w[1], w[2]}, largest);
    const double top = std::max({truth[0], truth[1], truth[2]});
    check_factors(other.factors, {truth[0] / top, truth[1] / top, truth[2] / top}, 1e-9);

    // The scale of the expected signals and of the white reference does not matter.
    std::vector<ColourFitStar> scaled = stars;
    for (ColourFitStar& star : scaled) {
        for (double& value : star.expected) {
            value *= 3e-17;
        }
    }
    const ColourFitResult same =
        starbench::fit_colour(scaled, {w[0] * 1e5, w[1] * 1e5, w[2] * 1e5});
    check_factors(same.factors, fit.factors, 1e-12);
}

TEST_CASE("The fit stands noise and outliers", "[spectral_calibration]") {
    const std::array<double, 3> gains{1.3, 1.0, 0.45};
    const CameraResponse camera = overlapping_camera();
    const Curve white = *starbench::find_curve("flat_energy");
    const std::array<double, 3> truth = true_factors(camera, white, gains);
    const starbench::SyntheticPhotometry photometry(
        starbench::gaia_xp_wavelengths(), {camera.channels.begin(), camera.channels.end()},
        camera.sensor);
    const std::vector<double> w = photometry.curve_signals(white);

    // 2 % noise per flux, every eighth star an outlier: within 0.5 %.
    const std::vector<ColourFitStar> stars = fit_stars(200, gains, 0.02, 8, 2);
    const ColourFitResult fit = starbench::fit_colour(stars, {w[0], w[1], w[2]});
    REQUIRE(!fit.refusal);
    check_factors(fit.factors, truth, 0.005);
    CHECK(fit.rejected >= 20);
    CHECK(fit.rejected <= 30);
    for (std::size_t i = 0; i < stars.size(); i += 8) {
        CHECK(!(fit.stars[i].used[0] && fit.stars[i].used[1]));
    }
    CHECK(fit.lines[0].scatter == Catch::Approx(0.02 * std::sqrt(2.0)).epsilon(0.25));
    CHECK(fit.factor_errors[0] < 0.005);

    // The same with the slope fixed at 1.
    ColourFitOptions fixed;
    fixed.free_slope = false;
    const ColourFitResult fixed_fit = starbench::fit_colour(stars, {w[0], w[1], w[2]}, fixed);
    REQUIRE(!fixed_fit.refusal);
    check_factors(fixed_fit.factors, truth, 0.005);
    CHECK(fixed_fit.lines[0].slope == 1.0);

    // Without uncertainties the scatter of the stars sets the weights.
    std::vector<ColourFitStar> unknown = stars;
    for (ColourFitStar& star : unknown) {
        star.uncertainty = {0.0, 0.0, 0.0};
    }
    const ColourFitResult unweighted = starbench::fit_colour(unknown, {w[0], w[1], w[2]});
    REQUIRE(!unweighted.refusal);
    check_factors(unweighted.factors, truth, 0.005);
}

TEST_CASE("The fit refuses hopeless cases with a reason", "[spectral_calibration]") {
    const std::array<double, 3> gains{1.0, 1.0, 1.0};
    const std::array<double, 3> white{1.0, 1.0, 1.0};

    const ColourFitResult few = starbench::fit_colour(fit_stars(6, gains, 0.01, 0, 3), white);
    REQUIRE(few.refusal);
    CHECK(few.refusal->find("at least 10") != std::string::npos);

    // Most stars disagree: seven of every ten have a red flux off by 30 to 90 %.
    std::vector<ColourFitStar> disagreeing = fit_stars(60, gains, 0.0, 0, 4);
    for (std::size_t i = 0; i < disagreeing.size(); ++i) {
        if (i % 10 < 7) {
            disagreeing[i].measured[0] *= 1.3 + 0.1 * static_cast<double>(i % 7);
        }
    }
    const ColourFitResult most = starbench::fit_colour(disagreeing, white);
    REQUIRE(most.refusal);

    // Too noisy for 5 %.
    const ColourFitResult noisy = starbench::fit_colour(fit_stars(12, gains, 0.4, 0, 5), white);
    REQUIRE(noisy.refusal);

    // A slope far from 1: the measured colours are the square of the expected ones.
    std::vector<ColourFitStar> squared = fit_stars(50, gains, 0.0, 0, 6);
    for (ColourFitStar& star : squared) {
        for (std::size_t c = 0; c < 3; ++c) {
            star.measured[c] = star.expected[c] * star.expected[c] / star.expected[1];
        }
    }
    const ColourFitResult slope = starbench::fit_colour(squared, white);
    REQUIRE(slope.refusal);
    CHECK(slope.refusal->find("slope") != std::string::npos);

    // Stars without a usable measurement do not count.
    std::vector<ColourFitStar> negative = fit_stars(12, gains, 0.0, 0, 7);
    negative[0].measured[1] = -1.0;
    negative[1].expected[2] = 0.0;
    const ColourFitResult unusable = starbench::fit_colour(negative, white);
    CHECK(unusable.unusable == 2);
    CHECK(!unusable.stars[0].usable);

    ColourFitOptions bad;
    bad.rejection = 1.0;
    CHECK_THROWS_AS(starbench::fit_colour(negative, white, bad), starbench::ParameterError);
    CHECK_THROWS_AS(starbench::fit_colour(negative, {0.0, 1.0, 1.0}), starbench::ParameterError);
}

TEST_CASE("Stars are measured at given positions in every channel", "[spectral_calibration]") {
    SceneSettings settings;
    settings.grid = 6;
    settings.size = 256;
    settings.saturated_every = 5;
    const CameraResponse camera = ideal_camera();
    std::vector<Truth> stars = make_stars(camera, settings);
    const std::size_t grid_stars = stars.size();
    // A star at the edge, and a close pair between the stars of the grid.
    const starbench::SyntheticPhotometry photometry = photometry_of(camera);
    for (const std::array<double, 2> position :
         {std::array<double, 2>{3.0, 128.0}, {128.0, 128.0}, {135.0, 129.0}}) {
        Truth star;
        star.x = position[0];
        star.y = position[1];
        star.temperature = star.given_temperature = 5000.0;
        star.flux = star_fluxes(photometry, 5000.0, 3.0, settings.gains);
        stars.push_back(star);
    }
    const Image image = draw(stars, settings);

    std::vector<StarPosition> positions;
    for (const Truth& star : stars) {
        // Off by up to a pixel, as a projection of catalogue positions may be.
        positions.push_back({star.x + 0.7, star.y - 0.6});
    }
    positions.push_back({200.0, 2.0}); // nothing there
    const StarPhotometryResult result = starbench::measure_star_fluxes(image, positions);
    REQUIRE(result.stars.size() == positions.size());
    CHECK(result.fwhm == Catch::Approx(settings.fwhm).epsilon(0.05));
    CHECK(result.aperture_radius == Catch::Approx(2.0 * result.fwhm));
    std::size_t saturated = 0;
    for (std::size_t i = 0; i < grid_stars; ++i) {
        const Truth& truth = stars[i];
        const starbench::StarPhotometry& star = result.stars[i];
        REQUIRE(star.found);
        CHECK(std::hypot(star.x - truth.x, star.y - truth.y) < 0.1);
        CHECK(!star.blended);
        CHECK(!star.edge);
        if ((i + 1) % 5 == 0) {
            CHECK(star.saturated);
            CHECK(!star.usable());
            ++saturated;
            continue;
        }
        CHECK(star.usable());
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(star.background[c] == Catch::Approx(settings.sky[c]).epsilon(0.01));
            CHECK(std::abs(star.flux[c] - truth.flux[c]) <
                  4.0 * star.uncertainty[c] + 1e-3 * truth.flux[c]);
            CHECK(star.signal_to_noise[c] > 10.0);
        }
    }
    CHECK(saturated > 0);
    CHECK(result.stars[grid_stars].edge);
    CHECK(result.stars[grid_stars + 1].blended);
    CHECK(result.stars[grid_stars + 2].blended);
    CHECK(!result.stars.back().found);
    CHECK(std::isnan(result.stars.back().flux[0]));
    CHECK(result.found + 1 == positions.size());

    // Two positions on one star, and a saturation level below the stars' tops.
    starbench::StarPhotometryOptions options;
    options.saturation_level = 0.04;
    const std::vector<StarPosition> twice{{stars[0].x, stars[0].y}, {stars[0].x + 1.0, stars[0].y}};
    const StarPhotometryResult shared = starbench::measure_star_fluxes(image, twice, options);
    CHECK(shared.stars[0].blended);
    CHECK(shared.stars[1].blended);
    CHECK(shared.stars[0].saturated);

    options = {};
    options.search_radius = 0.0;
    CHECK_THROWS_AS(starbench::measure_star_fluxes(image, twice, options),
                    starbench::ParameterError);
}

TEST_CASE("The calibration of an image gives its channel gains back", "[spectral_calibration]") {
    const Curve white = *starbench::find_curve("black_body_5772");
    for (const bool overlapping : {false, true}) {
        INFO((overlapping ? "overlapping filters" : "ideal filters"));
        const CameraResponse camera = overlapping ? overlapping_camera() : ideal_camera();
        SceneSettings settings;
        settings.wrong_every = 9;
        settings.saturated_every = 13;
        const Scene scene = render(camera, settings);
        const std::vector<SpectralStar> stars = spectral_stars(scene);
        const SpectralColourReport report = starbench::calibrate_colour_from_spectra(
            scene.image, starbench::gaia_xp_wavelengths(), stars, camera, white);
        REQUIRE(!report.fit.refusal);
        check_factors(report.fit.factors, true_factors(camera, white, settings.gains), 0.01);
        std::size_t saturated = 0;
        for (const std::string& reason : report.left_out) {
            saturated += reason == "saturated" ? 1U : 0U;
        }
        CHECK(saturated >= 8);
        CHECK(report.fit.rejected >= 9);
        CHECK(report.fit.used >= 80);
        for (std::size_t i = 8; i < stars.size(); i += 9) {
            const std::size_t index = report.fit_index[i];
            if (index != SIZE_MAX) {
                const starbench::ColourFitStarResult& star = report.fit.stars[index];
                CHECK(!(star.used[0] && star.used[1]));
            }
        }

        // The scale of the spectra does not matter.
        const SpectralColourReport scaled =
            starbench::calibrate_colour_from_spectra(scene.image, starbench::gaia_xp_wavelengths(),
                                                     spectral_stars(scene, 2e-19), camera, white);
        check_factors(scaled.fit.factors, report.fit.factors, 1e-9);
    }
}

TEST_CASE("A band beyond the spectra counts the same light for white", "[spectral_calibration]") {
    const auto camera = overlapping_camera();
    const Curve white = *starbench::find_curve("flat_energy");
    const Scene scene = render(camera, SceneSettings{});
    const starbench::SpectrumGrid grid{450.0, 550.0, 650.0};
    const auto report =
        starbench::calibrate_colour_from_spectra(scene.image, grid, {}, camera, white);
    const starbench::SyntheticPhotometry bands(
        grid, {camera.channels.begin(), camera.channels.end()}, camera.sensor);
    const auto signal = bands.signals(
        std::array{white.value_at(450.0), white.value_at(550.0), white.value_at(650.0)});
    CHECK(report.uncovered_share[2] > 0.1);
    CHECK(std::ranges::any_of(report.fit.warnings, [](const auto& text) {
        return text.find("outside 450 to 650 nm") != std::string::npos;
    }));
    for (std::size_t c = 0; c < 3; ++c) {
        CHECK(report.white_expected[c] == Catch::Approx(signal[c]).epsilon(1e-12));
    }
}

TEST_CASE("The calibration refuses an image with too few stars", "[spectral_calibration]") {
    const CameraResponse camera = ideal_camera();
    SceneSettings settings;
    settings.size = 192;
    settings.grid = 3;
    const Scene scene = render(camera, settings);
    const Curve white = *starbench::find_curve("black_body_5772");
    const SpectralColourReport report = starbench::calibrate_colour_from_spectra(
        scene.image, starbench::gaia_xp_wavelengths(), spectral_stars(scene), camera, white);
    REQUIRE(report.fit.refusal);
    CHECK(report.fit.refusal->find("at least 10") != std::string::npos);

    // A spectrum of the wrong length is an error; an empty one leaves the star out.
    std::vector<SpectralStar> stars = spectral_stars(scene);
    stars[0].fluxes.clear();
    const SpectralColourReport without = starbench::calibrate_colour_from_spectra(
        scene.image, starbench::gaia_xp_wavelengths(), stars, camera, white);
    CHECK(without.left_out[0] == "no spectrum");
    stars[0].fluxes.assign(5, 1.0);
    CHECK_THROWS_AS(starbench::calibrate_colour_from_spectra(
                        scene.image, starbench::gaia_xp_wavelengths(), stars, camera, white),
                    starbench::CurveError);
    const Image mono(16, 16, 1);
    CHECK_THROWS_AS(starbench::calibrate_colour_from_spectra(mono, starbench::gaia_xp_wavelengths(),
                                                             stars, camera, white),
                    starbench::ParameterError);
}

TEST_CASE("Narrowband channels make a flat continuum or the typical star neutral",
          "[spectral_calibration]") {
    CameraResponse camera;
    camera.channels = {
        starbench::ChannelResponse{"SII", {*starbench::find_curve("narrowband_sii_7nm")}},
        starbench::ChannelResponse{"H-alpha", {*starbench::find_curve("narrowband_ha_7nm")}},
        starbench::ChannelResponse{"OIII", {*starbench::find_curve("narrowband_oiii_7nm")}}};
    camera.sensor = starbench::flat_quantum_efficiency();
    SceneSettings settings;
    settings.gains = {2.0, 1.0, 0.8};
    const Scene scene = render(camera, settings);
    const Curve flat = *starbench::find_curve("flat_photons");
    const SpectralColourReport report = starbench::calibrate_colour_from_spectra(
        scene.image, starbench::gaia_xp_wavelengths(), spectral_stars(scene), camera, flat);
    REQUIRE(!report.fit.refusal);
    check_factors(report.fit.factors, true_factors(camera, flat, settings.gains), 0.01);

    starbench::SpectralColourOptions options;
    options.fit.white_point = starbench::WhitePoint::median_star;
    const SpectralColourReport typical =
        starbench::calibrate_colour_from_spectra(scene.image, starbench::gaia_xp_wavelengths(),
                                                 spectral_stars(scene), camera, Curve(), options);
    REQUIRE(!typical.fit.refusal);
    // The median star comes out neutral: its expected colour times the gain ratio times the
    // factor is 1.
    for (std::size_t colour = 0; colour < 2; ++colour) {
        const std::size_t c = colour == 0 ? 0 : 2;
        const double x = typical.fit.lines[colour].white_expected;
        CHECK(std::exp(x) * settings.gains[c] / settings.gains[1] * typical.fit.factors[c] ==
              Catch::Approx(1.0).epsilon(0.01));
    }
}

TEST_CASE("The calibration is the same with any number of threads", "[spectral_calibration]") {
    const CameraResponse camera = overlapping_camera();
    SceneSettings settings;
    settings.size = 320;
    settings.grid = 7;
    settings.wrong_every = 6;
    const Scene scene = render(camera, settings);
    const Curve white = *starbench::find_curve("black_body_6500");
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    starbench::ExecutionContext four;
    four.thread_limit = 4;
    const SpectralColourReport a =
        starbench::calibrate_colour_from_spectra(scene.image, starbench::gaia_xp_wavelengths(),
                                                 spectral_stars(scene), camera, white, {}, one);
    const SpectralColourReport b =
        starbench::calibrate_colour_from_spectra(scene.image, starbench::gaia_xp_wavelengths(),
                                                 spectral_stars(scene), camera, white, {}, four);
    CHECK(a.fit.factors == b.fit.factors);
    CHECK(a.fit.used == b.fit.used);
    for (std::size_t i = 0; i < a.photometry.stars.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            const double fa = a.photometry.stars[i].flux[c];
            const double fb = b.photometry.stars[i].flux[c];
            CHECK(((fa == fb) || (std::isnan(fa) && std::isnan(fb))));
        }
    }
}

TEST_CASE("Factors are applied with Colour Balance and Neutral Background",
          "[spectral_calibration]") {
    Image image(8, 8, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (float& sample : image.plane(c)) {
            sample = 0.1F * static_cast<float>(c + 1);
        }
    }
    image.at(3, 3, 0) = 0.5F;
    Image balanced = image;
    starbench::apply_colour_factors(balanced, {2.0, 1.0, 0.5}, false);
    CHECK(balanced.at(0, 0, 0) == Catch::Approx(0.2));
    CHECK(balanced.at(0, 0, 1) == Catch::Approx(0.2));
    CHECK(balanced.at(0, 0, 2) == Catch::Approx(0.15));
    CHECK(balanced.at(3, 3, 0) == Catch::Approx(1.0));
    Image neutral = image;
    starbench::apply_colour_factors(neutral, {2.0, 1.0, 0.5}, true);
    CHECK(neutral.at(0, 0, 0) == Catch::Approx(neutral.at(0, 0, 2)).epsilon(1e-6));
    CHECK(neutral.at(0, 0, 1) == Catch::Approx(neutral.at(0, 0, 2)).epsilon(1e-6));
    CHECK_THROWS_AS(starbench::apply_colour_factors(neutral, {200.0, 1.0, 1.0}, false),
                    starbench::ParameterError);
}
