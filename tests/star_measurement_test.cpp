// SPDX-License-Identifier: GPL-3.0-or-later

// measure_stars on synthetic fields (star_field_support.h): positions, widths, elongation and
// fluxes against the truth, hot pixels and cosmic ray hits left out, saturated stars, a gradient
// and NaN samples, the measurements of the image, independence of the number of threads, the
// measurement without the background level that the PSF signal takes, fits that would run wider
// than their windows, and broad stars fitted again in a larger window.

#include "star_field_support.h"
#include "star_psf_support.h"
#include "stars/star_fit.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/process.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

using starbench::MeasuredStar;
using starbench::StarMeasurement;
using starbench::test::FieldStar;
using starbench::test::FrameSettings;

namespace {

/// The measured star nearest to (x, y) within radius, if any.
std::optional<MeasuredStar> star_near(const StarMeasurement& measurement, double x, double y,
                                      double radius = 1.5) {
    std::optional<MeasuredStar> found;
    double best = radius;
    for (const MeasuredStar& star : measurement.stars) {
        const double d = std::hypot(star.x - x, star.y - y);
        if (d < best) {
            best = d;
            found = star;
        }
    }
    return found;
}

/// Stars of the field inside the frame by at least margin pixels, peak signal to noise ratio at
/// least snr.
std::vector<FieldStar> inner_stars(const std::vector<FieldStar>& stars,
                                   const FrameSettings& settings, double margin, double snr) {
    const double sigma = settings.fwhm / 2.3548;
    std::vector<FieldStar> inner;
    for (const FieldStar& star : stars) {
        const double peak = star.flux / (2.0 * 3.14159265358979 * sigma * sigma);
        if (star.x > margin && star.y > margin &&
            star.x < static_cast<double>(settings.width) - margin &&
            star.y < static_cast<double>(settings.height) - margin &&
            peak / settings.noise >= snr) {
            inner.push_back(star);
        }
    }
    return inner;
}

/// Whether another star lies within distance of a star of the field.
bool crowded(const std::vector<FieldStar>& stars, const FieldStar& star, double distance) {
    return std::any_of(stars.begin(), stars.end(), [&](const FieldStar& other) {
        const double d = std::hypot(other.x - star.x, other.y - star.y);
        return d > 0.0 && d < distance;
    });
}

/// A detection made by hand for detail::fit_star_candidate: the image as the brightness plane, a
/// pixel noise, and one region, a star, of the pixels within radius of the pixel (x, y), which
/// is its peak. A small radius stands for a region that the detection found only in part.
starbench::detail::StarCandidates hand_made_detection(const starbench::Image& image, double noise,
                                                      std::size_t x, std::size_t y, double radius) {
    starbench::detail::StarCandidates found;
    const std::size_t width = image.width();
    const std::size_t height = image.height();
    found.size = {width, height};
    found.pixel_noise = noise;
    found.brightness.assign(image.plane(0).begin(), image.plane(0).end());
    found.labels.assign(width * height, 0);
    found.parts.resize(2);
    std::size_t area = 0;
    for (std::size_t py = 0; py < height; ++py) {
        for (std::size_t px = 0; px < width; ++px) {
            if (std::hypot(static_cast<double>(px) - static_cast<double>(x),
                           static_cast<double>(py) - static_cast<double>(y)) <= radius) {
                found.labels[py * width + px] = 1;
                ++area;
            }
        }
    }
    found.parts[1].area = area;
    found.parts[1].star = true;
    found.parts[1].peak_index = y * width + x;
    return found;
}

/// Whether a measured star holds nothing, as a failed fit returns it.
bool empty_star(const MeasuredStar& star) {
    return star.x == 0.0 && star.y == 0.0 && star.flux == 0.0 && star.fwhm == 0.0 &&
           star.fwhm_major == 0.0 && star.fwhm_minor == 0.0 && star.background == 0.0 &&
           star.amplitude == 0.0 && star.angle == 0.0 && star.elongation == 1.0 &&
           star.eccentricity == 0.0 && star.hfd == 0.0 && star.beta == 0.0 &&
           star.residual == 0.0 && star.signal_to_noise == 0.0 && !star.saturated &&
           !star.crowded && !star.edge;
}

/// Whether a fit failed and holds nothing of an earlier step.
bool empty_fit(const starbench::detail::FittedStar& fit) {
    return !fit.ok && empty_star(fit.star) && fit.narrow_sigma == 0.0 && fit.gaussian_fwhm == 0.0 &&
           fit.gaussian_signal_to_noise == 0.0;
}

} // namespace

TEST_CASE("measure_stars finds stars at their positions with their widths and fluxes",
          "[star_measurement]") {
    const std::vector<FieldStar> stars = starbench::test::star_field(400, 300, 250, 7);
    FrameSettings settings;
    settings.width = 400;
    settings.height = 300;
    settings.fwhm = 3.2;
    settings.gradient = 2e-4; // the sky rises by 0.08 across the frame
    const starbench::Image image = starbench::test::render_frame(stars, settings);
    const StarMeasurement measurement = starbench::measure_stars(image);

    CHECK(measurement.width == 400);
    CHECK(measurement.height == 300);
    CHECK(measurement.noise == Catch::Approx(settings.noise).epsilon(0.1));
    CHECK(measurement.median_fwhm == Catch::Approx(3.2).epsilon(0.03));
    CHECK(measurement.median_elongation < 1.06);
    CHECK(measurement.saturated == 0);
    // Brightest first.
    for (std::size_t i = 1; i < measurement.stars.size(); ++i) {
        CHECK(measurement.stars[i - 1].flux >= measurement.stars[i].flux);
    }

    // Every isolated star of a peak signal to noise ratio of 20 or more is found, close to its
    // position, with its flux.
    std::size_t checked = 0;
    double sum_squares = 0.0;
    for (const FieldStar& star : inner_stars(stars, settings, 8.0, 20.0)) {
        if (crowded(stars, star, 8.0)) {
            continue;
        }
        const auto found = star_near(measurement, star.x, star.y);
        REQUIRE(found);
        const double d = std::hypot(found->x - star.x, found->y - star.y);
        CHECK(d < 0.12);
        sum_squares += d * d;
        CHECK(found->flux == Catch::Approx(star.flux).epsilon(0.08));
        CHECK(found->fwhm == Catch::Approx(3.2).epsilon(0.1));
        ++checked;
    }
    CHECK(checked > 40);
    // A small fraction of a pixel on the whole.
    CHECK(std::sqrt(sum_squares / static_cast<double>(checked)) < 0.04);
    // Nearly nothing that is not a star.
    std::size_t spurious = 0;
    for (const MeasuredStar& star : measurement.stars) {
        const bool near_true = std::any_of(stars.begin(), stars.end(), [&](const FieldStar& s) {
            return std::hypot(s.x - star.x, s.y - star.y) < 2.0;
        });
        spurious += near_true ? 0U : 1U;
    }
    CHECK(spurious <= 3);
}

TEST_CASE("measure_stars measures elongated stars and their direction", "[star_measurement]") {
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 11);
    FrameSettings settings;
    settings.fwhm = 3.0;
    settings.elongation = 1.5;
    settings.angle = 0.5; // radians, about 28.6 degrees
    const StarMeasurement measurement =
        starbench::measure_stars(starbench::test::render_frame(stars, settings));
    CHECK(measurement.median_elongation == Catch::Approx(1.5).epsilon(0.05));
    // The geometric mean of the axes.
    CHECK(measurement.median_fwhm == Catch::Approx(3.0).epsilon(0.05));
    std::vector<double> angles;
    for (const MeasuredStar& star : measurement.stars) {
        if (star.signal_to_noise > 30.0) {
            angles.push_back(star.angle);
        }
    }
    REQUIRE(angles.size() > 10);
    std::sort(angles.begin(), angles.end());
    CHECK(angles[angles.size() / 2] == Catch::Approx(28.65).margin(2.0));
}

TEST_CASE("measure_stars keeps the stars of a frame whose stars are all drawn out",
          "[star_measurement]") {
    // A tracking error draws every star out alike. The roundness of a star is judged against
    // the other stars of the frame, so such a frame keeps its stars, the bright ones too.
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 11);
    FrameSettings settings;
    settings.fwhm = 3.5;
    const StarMeasurement round =
        starbench::measure_stars(starbench::test::render_frame(stars, settings));
    REQUIRE(round.stars.size() > 50);
    for (const double elongation : {1.4, 1.7, 2.0}) {
        CAPTURE(elongation);
        settings.elongation = elongation;
        settings.angle = 0.5;
        const StarMeasurement drawn_out =
            starbench::measure_stars(starbench::test::render_frame(stars, settings));
        // The same flux over a longer profile lowers the peaks, which costs the faintest.
        CHECK(static_cast<double>(drawn_out.stars.size()) >=
              0.8 * static_cast<double>(round.stars.size()));
        CHECK(drawn_out.median_elongation == Catch::Approx(elongation).epsilon(0.05));
        // The brightest stars are among them: before, they were the first to go.
        const auto bright = [](const StarMeasurement& measurement) {
            return std::count_if(
                measurement.stars.begin(), measurement.stars.end(),
                [](const MeasuredStar& star) { return star.signal_to_noise > 100.0; });
        };
        CHECK(bright(drawn_out) >= bright(round) * 9 / 10);
    }
}

TEST_CASE("measure_stars leaves out hot pixels and cosmic ray hits", "[star_measurement]") {
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 3);
    FrameSettings settings;
    // Hot pixels, and a cosmic ray hit as a short track of three pixels.
    for (std::size_t k = 0; k < 40; ++k) {
        settings.hot_pixels.push_back({13 + 7 * k, 17 + (k * 37) % 200});
    }
    starbench::Image hit = starbench::test::render_frame(stars, settings);
    for (std::size_t k = 0; k < 3; ++k) {
        hit.plane(0)[(120 + k) * 320 + 200 + k] = 0.9F;
    }
    const StarMeasurement measurement = starbench::measure_stars(hit);
    for (const auto& [x, y] : settings.hot_pixels) {
        const auto found =
            star_near(measurement, static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5, 0.7);
        // A hot pixel may sit on a star; then the star is found, but not as narrow as a pixel.
        if (found) {
            CHECK(found->fwhm > 2.0);
        }
    }
    CHECK_FALSE(star_near(measurement, 201.5, 121.5, 1.5));
    CHECK(measurement.rejected >= 35);
    CHECK(measurement.median_fwhm == Catch::Approx(3.0).epsilon(0.05));
}

TEST_CASE("measure_stars marks saturated stars and fits their wings", "[star_measurement]") {
    std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 120, 5, 40.0, 0.2, 2.0);
    // Three bright stars clipped at the white point 0.6: their peaks would be near 3.
    stars.push_back({100.3, 80.7, 30.0});
    stars.push_back({220.6, 150.2, 25.0});
    stars.push_back({60.1, 190.9, 28.0});
    FrameSettings settings;
    settings.white_point = 0.6;
    const StarMeasurement measurement =
        starbench::measure_stars(starbench::test::render_frame(stars, settings));
    for (std::size_t k = stars.size() - 3; k < stars.size(); ++k) {
        const auto found = star_near(measurement, stars[k].x, stars[k].y);
        REQUIRE(found);
        CHECK(found->saturated);
        CHECK(std::hypot(found->x - stars[k].x, found->y - stars[k].y) < 0.15);
    }
    CHECK(measurement.saturated >= 3);
    // Saturated stars do not count for the median size.
    CHECK(measurement.median_fwhm == Catch::Approx(3.0).epsilon(0.05));
}

TEST_CASE("measure_stars works around NaN samples and is the same with any number of threads",
          "[star_measurement]") {
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 9);
    starbench::Image image = starbench::test::render_frame(stars, FrameSettings{});
    // A block without a usable flat, and scattered single samples.
    for (std::size_t y = 50; y < 70; ++y) {
        for (std::size_t x = 30; x < 60; ++x) {
            image.plane(0)[y * 320 + x] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    for (std::size_t k = 0; k < 50; ++k) {
        image.plane(0)[(k * 4703) % (320 * 240)] = std::numeric_limits<float>::quiet_NaN();
    }
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    const StarMeasurement single = starbench::measure_stars(image, {}, one);
    starbench::ExecutionContext many;
    many.thread_limit = 7;
    const StarMeasurement several = starbench::measure_stars(image, {}, many);
    REQUIRE(single.stars.size() == several.stars.size());
    REQUIRE(single.stars.size() > 50);
    for (std::size_t i = 0; i < single.stars.size(); ++i) {
        CHECK(single.stars[i].x == several.stars[i].x);
        CHECK(single.stars[i].y == several.stars[i].y);
        CHECK(single.stars[i].flux == several.stars[i].flux);
        CHECK(std::isfinite(single.stars[i].x));
        CHECK(std::isfinite(single.stars[i].fwhm));
    }
    CHECK(single.median_fwhm == several.median_fwhm);
    CHECK(single.noise == several.noise);
    CHECK(single.median_fwhm == Catch::Approx(3.0).epsilon(0.05));
}

TEST_CASE("measure_stars without the background level measures the same stars",
          "[star_measurement]") {
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 11);
    starbench::Image image = starbench::test::render_frame(stars, FrameSettings{});
    for (std::size_t k = 0; k < 50; ++k) {
        image.plane(0)[(k * 4703) % (320 * 240)] = std::numeric_limits<float>::quiet_NaN();
    }
    starbench::StarDetectionOptions options;
    options.profile = starbench::StarProfile::moffat;
    const StarMeasurement full = starbench::measure_stars(image, options, {});
    const StarMeasurement lean =
        starbench::detail::measure_stars_without_background(image, options, {});
    CHECK(std::isfinite(full.background));
    CHECK(std::isnan(lean.background));
    CHECK(lean.noise == full.noise);
    CHECK(lean.median_fwhm == full.median_fwhm);
    CHECK(lean.rejected == full.rejected);
    REQUIRE(lean.stars.size() == full.stars.size());
    REQUIRE(full.stars.size() > 50);
    for (std::size_t i = 0; i < full.stars.size(); ++i) {
        const MeasuredStar& a = full.stars[i];
        const MeasuredStar& b = lean.stars[i];
        CHECK(std::array{a.x, a.y, a.flux, a.background, a.fwhm_major, a.fwhm_minor, a.angle,
                         a.beta} == std::array{b.x, b.y, b.flux, b.background, b.fwhm_major,
                                               b.fwhm_minor, b.angle, b.beta});
        CHECK(a.saturated == b.saturated);
        CHECK(a.edge == b.edge);
        CHECK(a.crowded == b.crowded);
    }
}

TEST_CASE("The fourth power by products fits the stars as std::pow does", "[star_measurement]") {
    // The PSF signal's Moffat fit of exponent 4 forms g^-4 as 1 / (g^2)^2; it differs from the
    // fit with std::pow in the last bits only, and the stars and their figures stay the same.
    const std::vector<FieldStar> stars = starbench::test::star_field(320, 240, 150, 11);
    const starbench::Image image = starbench::test::render_frame(stars, FrameSettings{});
    starbench::StarDetectionOptions options;
    options.profile = starbench::StarProfile::moffat;
    options.moffat_beta = 4.0;
    const StarMeasurement general =
        starbench::detail::measure_stars_without_background(image, options, {});
    options.moffat_beta = 0.0;
    const StarMeasurement fourth = starbench::detail::measure_stars_without_background(
        image, options, {}, starbench::detail::MoffatPower::fourth_power);
    CHECK(fourth.rejected == general.rejected);
    REQUIRE(fourth.stars.size() == general.stars.size());
    REQUIRE(general.stars.size() > 50);
    CHECK_THAT(fourth.median_fwhm, Catch::Matchers::WithinRel(general.median_fwhm, 1e-9));
    for (std::size_t i = 0; i < general.stars.size(); ++i) {
        const MeasuredStar& a = general.stars[i];
        const MeasuredStar& b = fourth.stars[i];
        CAPTURE(i);
        CHECK(b.beta == 4.0);
        for (const auto& [x, y] :
             {std::pair{a.x, b.x}, std::pair{a.y, b.y}, std::pair{a.flux, b.flux},
              std::pair{a.fwhm, b.fwhm}, std::pair{a.background, b.background}}) {
            CHECK_THAT(y, Catch::Matchers::WithinRel(x, 1e-9));
        }
    }
}

TEST_CASE("A star fit wider than its window fails instead of running out wide",
          "[star_measurement]") {
    // Two fields of Moffat stars (beta 4.9) at the faint end. In the first a faint star lies
    // beside the wings of a bright pair that the detection does not take as stars; in the second
    // the sky rises by half across the frame. In both the fit of a faint star ran out to the
    // widest profile allowed (FWHM 33 and 30 pixels in a window of 13 and 9), on a background
    // 17 and 15 % below the sky, and came first in the list as the brightest star of the frame;
    // with the exponent fitted per star the same happened in a third field. A fit wider than its
    // window now fails, at the Gaussian stage after a second fit in a larger window, and at the
    // Moffat stage; the widths are checked along the longest axis.
    struct Field {
        unsigned scene;
        unsigned seed;
        double fwhm;
        double noise;
        double sky;
        double rise;
    };
    for (const Field& field :
         {Field{35, 5, 4.75, 0.002, 0.1, 0.0}, Field{102, 2, 4.0, 0.005, 0.5, 0.25},
          Field{198, 5, 4.75, 0.002, 0.1, 0.0}}) {
        constexpr std::size_t size = 768;
        starbench::test::ProfileFieldSettings settings;
        settings.width = size;
        settings.height = size;
        settings.moffat = true;
        settings.beta = 4.9;
        settings.noise = field.noise;
        settings.sky = field.sky;
        settings.seed = field.seed;
        const double fwhm = field.fwhm;
        settings.profile = [fwhm](double, double) { return starbench::test::ProfileAt{fwhm}; };
        starbench::Image image = starbench::test::render_profile_field(
            starbench::test::star_field(size, size, 800, field.scene, 0.0, 0.02, 5.0), settings);
        starbench::test::add_sky_slope(image, field.rise);
        for (const double beta : {-1.0, 4.0, 0.0}) {
            CAPTURE(field.scene, beta);
            starbench::StarDetectionOptions options;
            if (beta >= 0.0) {
                options.profile = starbench::StarProfile::moffat;
                options.moffat_beta = beta;
            }
            const StarMeasurement measurement = starbench::measure_stars(image, options);
            REQUIRE(measurement.stars.size() > 50);
            const double median = measurement.median_fwhm;
            CHECK(measurement.stars.front().fwhm_major < 1.5 * median);
            for (const MeasuredStar& star : measurement.stars) {
                CHECK(star.fwhm_major < 4.0 * median);
            }
        }
    }
}

TEST_CASE("The FWHM along the longest axis decides whether a fit is wider than its window",
          "[star_measurement]") {
    // The limit itself: a FWHM equal to the side of the window (twice its half-width and a
    // pixel) is accepted, a wider one is not.
    CHECK_FALSE(starbench::detail::wider_than_window(13.0, 6));
    CHECK(starbench::detail::wider_than_window(std::nextafter(13.0, 14.0), 6));
    CHECK_FALSE(starbench::detail::wider_than_window(33.0, 16));
    CHECK(starbench::detail::wider_than_window(33.001, 16));

    // A drawn-out star (FWHM 4.5 across, the geometric mean of its axes about 10 pixels) fitted
    // with largest = 10, so that its window is at most 21 pixels wide and cannot grow: along its
    // longest axis 19.5 pixels fit into the window, 22.5 do not, though the mean width does.
    constexpr std::size_t size = 96;
    for (const double major : {19.5, 22.5}) {
        for (const unsigned seed : {1U, 2U, 3U}) {
            CAPTURE(major, seed);
            const double minor = 4.5;
            const double peak = 0.2;
            const double sigma_major = major / 2.3548;
            const double sigma_minor = minor / 2.3548;
            starbench::test::ProfileFieldSettings settings;
            settings.width = size;
            settings.height = size;
            settings.noise = 0.002;
            settings.sky = 0.1;
            settings.seed = seed;
            settings.profile = [&](double, double) {
                return starbench::test::ProfileAt{std::sqrt(major * minor), major / minor, 0.5};
            };
            const starbench::Image image = starbench::test::render_profile_field(
                {{48.3, 47.6, 2.0 * 3.14159265358979 * sigma_major * sigma_minor * peak}},
                settings);
            const starbench::detail::FittedStar fit = starbench::detail::fit_star_candidate(
                hand_made_detection(image, settings.noise, 48, 47, 6.0), 1, 10.0);
            if (major < 21.0) {
                REQUIRE(fit.ok);
                CHECK(fit.star.fwhm_major == Catch::Approx(major).epsilon(0.02));
                CHECK(fit.star.fwhm_minor == Catch::Approx(minor).epsilon(0.03));
            } else {
                CHECK(empty_fit(fit));
            }
        }
    }
}

TEST_CASE("A smaller Moffat window must still hold twelve usable pixels", "[star_measurement]") {
    starbench::Image image(11, 11, 1);
    for (std::size_t y = 0; y < 11; ++y) {
        for (std::size_t x = 0; x < 11; ++x) {
            const double dx = static_cast<double>(x) - 5.5;
            const double dy = static_cast<double>(y) - 5.5;
            image.at(x, y) = static_cast<float>(std::exp(-2.0 * (dx * dx + dy * dy)));
        }
    }
    auto found = hand_made_detection(image, 0.01, 5, 5, 2.0);
    // Four pixels above half height give a first half-width of five. Only the central
    // nine pixels remain when the fitted width brings the border in to four.
    found.usable.assign(121, 0);
    for (std::size_t y = 4; y <= 6; ++y) {
        for (std::size_t x = 4; x <= 6; ++x) {
            found.usable[y * 11 + x] = 1;
        }
    }
    std::fill_n(found.usable.begin(), 11, 1);
    const auto gaussian = starbench::detail::fit_star_candidate(found, 1, 16.0);
    REQUIRE(gaussian.ok);
    REQUIRE(gaussian.star.fwhm <= 1.2);
    CHECK(empty_fit(starbench::detail::fit_star_candidate(found, 1, 16.0,
                                                          starbench::StarProfile::moffat, 4.0)));
}

TEST_CASE("A Moffat fit wider than its own window fails though the Gaussian fit holds",
          "[star_measurement]") {
    // A faint blend (Moffat stars of FWHM 2 and beta 2.5, 3000 in the frame, on a sky that rises
    // by half across it) whose Gaussian fit holds in its window (FWHM 5.5, longest axis 11
    // pixels) while the Moffat fit, in its own window of 31 pixels, runs out to the widest
    // profile allowed, 38 pixels, with the exponent fixed and with it fitted. That Moffat fit
    // fails and returns an empty star; the Gaussian measurement keeps the star.
    constexpr std::size_t size = 768;
    starbench::test::ProfileFieldSettings settings;
    settings.width = size;
    settings.height = size;
    settings.moffat = true;
    settings.beta = 2.5;
    settings.noise = 0.002;
    settings.sky = 0.1;
    settings.seed = 1;
    settings.profile = [](double, double) { return starbench::test::ProfileAt{2.0}; };
    starbench::Image image = starbench::test::render_profile_field(
        starbench::test::star_field(size, size, 3000, 101, 0.0, 0.2, 20.0), settings);
    starbench::test::add_sky_slope(image, 0.05);
    const double x = 385.5;
    const double y = 407.7;

    const StarMeasurement gaussian = starbench::measure_stars(image);
    const auto kept = star_near(gaussian, x, y, 1.0);
    REQUIRE(kept);
    CHECK(kept->fwhm < 6.0);
    // The Moffat window: 2.5 times the Gaussian FWHM, rounded up, and a pixel from the peak.
    const double side = 2.0 * (std::ceil(2.5 * kept->fwhm) + 1.0) + 1.0;
    REQUIRE(side < 33.0);

    const starbench::detail::StarCandidates found = starbench::detail::find_star_candidates(
        image, starbench::detail::StarDetectionSettings{}, starbench::ExecutionContext{});
    std::optional<std::size_t> label;
    for (std::size_t k = 1; k < found.parts.size(); ++k) {
        if (found.parts[k].star && !found.parts[k].attached) {
            const auto fit = starbench::detail::fit_star_candidate(found, k, 16.0);
            if (fit.ok && std::hypot(fit.star.x - x, fit.star.y - y) < 1.0) {
                label = k;
            }
        }
    }
    REQUIRE(label);
    for (const double beta : {4.0, 0.0}) {
        CAPTURE(beta);
        const starbench::detail::FittedStar fit = starbench::detail::fit_star_candidate(
            found, *label, 16.0, starbench::StarProfile::moffat, beta);
        CHECK(empty_fit(fit));
        starbench::StarDetectionOptions options;
        options.profile = starbench::StarProfile::moffat;
        options.moffat_beta = beta;
        const StarMeasurement moffat = starbench::measure_stars(image, options);
        for (const MeasuredStar& star : moffat.stars) {
            if (std::hypot(star.x - x, star.y - y) < 12.0) {
                CHECK(star.fwhm_major <= side);
            }
        }
    }
}

TEST_CASE("A broad star whose first estimate is too narrow is fitted again in a larger window",
          "[star_measurement]") {
    // A defocused star of FWHM 29 (Gaussian) or 32 pixels (Moffat, beta 4) whose detection found
    // only a piece of radius 2 around its peak: the border from which the first estimate takes
    // the background lies inside the star, so the width estimated is far too small and the first
    // fit, which finds the broad profile, is wider than its window. The second fit, in a window
    // sized for the width found, measures the star.
    constexpr std::size_t size = 200;
    for (const bool moffat : {false, true}) {
        for (const unsigned seed : {1U, 2U, 3U, 4U}) {
            CAPTURE(moffat, seed);
            const double fwhm = moffat ? 32.0 : 29.0;
            const double peak = 0.2;
            double flux = 0.0;
            if (moffat) {
                const double alpha = fwhm / (2.0 * std::sqrt(std::exp2(0.25) - 1.0));
                flux = peak * 3.14159265358979 * alpha * alpha / 3.0;
            } else {
                const double sigma = fwhm / 2.3548200450309493;
                flux = 2.0 * 3.14159265358979 * sigma * sigma * peak;
            }
            const double x = 100.3 + 0.11 * seed;
            const double y = 99.6 - 0.07 * seed;
            starbench::test::ProfileFieldSettings settings;
            settings.width = size;
            settings.height = size;
            settings.moffat = moffat;
            settings.beta = 4.0;
            settings.noise = 0.002;
            settings.sky = 0.1;
            settings.seed = seed;
            settings.profile = [fwhm](double, double) { return starbench::test::ProfileAt{fwhm}; };
            const starbench::Image image =
                starbench::test::render_profile_field({{x, y, flux}}, settings);
            const starbench::detail::FittedStar fit = starbench::detail::fit_star_candidate(
                hand_made_detection(image, settings.noise, 100, 99, 2.0), 1, 16.0,
                moffat ? starbench::StarProfile::moffat : starbench::StarProfile::gaussian,
                moffat ? 4.0 : 0.0);
            REQUIRE(fit.ok);
            CHECK(fit.star.fwhm == Catch::Approx(fwhm).epsilon(0.02));
            CHECK(fit.star.flux == Catch::Approx(flux).epsilon(0.03));
            CHECK(std::hypot(fit.star.x - x, fit.star.y - y) < 0.2);
            // What the result holds comes from the second fit: the height over the noise, the
            // rest over that fit's own pixels. Its many pixels near the top are no flat top.
            CHECK(fit.star.signal_to_noise == Catch::Approx(peak / settings.noise).epsilon(0.05));
            CHECK(fit.star.residual == Catch::Approx(settings.noise / peak).epsilon(0.2));
            CHECK_FALSE(fit.star.saturated);
            CHECK(fit.gaussian_fwhm > 0.8 * fwhm);
            CHECK(fit.gaussian_signal_to_noise > 0.8 * peak / settings.noise);
            CHECK(fit.narrow_sigma > 0.8 * fwhm / 2.3548200450309493);
        }
    }
}

TEST_CASE("The second fit's window follows the width found, not the largest allowed",
          "[star_measurement]") {
    // The broad star of FWHM 29 with a window of up to 64 pixels allowed, and a spot 25 times
    // its height 58 pixels beside it. The second fit's window follows the width found and ends
    // short of the spot, so the star is measured as without it; a window of 64 pixels held the
    // spot.
    constexpr std::size_t size = 200;
    const double fwhm = 29.0;
    const double peak = 0.2;
    const double sigma = fwhm / 2.3548200450309493;
    const double flux = 2.0 * 3.14159265358979 * sigma * sigma * peak;
    const double spot_sigma = 8.0 / 2.3548200450309493;
    const double x = 100.4;
    const double y = 99.5;
    starbench::test::ProfileFieldSettings settings;
    settings.width = size;
    settings.height = size;
    settings.noise = 0.002;
    settings.sky = 0.1;
    settings.seed = 1;
    settings.profile = [fwhm](double at_x, double) {
        return starbench::test::ProfileAt{at_x > 140.0 ? 8.0 : fwhm};
    };
    const starbench::Image image = starbench::test::render_profile_field(
        {{x, y, flux}, {x + 58.0, y, 2.0 * 3.14159265358979 * spot_sigma * spot_sigma * 5.0}},
        settings);
    const starbench::detail::FittedStar fit = starbench::detail::fit_star_candidate(
        hand_made_detection(image, settings.noise, 100, 99, 2.0), 1, 64.0);
    REQUIRE(fit.ok);
    CHECK(fit.star.fwhm == Catch::Approx(fwhm).epsilon(0.02));
    CHECK(fit.star.flux == Catch::Approx(flux).epsilon(0.03));
    CHECK(std::hypot(fit.star.x - x, fit.star.y - y) < 0.2);
}

TEST_CASE("A broad star is saturated only when its top is clipped", "[star_measurement]") {
    // A star of FWHM 20 that stands 500 noise widths high has some 9 pixels within 2 % of its
    // top without being clipped; clipped at 0.8 of its height it has over 100.
    constexpr std::size_t size = 200;
    const double fwhm = 20.0;
    const double peak = 0.5;
    const double sigma = fwhm / 2.3548200450309493;
    for (const bool clipped : {false, true}) {
        for (const unsigned seed : {1U, 2U, 3U}) {
            CAPTURE(clipped, seed);
            starbench::test::ProfileFieldSettings settings;
            settings.width = size;
            settings.height = size;
            settings.noise = 0.001;
            settings.sky = 0.1;
            settings.seed = seed;
            settings.profile = [fwhm](double, double) { return starbench::test::ProfileAt{fwhm}; };
            starbench::Image image = starbench::test::render_profile_field(
                {{100.4, 99.5, 2.0 * 3.14159265358979 * sigma * sigma * peak}}, settings);
            if (clipped) {
                for (float& sample : image.samples()) {
                    sample = std::min(sample, 0.5F);
                }
            }
            const starbench::detail::FittedStar fit = starbench::detail::fit_star_candidate(
                hand_made_detection(image, settings.noise, 100, 99, 14.0), 1, 40.0);
            REQUIRE(fit.ok);
            CHECK(fit.star.saturated == clipped);
            CHECK(fit.star.fwhm == Catch::Approx(fwhm).epsilon(0.03));
        }
    }
    // The number needed: the fixed five for narrow stars, three times an unclipped Gaussian's
    // 0.0229 f^2 for broad ones.
    CHECK(starbench::detail::flat_top_pixels(8.0, 0.02) < 5.0);
    CHECK(starbench::detail::flat_top_pixels(9.0, 0.02) > 5.0);
    CHECK(starbench::detail::flat_top_pixels(20.0, 0.02) == Catch::Approx(27.5).epsilon(0.01));
}

TEST_CASE("The second fit keeps its centre within the reach of the first window",
          "[star_measurement]") {
    // Two faint stars 10 pixels apart (peaks 2 and 3 noise widths) on a sky that rises by half
    // across the frame. The first fit at the brighter one is wider than its window; in the larger
    // window of the second fit a single profile of FWHM 19 (25 along its longest axis), centred
    // 10 pixels from the peak between the two, matched both and the slope, with 3.5 times their
    // light. Its centre lies beyond the reach of the first window, so the fit fails.
    constexpr std::size_t size = 768;
    starbench::test::ProfileFieldSettings settings;
    settings.width = size;
    settings.height = size;
    settings.moffat = true;
    settings.beta = 4.9;
    settings.noise = 0.005;
    settings.sky = 0.5;
    settings.seed = 1;
    settings.profile = [](double, double) { return starbench::test::ProfileAt{6.0}; };
    starbench::Image image = starbench::test::render_profile_field(
        starbench::test::star_field(size, size, 800, 102, 0.0, 0.2, 20.0), settings);
    starbench::test::add_sky_slope(image, 0.25);
    // The one candidate at the pair is found, and its fit fails with nothing kept.
    const starbench::detail::StarCandidates found = starbench::detail::find_star_candidates(
        image, starbench::detail::StarDetectionSettings{}, starbench::ExecutionContext{});
    std::size_t failed = 0;
    for (std::size_t k = 1; k < found.parts.size(); ++k) {
        const double peak_x = static_cast<double>(found.parts[k].peak_index % size) + 0.5;
        const double peak_y = static_cast<double>(found.parts[k].peak_index / size) + 0.5;
        if (found.parts[k].star && !found.parts[k].attached &&
            std::hypot(peak_x - 440.5, peak_y - 667.7) < 12.0) {
            const auto fit = starbench::detail::fit_star_candidate(found, k, 16.0);
            CHECK(empty_fit(fit));
            ++failed;
        }
    }
    CHECK(failed == 1);
    for (const double beta : {-1.0, 4.0}) {
        CAPTURE(beta);
        starbench::StarDetectionOptions options;
        if (beta > 0.0) {
            options.profile = starbench::StarProfile::moffat;
            options.moffat_beta = beta;
        }
        const StarMeasurement measurement = starbench::measure_stars(image, options);
        REQUIRE(measurement.stars.size() > 50);
        for (const MeasuredStar& star : measurement.stars) {
            if (std::hypot(star.x - 440.5, star.y - 667.7) < 12.0) {
                CHECK(star.fwhm_major < 2.0 * measurement.median_fwhm);
            }
        }
    }
}

TEST_CASE("measure_stars checks its options and handles images without stars",
          "[star_measurement]") {
    const starbench::Image image = starbench::test::render_frame({}, FrameSettings{});
    const StarMeasurement measurement = starbench::measure_stars(image);
    CHECK(measurement.stars.size() <= 2);
    starbench::StarDetectionOptions options;
    options.faintest = 1.0;
    CHECK_THROWS_AS(starbench::measure_stars(image, options), starbench::ParameterError);
    options.faintest = 5.0;
    options.largest = 200.0;
    CHECK_THROWS_AS(starbench::measure_stars(image, options), starbench::ParameterError);
    const StarMeasurement flat = starbench::measure_stars(starbench::Image(64, 64, 1));
    CHECK(flat.stars.empty());
    CHECK(std::isnan(flat.median_fwhm));
}
