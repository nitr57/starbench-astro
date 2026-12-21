// SPDX-License-Identifier: GPL-3.0-or-later

// The figures, maps and evaluation of the stars of a field (starbench/star_field.h), on
// synthetic fields whose profile is known everywhere (star_psf_support.h): Gaussian and Moffat
// stars, a uniform field, tilts in several directions, curvature, both together, shared, radial
// and tangential elongation, and the things that are no stars.

#include "star_field_support.h"
#include "star_psf_support.h"
#include "stars/star_fit.h"

#include <starbench/psf_signal.h>
#include <starbench/star_field.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {

using starbench::FieldFindingKind;
using starbench::StarProfile;
using starbench::test::ProfileAt;
using starbench::test::ProfileFieldSettings;

constexpr std::size_t width = 1024;
constexpr std::size_t height = 768;

std::vector<starbench::test::FieldStar> stars_of(unsigned seed, std::size_t count = 900) {
    return starbench::test::star_field(width, height, count, seed, 0.0, 0.25, 25.0);
}

starbench::StarFieldReport inspect(const starbench::Image& image,
                                   StarProfile profile = StarProfile::moffat, double beta = 0.0,
                                   unsigned threads = 0) {
    starbench::StarFieldOptions options;
    options.detection.profile = profile;
    options.detection.moffat_beta = beta;
    starbench::ExecutionContext context;
    context.thread_limit = threads;
    return starbench::inspect_star_field(image, options, context);
}

bool has_finding(const starbench::StarFieldEvaluation& evaluation, FieldFindingKind kind) {
    for (const auto& finding : evaluation.findings) {
        if (finding.kind == kind) {
            return true;
        }
    }
    return false;
}

const starbench::FieldFinding* finding_of(const starbench::StarFieldEvaluation& evaluation,
                                          FieldFindingKind kind) {
    for (const auto& finding : evaluation.findings) {
        if (finding.kind == kind) {
            return &finding;
        }
    }
    return nullptr;
}

/// The difference of two angles of axes (modulo 180 degrees), from 0 to 90.
double axis_difference(double a, double b) {
    double d = std::fmod(std::abs(a - b), 180.0);
    return d > 90.0 ? 180.0 - d : d;
}

double direction_difference(double a, double b) {
    double d = std::fmod(std::abs(a - b), 360.0);
    return d > 180.0 ? 360.0 - d : d;
}

/// The FWHM of a profile as the pixels sample it: each pixel integrates the light over its
/// square, which adds the variance 1/12 of a pixel along each axis to the profile's (exact for a
/// Gaussian, close for a Moffat profile).
double sampled(double fwhm) { return std::sqrt(fwhm * fwhm + 8.0 * std::numbers::ln2 / 12.0); }

/// The eccentricity of an elongation (longest over shortest axis).
double eccentricity_of(double elongation) {
    return std::sqrt(1.0 - 1.0 / (elongation * elongation));
}

} // namespace

TEST_CASE("star field figures recover FWHM and eccentricity of Gaussian and Moffat stars",
          "[star_field]") {
    const auto stars = stars_of(11);
    for (const double elongation : {1.0, 1.3}) {
        const double angle = 30.0 * std::numbers::pi / 180.0;
        ProfileFieldSettings settings;
        settings.profile = [&](double, double) { return ProfileAt{3.5, elongation, angle}; };

        // Gaussian stars, Gaussian fit.
        settings.moffat = false;
        const starbench::Image gaussian = render_profile_field(stars, settings);
        const auto g = inspect(gaussian, StarProfile::gaussian);
        CAPTURE(elongation);
        CHECK(g.summary.used > 300);
        CHECK(g.summary.fwhm.median == Catch::Approx(sampled(3.5)).epsilon(0.015));
        CHECK(g.summary.hfd.median == g.summary.fwhm.median);
        // Round stars read as slightly elongated from the noise alone: the eccentricity grows
        // fast from 0 (an axis ratio of 0.96 is 0.28).
        if (elongation > 1.0) {
            CHECK(std::abs(g.summary.eccentricity.median - eccentricity_of(elongation)) < 0.02);
            CHECK(std::abs(g.summary.axis_ratio.median - 1.0 / elongation) < 0.01);
        } else {
            CHECK(g.summary.eccentricity.median < 0.3);
            CHECK(g.summary.axis_ratio.median > 0.95);
        }
        CHECK(std::isnan(g.summary.beta.median));

        // Moffat stars: beta fitted, beta fixed at the truth, and the Gaussian fit, which takes
        // the wings for a wider core.
        settings.moffat = true;
        settings.beta = 3.0;
        const starbench::Image moffat = render_profile_field(stars, settings);
        const auto fitted = inspect(moffat, StarProfile::moffat, 0.0);
        CHECK(fitted.summary.fwhm.median == Catch::Approx(sampled(3.5)).epsilon(0.02));
        CHECK(fitted.summary.beta.median == Catch::Approx(3.0).epsilon(0.15));
        CHECK(fitted.summary.hfd.median ==
              Catch::Approx(starbench::test::moffat_hfd(sampled(3.5), 3.0)).epsilon(0.04));
        if (elongation > 1.0) {
            CHECK(std::abs(fitted.summary.eccentricity.median - eccentricity_of(elongation)) <
                  0.03);
        } else {
            CHECK(fitted.summary.eccentricity.median < 0.3);
        }
        const auto fixed = inspect(moffat, StarProfile::moffat, 3.0);
        CHECK(fixed.summary.fwhm.median == Catch::Approx(sampled(3.5)).epsilon(0.015));
        CHECK(fixed.summary.beta.median == 3.0);
        const auto wrong = inspect(moffat, StarProfile::gaussian);
        CHECK(wrong.summary.fwhm.median > 1.05 * sampled(3.5));
        if (elongation > 1.0) {
            // The direction of the longest axis: single faint stars scatter by many degrees,
            // their median does not.
            std::vector<double> differences;
            for (std::size_t i = 0; i < fitted.measurement.stars.size(); ++i) {
                if (fitted.summary.uses[i] == starbench::StarUse::used) {
                    differences.push_back(axis_difference(fitted.measurement.stars[i].angle, 30.0));
                }
            }
            std::sort(differences.begin(), differences.end());
            CHECK(differences[differences.size() / 2] < 3.0);
        }
        // Every profile measures the same stars.
        CHECK(fitted.measurement.stars.size() == wrong.measurement.stars.size());
    }
}

TEST_CASE("a uniform field has nothing notable", "[star_field]") {
    const auto stars = stars_of(12);
    for (const bool moffat : {false, true}) {
        ProfileFieldSettings settings;
        settings.moffat = moffat;
        const starbench::Image image = render_profile_field(stars, settings);
        const auto report = inspect(image);
        CAPTURE(moffat, report.evaluation.verdict);
        REQUIRE(report.evaluation.judged);
        CHECK(report.evaluation.findings.empty());
        CHECK(report.evaluation.verdict.rfind("Nothing notable", 0) == 0);
        CHECK(report.evaluation.tilt < 0.1);
        CHECK(std::abs(report.evaluation.curvature) < 0.1);
        CHECK(report.evaluation.shared_elongation < 0.02);
        CHECK(std::abs(report.evaluation.radial_elongation) < 0.02);
        for (const double corner : report.evaluation.corner_fwhm) {
            CHECK(corner == Catch::Approx(sampled(3.5)).epsilon(0.025));
        }
    }
}

TEST_CASE("a tilt is found with its direction and size", "[star_field]") {
    const auto stars = stars_of(13);
    // FWHM grows linearly along a direction; from the best to the worst corner by
    // 2 g (|cos| xc + |sin| yc).
    const double xc = 0.5 * width / (0.5 * std::hypot(width, height));
    const double yc = 0.5 * height / (0.5 * std::hypot(width, height));
    for (const double degrees : {0.0, 90.0, 135.0, -30.0}) {
        const double radians = degrees * std::numbers::pi / 180.0;
        const double g = 0.6;
        ProfileFieldSettings settings;
        settings.moffat = true;
        settings.profile = [&](double x, double y) {
            const auto p = starbench::test::field_position(x, y, width, height);
            return ProfileAt{3.6 + g * (p[0] * std::cos(radians) + p[1] * std::sin(radians)), 1.0,
                             0.0};
        };
        const auto report = inspect(render_profile_field(stars, settings));
        const double truth =
            2.0 * g * (std::abs(std::cos(radians)) * xc + std::abs(std::sin(radians)) * yc);
        CAPTURE(degrees, report.evaluation.verdict);
        REQUIRE(report.evaluation.judged);
        CHECK(report.evaluation.tilt == Catch::Approx(truth).epsilon(0.12));
        CHECK(direction_difference(report.evaluation.tilt_direction, degrees) < 8.0);
        const auto* tilt = finding_of(report.evaluation, FieldFindingKind::tilt);
        REQUIRE(tilt != nullptr);
        CHECK(tilt->strength == starbench::FindingStrength::strong);
        CHECK_FALSE(has_finding(report.evaluation, FieldFindingKind::curvature));
        CHECK_FALSE(has_finding(report.evaluation, FieldFindingKind::shared_elongation));
        CHECK(report.evaluation.verdict.find("tilt") != std::string::npos);
    }
}

TEST_CASE("field curvature is found, alone and with a tilt", "[star_field]") {
    const auto stars = stars_of(14);
    ProfileFieldSettings settings;
    settings.moffat = true;
    settings.profile = [&](double x, double y) {
        const auto p = starbench::test::field_position(x, y, width, height);
        return ProfileAt{3.2 + 1.0 * (p[0] * p[0] + p[1] * p[1]), 1.0, 0.0};
    };
    const auto curved = inspect(render_profile_field(stars, settings));
    CAPTURE(curved.evaluation.verdict);
    REQUIRE(curved.evaluation.judged);
    CHECK(curved.evaluation.curvature == Catch::Approx(1.0).margin(0.12));
    CHECK(curved.evaluation.centre_fwhm == Catch::Approx(sampled(3.2)).margin(0.1));
    CHECK(has_finding(curved.evaluation, FieldFindingKind::curvature));
    CHECK_FALSE(has_finding(curved.evaluation, FieldFindingKind::tilt));
    CHECK_FALSE(has_finding(curved.evaluation, FieldFindingKind::two_sides));
    CHECK_FALSE(has_finding(curved.evaluation, FieldFindingKind::radial_elongation));
    CHECK(curved.evaluation.verdict.find("field curvature") != std::string::npos);

    settings.profile = [&](double x, double y) {
        const auto p = starbench::test::field_position(x, y, width, height);
        return ProfileAt{3.2 + 0.8 * (p[0] * p[0] + p[1] * p[1]) + 0.5 * p[1], 1.0, 0.0};
    };
    const auto both = inspect(render_profile_field(stars, settings));
    CAPTURE(both.evaluation.verdict);
    CHECK(both.evaluation.curvature == Catch::Approx(0.8).margin(0.12));
    const double yc = 0.5 * height / (0.5 * std::hypot(width, height));
    CHECK(both.evaluation.tilt == Catch::Approx(2.0 * 0.5 * yc).epsilon(0.15));
    CHECK(direction_difference(both.evaluation.tilt_direction, 90.0) < 8.0);
    CHECK(has_finding(both.evaluation, FieldFindingKind::curvature));
    CHECK(has_finding(both.evaluation, FieldFindingKind::tilt));
}

TEST_CASE("shared, radial and tangential elongation are told apart", "[star_field]") {
    const auto stars = stars_of(15);
    ProfileFieldSettings settings;
    settings.moffat = true;

    settings.profile = [](double, double) {
        return ProfileAt{3.5, 1.35, 20.0 * std::numbers::pi / 180.0};
    };
    const auto shared = inspect(render_profile_field(stars, settings));
    CAPTURE(shared.evaluation.verdict);
    const auto* found = finding_of(shared.evaluation, FieldFindingKind::shared_elongation);
    REQUIRE(found != nullptr);
    CHECK(axis_difference(found->direction, 20.0) < 3.0);
    CHECK(found->size == Catch::Approx(eccentricity_of(1.35)).margin(0.04));
    CHECK_FALSE(has_finding(shared.evaluation, FieldFindingKind::radial_elongation));
    CHECK_FALSE(has_finding(shared.evaluation, FieldFindingKind::tangential_elongation));
    CHECK_FALSE(has_finding(shared.evaluation, FieldFindingKind::tilt));

    for (const bool radial : {true, false}) {
        settings.profile = [&](double x, double y) {
            const auto p = starbench::test::field_position(x, y, width, height);
            const double r2 = p[0] * p[0] + p[1] * p[1];
            const double towards = std::atan2(p[1], p[0]);
            return ProfileAt{3.5, 1.0 + 0.6 * r2,
                             radial ? towards : towards + 0.5 * std::numbers::pi};
        };
        const auto report = inspect(render_profile_field(stars, settings));
        CAPTURE(radial, report.evaluation.verdict);
        CHECK(has_finding(report.evaluation, radial ? FieldFindingKind::radial_elongation
                                                    : FieldFindingKind::tangential_elongation));
        CHECK_FALSE(has_finding(report.evaluation, FieldFindingKind::shared_elongation));
        CHECK((report.evaluation.radial_elongation > 0.0) == radial);
        CHECK(report.evaluation.verdict.find("spacing") != std::string::npos);
    }
}

TEST_CASE("hot pixels, saturated stars, blends and an extended object do not count",
          "[star_field]") {
    auto stars = stars_of(16);
    // The extended object in a clear place.
    const double gx = 700.0;
    const double gy = 300.0;
    std::erase_if(stars,
                  [&](const auto& star) { return std::hypot(star.x - gx, star.y - gy) < 80.0; });
    // Pairs 1 to 1.4 FWHM apart, which blend into one spot, and 1.7 to 2 FWHM apart, which are
    // found as two stars whose wings overlap.
    std::vector<starbench::test::FieldStar> pairs;
    for (int k = 0; k < 40; ++k) {
        const double x = 60.0 + 22.0 * k;
        const double y = 700.0 - 15.0 * (k % 4);
        const double apart = k % 2 == 0 ? 3.5 + 0.07 * k : 6.0 + 0.03 * k;
        pairs.push_back({x, y, 4.0});
        pairs.push_back({x + apart, y + 1.0, 3.0});
    }
    stars.insert(stars.end(), pairs.begin(), pairs.end());
    ProfileFieldSettings settings;
    settings.moffat = true;
    settings.noise = 0.003;
    settings.white_point = 0.6;
    settings.object_x = gx;
    settings.object_y = gy;
    settings.object_flux = 800.0;
    for (std::size_t k = 0; k < 40; ++k) {
        settings.hot_pixels.push_back({37 + 23 * k, 13 + 17 * k});
    }
    const starbench::Image image = render_profile_field(stars, settings);
    const auto report = inspect(image);
    CAPTURE(report.evaluation.verdict);
    CHECK(report.summary.saturated > 0);
    // The detection takes most pairs for extended spots and leaves them out; those it fits as
    // one star are poor fits or crowded, never used.
    std::size_t at_pairs = 0;
    for (std::size_t i = 0; i < report.measurement.stars.size(); ++i) {
        const auto& star = report.measurement.stars[i];
        for (const auto& member : pairs) {
            if (std::hypot(star.x - member.x, star.y - member.y) < 4.0) {
                ++at_pairs;
                CHECK((report.summary.uses[i] == starbench::StarUse::poor_fit ||
                       report.summary.uses[i] == starbench::StarUse::crowded));
                break;
            }
        }
    }
    CHECK(at_pairs > 0);
    CHECK(report.summary.fwhm.median == Catch::Approx(sampled(3.5)).epsilon(0.03));
    CHECK(report.evaluation.findings.empty());
    for (std::size_t i = 0; i < report.measurement.stars.size(); ++i) {
        const auto& star = report.measurement.stars[i];
        // No star at a hot pixel, none used on the extended object.
        for (const auto& [hx, hy] : settings.hot_pixels) {
            CHECK(std::hypot(star.x - (static_cast<double>(hx) + 0.5),
                             star.y - (static_cast<double>(hy) + 0.5)) > 1.0);
        }
        if (report.summary.uses[i] == starbench::StarUse::used) {
            CHECK(std::hypot(star.x - gx, star.y - gy) > 60.0);
            for (const auto& member : pairs) {
                CHECK(std::hypot(star.x - member.x, star.y - member.y) > 3.0);
            }
        }
        if (star.saturated) {
            CHECK(report.summary.uses[i] == starbench::StarUse::saturated);
        }
    }
}

TEST_CASE("star field results do not depend on the threads and can be cancelled", "[star_field]") {
    const auto stars = stars_of(17);
    ProfileFieldSettings settings;
    settings.moffat = true;
    settings.profile = [&](double x, double y) {
        const auto p = starbench::test::field_position(x, y, width, height);
        return ProfileAt{3.3 + 0.4 * p[0] + 0.5 * (p[0] * p[0] + p[1] * p[1]), 1.1, 0.3};
    };
    const starbench::Image image = render_profile_field(stars, settings);
    const auto one = inspect(image, StarProfile::moffat, 0.0, 1);
    for (const unsigned threads : {3U, 0U}) {
        const auto other = inspect(image, StarProfile::moffat, 0.0, threads);
        REQUIRE(other.measurement.stars.size() == one.measurement.stars.size());
        for (std::size_t i = 0; i < one.measurement.stars.size(); ++i) {
            CHECK(other.measurement.stars[i].fwhm == one.measurement.stars[i].fwhm);
            CHECK(other.measurement.stars[i].beta == one.measurement.stars[i].beta);
        }
        CHECK(other.summary.uses == one.summary.uses);
        CHECK(other.evaluation.verdict == one.evaluation.verdict);
        CHECK(other.evaluation.tilt == one.evaluation.tilt);
        CHECK(other.evaluation.curvature == one.evaluation.curvature);
        CHECK(other.evaluation.radial_elongation == one.evaluation.radial_elongation);
        const auto map_one =
            starbench::field_map(one.measurement, one.summary.uses, starbench::FieldQuantity::fwhm);
        const auto map_other = starbench::field_map(other.measurement, other.summary.uses,
                                                    starbench::FieldQuantity::fwhm);
        CHECK(map_one.values == map_other.values);
    }

    std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::inspect_star_field(image, {}, context), starbench::ProcessCancelled);
    CHECK_THROWS_AS(starbench::make_mosaic(image, {}, {}, context), starbench::ProcessCancelled);
}

TEST_CASE("the maps follow the field and the zones give their medians", "[star_field]") {
    const auto stars = stars_of(18);
    ProfileFieldSettings settings;
    settings.moffat = true;
    settings.profile = [&](double x, double) { return ProfileAt{3.0 + 2.0 * x / width, 1.0, 0.0}; };
    const auto report = inspect(render_profile_field(stars, settings));
    const auto map = starbench::field_map(report.measurement, report.summary.uses,
                                          starbench::FieldQuantity::fwhm, 16);
    REQUIRE(map.columns == 16);
    REQUIRE(map.rows == 12);
    // Left to right, the map grows as the truth does, within the reach of its neighbours.
    for (std::size_t row = 0; row < map.rows; ++row) {
        CHECK(map.values[row * map.columns] < 3.4);
        CHECK(map.values[row * map.columns + map.columns - 1] > 4.6);
    }
    CHECK(map.value_at(512.0, 384.0, width, height) == Catch::Approx(sampled(4.0)).margin(0.2));
    CHECK(map.minimum < map.maximum);
    // The scatter of a value: the standard error of the median of its neighbours, from the
    // spread of the stars used about the map.
    std::size_t used = 0;
    std::vector<double> residuals;
    for (std::size_t i = 0; i < report.summary.uses.size(); ++i) {
        if (report.summary.uses[i] == starbench::StarUse::used) {
            ++used;
            const auto& star = report.measurement.stars[i];
            residuals.push_back(star.fwhm - map.value_at(star.x, star.y, width, height));
        }
    }
    const auto median = [](std::vector<double> values) {
        std::sort(values.begin(), values.end());
        const std::size_t n = values.size();
        return n % 2 == 1 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
    };
    const double middle = median(residuals);
    for (double& residual : residuals) {
        residual = std::abs(residual - middle);
    }
    CHECK(map.neighbours == std::min<std::size_t>(used, std::clamp<std::size_t>(used / 40, 9, 60)));
    CHECK(map.scatter == Catch::Approx(1.2533141373155001 * 1.4826 * median(residuals) /
                                       std::sqrt(static_cast<double>(map.neighbours))));
    CHECK(map.scatter > 0.0);
    // Less than the spread of all the stars, which the field's change widens.
    CHECK(map.scatter < report.summary.fwhm.deviation);
    // Here the field changes by many times the scatter.
    CHECK(map.maximum - map.minimum > 10.0 * map.scatter);
    const auto eccentricity = starbench::field_map(report.measurement, report.summary.uses,
                                                   starbench::FieldQuantity::eccentricity);
    CHECK(eccentricity.maximum < 0.5);
    REQUIRE(report.zones.size() == 9);
    CHECK(report.zones[0].fwhm == Catch::Approx(sampled(3.0 + 2.0 / 6.0)).margin(0.2));
    CHECK(report.zones[2].fwhm == Catch::Approx(sampled(3.0 + 2.0 * 5.0 / 6.0)).margin(0.2));
    CHECK(report.zones[4].stars > 10);

    // Too few stars, or none: no judgement, and a map without values.
    ProfileFieldSettings few;
    const auto sparse = inspect(render_profile_field(stars_of(19, 12), few));
    CHECK_FALSE(sparse.evaluation.judged);
    CHECK(sparse.evaluation.verdict.rfind("Too few stars", 0) == 0);
    const auto empty = starbench::field_map(sparse.measurement, sparse.summary.uses,
                                            starbench::FieldQuantity::fwhm);
    CHECK(empty.values.size() <= 16 * 12);
    if (empty.values.empty()) {
        CHECK(std::isnan(empty.scatter));
    }
}

TEST_CASE("the mosaic shows the crops of the grid as displayed", "[star_field]") {
    starbench::Image image(300, 200, 1);
    auto plane = image.plane(0);
    for (std::size_t i = 0; i < plane.size(); ++i) {
        plane[i] = static_cast<float>(i % 300) / 300.0F;
    }
    const auto crops = starbench::mosaic_crops(300, 200, 3, 64);
    REQUIRE(crops.size() == 9);
    CHECK(crops[0] == starbench::FieldZone{0.0, 0.0, 64.0, 64.0});
    CHECK(crops[4] == starbench::FieldZone{118.0, 68.0, 64.0, 64.0});
    CHECK(crops[8] == starbench::FieldZone{236.0, 136.0, 64.0, 64.0});

    starbench::MosaicOptions options;
    options.crop_size = 64;
    options.separation = 2;
    const starbench::Mosaic plain = starbench::make_mosaic(image, {}, options);
    CHECK(plain.image.width() == 3 * 64 + 2 * 2);
    CHECK(plain.image.channels() == 1);
    CHECK(plain.places[4] == std::array<std::size_t, 2>{66, 66});
    CHECK(plain.image.at(66 + 5, 66 + 7) == image.at(118 + 5, 68 + 7));
    CHECK(plain.image.at(64, 10) == 0.5F);

    // A transfer, magnified twice and reduced twice.
    const std::vector<starbench::DisplayTransfer> transfers{{0.1, 0.3, 0.9, 0.0, 1.0}};
    options.magnify = 2;
    const starbench::Mosaic magnified = starbench::make_mosaic(image, transfers, options);
    CHECK(magnified.image.width() == 3 * 128 + 2 * 2);
    std::vector<float> expected(1);
    const std::vector<float> source{image.at(236 + 3, 0 + 4)};
    starbench::display_values(transfers[0], source, expected);
    CHECK(magnified.image.at(2 * 130 + 6, 9) == expected[0]);
    options.magnify = 1;
    options.reduce = 2;
    const starbench::Mosaic reduced = starbench::make_mosaic(image, {}, options);
    CHECK(reduced.image.width() == 3 * 32 + 2 * 2);
    CHECK(reduced.image.at(1, 0) == Catch::Approx((image.at(2, 0) + image.at(3, 0)) / 2.0F));

    options.reduce = 3;
    options.magnify = 2;
    CHECK_THROWS_AS(starbench::make_mosaic(image, {}, options), starbench::ParameterError);
    options = {};
    options.grid = 1;
    CHECK_THROWS_AS(starbench::make_mosaic(image, {}, options), starbench::ParameterError);
}

TEST_CASE("the pixel scale comes from the solution or the acquisition keywords", "[star_field]") {
    starbench::ImageMetadata metadata;
    CHECK_FALSE(starbench::find_pixel_scale(metadata).has_value());
    metadata.keywords.push_back({"FOCALLEN", 500.0, ""});
    metadata.keywords.push_back({"XPIXSZ", 3.76, ""});
    const auto scale = starbench::find_pixel_scale(metadata);
    REQUIRE(scale.has_value());
    CHECK(scale->arcsec_per_pixel == Catch::Approx(206.265 * 3.76 / 500.0).epsilon(1e-4));
    CHECK(scale->source.find("FOCALLEN") != std::string::npos);
    CHECK_THROWS_AS(inspect(starbench::Image(10, 10, 1), StarProfile::moffat, 12.0),
                    starbench::ParameterError);
}

TEST_CASE("the frame weight falls with the noise and with wider stars", "[star_field]") {
    const auto stars = stars_of(17, 600);
    const auto weight_of = [&](double noise, double fwhm) {
        ProfileFieldSettings settings;
        settings.noise = noise;
        settings.profile = [fwhm](double, double) { return ProfileAt{fwhm, 1.0, 0.0}; };
        const starbench::Image image = render_profile_field(stars, settings);
        const auto report = inspect(image, StarProfile::gaussian);
        return starbench::frame_star_weight(report.measurement, report.summary);
    };
    const double reference = weight_of(0.002, 3.0);
    REQUIRE(reference > 0.0);
    // Twice the noise: a quarter of the weight.
    CHECK(weight_of(0.004, 3.0) / reference == Catch::Approx(0.25).epsilon(0.1));
    // Stars 1.5 times as wide with the same light: about (1 / 1.5)^2 of the weight, as sampled;
    // measured as about 0.8 of that, so within a quarter.
    CHECK(weight_of(0.002, 4.5) / reference ==
          Catch::Approx(std::pow(sampled(3.0) / sampled(4.5), 2.0)).epsilon(0.25));
    // No stars: no weight.
    starbench::StarMeasurement empty;
    CHECK(std::isnan(starbench::frame_star_weight(empty, starbench::summarise_star_field(empty))));
}

namespace {

/// A frame of count stars of FWHM 3.2 and elongation 1.25 on a sky of 0.1 with noise 0.002,
/// the brightest clipped at the white point 1.
starbench::Image capped_field(std::size_t field_width, std::size_t field_height, std::size_t count,
                              unsigned seed) {
    const auto stars =
        starbench::test::star_field(field_width, field_height, count, seed, 0.0, 0.25, 60.0);
    starbench::test::FrameSettings settings;
    settings.width = field_width;
    settings.height = field_height;
    settings.fwhm = 3.2;
    settings.elongation = 1.25;
    settings.angle = 0.4;
    settings.white_point = 1.0;
    settings.seed = seed;
    return starbench::test::render_frame(stars, settings);
}

struct Figures {
    std::size_t candidates = 0;
    std::size_t fitted = 0;
    double fwhm = 0.0;
    double eccentricity = 0.0;
    double weight = 0.0;
};

Figures figures_of(const starbench::Image& image, std::size_t sample, unsigned threads = 0) {
    starbench::StarDetectionOptions options;
    options.sample_stars = sample;
    starbench::ExecutionContext context;
    context.thread_limit = threads;
    const starbench::StarMeasurement measurement =
        starbench::measure_stars(image, options, context);
    const starbench::StarFieldSummary summary = starbench::summarise_star_field(measurement);
    return {measurement.candidates, summary.found, summary.fwhm.median, summary.eccentricity.median,
            starbench::frame_star_weight(measurement, summary)};
}

} // namespace

TEST_CASE("a sample of the stars keeps the medians, the weight and the count of stars",
          "[star_field]") {
    for (const std::size_t count : {std::size_t{3000}, std::size_t{9000}}) {
        CAPTURE(count);
        const starbench::Image image = capped_field(2000, 1400, count, 23);
        const Figures all = figures_of(image, 0);
        REQUIRE(all.candidates > count * 2 / 3);
        // Without a sample every star found is fitted or rejected.
        CHECK(all.fitted == all.candidates);
        const Figures sampled = figures_of(image, 400);
        // The count of stars is the detection's; the fits are the sample's and the brightest.
        CHECK(sampled.candidates == all.candidates);
        CHECK(sampled.fitted >= 400);
        CHECK(sampled.fitted < all.fitted / 2);
        // The bounds the review states: FWHM within 2 %, eccentricity within 0.02, weight
        // within 2 %.
        CHECK(std::abs(sampled.fwhm / all.fwhm - 1.0) < 0.02);
        CHECK(std::abs(sampled.eccentricity - all.eccentricity) < 0.02);
        CHECK(std::abs(sampled.weight / all.weight - 1.0) < 0.02);
        // The same with any number of threads.
        const Figures again = figures_of(image, 400, 1);
        CHECK(again.fwhm == sampled.fwhm);
        CHECK(again.eccentricity == sampled.eccentricity);
        CHECK(again.weight == sampled.weight);
        CHECK(again.fitted == sampled.fitted);
    }
    const starbench::Image image = capped_field(1000, 700, 600, 31);
    // A sample of more than the stars found fits them all; below the least it counts as 16.
    const Figures all = figures_of(image, 0);
    const Figures loose = figures_of(image, 1000000);
    CHECK(loose.fwhm == all.fwhm);
    CHECK(loose.fitted == all.fitted);
    CHECK(figures_of(image, 3).fitted >= 16);
    starbench::StarDetectionOptions options;
    options.sample_stars = 1000001;
    CHECK_THROWS_AS(starbench::measure_stars(image, options), starbench::ParameterError);
}

namespace {

/// A frame of 2000 x 1400 pixels of count stars whose profile depends on their brightness:
/// profile(q) for the rank q of a star's flux, from 0 (the faintest) to 1 (the brightest). The
/// companions brightest stars each have a companion at 5 pixels with half their flux, within
/// the distance at which both are crowded. Gaussian stars on a sky of 0.1 with noise 0.002, the
/// brightest clipped at the white point (1 unless given).
starbench::Image graded_field(std::size_t count, unsigned seed,
                              const std::function<ProfileAt(double q)>& profile,
                              std::size_t companions = 0, double white_point = 1.0) {
    constexpr std::size_t field_width = 2000;
    constexpr std::size_t field_height = 1400;
    auto stars =
        starbench::test::star_field(field_width, field_height, count, seed, 0.0, 0.25, 60.0);
    std::vector<std::size_t> order(stars.size());
    for (std::size_t k = 0; k < order.size(); ++k) {
        order[k] = k;
    }
    const auto brighter = [&stars](std::size_t a, std::size_t b) {
        return stars[a].flux > stars[b].flux;
    };
    std::sort(order.begin(), order.end(), brighter);
    for (std::size_t k = 0; k < companions && k < order.size(); ++k) {
        const starbench::test::FieldStar star = stars[order[k]];
        if (star.x + 5.0 < static_cast<double>(field_width) - 20.0) {
            stars.push_back({star.x + 5.0, star.y + 1.0, 0.5 * star.flux});
        }
    }
    order.resize(stars.size());
    for (std::size_t k = 0; k < order.size(); ++k) {
        order[k] = k;
    }
    std::sort(order.begin(), order.end(), brighter);
    std::map<std::pair<double, double>, double> rank;
    for (std::size_t k = 0; k < order.size(); ++k) {
        const starbench::test::FieldStar& star = stars[order[k]];
        rank[{star.x, star.y}] =
            1.0 - static_cast<double>(k) / static_cast<double>(order.size() - 1);
    }
    ProfileFieldSettings settings;
    settings.width = field_width;
    settings.height = field_height;
    settings.white_point = white_point;
    settings.seed = seed;
    settings.profile = [&](double x, double y) { return profile(rank.at({x, y})); };
    return render_profile_field(stars, settings);
}

} // namespace

TEST_CASE("a sample keeps the medians where the stars' width and shape depend on their "
          "brightness, and the weight where the brightest stars are crowded",
          "[star_field]") {
    struct Population {
        const char* name;
        std::function<ProfileAt(double q)> profile;
        std::size_t companions;
    };
    const std::vector<Population> populations{
        // The brightest 40 % wider and longer.
        {"step", [](double q) { return ProfileAt{q > 0.6 ? 4.2 : 3.0, q > 0.6 ? 1.4 : 1.1, 0.4}; },
         0},
        // Width and elongation growing with the rank.
        {"graded", [](double q) { return ProfileAt{2.8 + 1.4 * q, 1.05 + 0.4 * q, 0.4}; }, 0},
        // The faint ones wider (seeing blurs them more, or the focus the bright ones).
        {"faint wide", [](double q) { return ProfileAt{4.0 - 1.2 * q, 1.3 - 0.2 * q, -0.3}; }, 0},
        // One profile, the 150 brightest crowded by companions.
        {"crowded", [](double) { return ProfileAt{3.2, 1.25, 0.4}; }, 150},
    };
    double worst_fwhm = 0.0;
    double worst_eccentricity = 0.0;
    double worst_weight = 0.0;
    for (const Population& population : populations) {
        for (const std::size_t count : {std::size_t{3000}, std::size_t{9000}}) {
            CAPTURE(population.name, count);
            const starbench::Image image =
                graded_field(count, 41, population.profile, population.companions);
            const Figures all = figures_of(image, 0);
            REQUIRE(all.candidates > 1000);
            const Figures sampled = figures_of(image, 500);
            CHECK(sampled.fitted < all.fitted / 2);
            const double fwhm = std::abs(sampled.fwhm / all.fwhm - 1.0);
            const double eccentricity = std::abs(sampled.eccentricity - all.eccentricity);
            const double weight = std::abs(sampled.weight / all.weight - 1.0);
            std::cout << "sample of 500, " << population.name << ", " << count << " stars ("
                      << all.candidates << " found): FWHM " << all.fwhm << " / " << sampled.fwhm
                      << ", eccentricity " << all.eccentricity << " / " << sampled.eccentricity
                      << ", weight " << all.weight << " / " << sampled.weight << "\n";
            worst_fwhm = std::max(worst_fwhm, fwhm);
            worst_eccentricity = std::max(worst_eccentricity, eccentricity);
            worst_weight = std::max(worst_weight, weight);
            // The bounds the review states: FWHM within 2 %, eccentricity within 0.02, weight
            // within 2 %.
            CHECK(fwhm < 0.02);
            CHECK(eccentricity < 0.02);
            CHECK(weight < 0.02);
        }
    }
    std::cout << "sample of 500, largest differences: FWHM " << worst_fwhm * 100.0
              << " %, eccentricity " << worst_eccentricity << ", weight " << worst_weight * 100.0
              << " %\n";
}

TEST_CASE("the summary, the zones, the maps and the evaluation leave the extra stars out alike",
          "[star_field]") {
    // Stars of a sample, FWHM 3, on a grid over the field, and as many extra stars of FWHM 5
    // between them.
    starbench::StarMeasurement measurement;
    measurement.width = 300;
    measurement.height = 300;
    measurement.noise = 0.01;
    const auto star_at = [](double x, double y, double fwhm, bool extra) {
        starbench::MeasuredStar star;
        star.x = x;
        star.y = y;
        star.fwhm = star.fwhm_major = star.fwhm_minor = star.hfd = fwhm;
        star.flux = extra ? 20.0 : 10.0;
        star.amplitude = 1.0;
        star.signal_to_noise = 100.0;
        star.residual = 0.01;
        star.extra = extra;
        return star;
    };
    for (int row = 0; row < 10; ++row) {
        for (int column = 0; column < 10; ++column) {
            const double x = 15.0 + 30.0 * column;
            const double y = 15.0 + 30.0 * row;
            measurement.stars.push_back(star_at(x, y, 5.0, true));
            measurement.stars.push_back(star_at(x + 7.5, y + 7.5, 3.0, false));
        }
    }
    const auto figures = [](const starbench::StarMeasurement& stars) {
        const starbench::StarFieldSummary summary = starbench::summarise_star_field(stars);
        std::vector<double> medians{summary.fwhm.median};
        for (const starbench::ZoneFigures& zone : starbench::zone_figures(
                 stars, summary.uses, starbench::grid_zones(stars.width, stars.height, 3))) {
            medians.push_back(zone.fwhm);
        }
        const starbench::FieldMap map =
            starbench::field_map(stars, summary.uses, starbench::FieldQuantity::fwhm, 4);
        medians.push_back(map.minimum);
        medians.push_back(map.maximum);
        const starbench::StarFieldEvaluation evaluation =
            starbench::evaluate_star_field(stars, summary.uses);
        medians.push_back(evaluation.median_fwhm);
        return std::pair{medians, evaluation.stars};
    };
    const auto [sample, sample_stars] = figures(measurement);
    CHECK(sample == std::vector<double>(sample.size(), 3.0));
    CHECK(sample_stars == 100);
    // Without a star of the sample left, the extra ones stand for the field, in every figure.
    for (starbench::MeasuredStar& star : measurement.stars) {
        star.saturated = !star.extra;
    }
    const auto [extras, extra_stars] = figures(measurement);
    CHECK(extras == std::vector<double>(extras.size(), 5.0));
    CHECK(extra_stars == 100);

    // Measured with a sample, the medians of the summary and of the evaluation are one.
    const starbench::Image image = graded_field(3000, 41, [](double q) {
        return ProfileAt{q > 0.6 ? 4.2 : 3.0, q > 0.6 ? 1.4 : 1.1, 0.4};
    });
    starbench::StarFieldOptions options;
    options.detection.sample_stars = 16;
    const starbench::StarFieldReport report = starbench::inspect_star_field(image, options);
    REQUIRE(std::any_of(report.measurement.stars.begin(), report.measurement.stars.end(),
                        [](const starbench::MeasuredStar& star) { return star.extra; }));
    CHECK(report.evaluation.median_fwhm == report.summary.fwhm.median);
}

TEST_CASE("the search for the brightest stars goes on past bright spots the measurement leaves "
          "out",
          "[star_field]") {
    // 600 stars of FWHM 3, the 45 brightest of them sharp spots of FWHM 1, narrower than half
    // the width of the stars, isolated and far above the noise, none clipped: the first 64
    // detections by brightness hold 45 such spots and 19 stars, and the measurement leaves the
    // spots out.
    constexpr std::size_t count = 600;
    const starbench::Image image = graded_field(
        count, 43,
        [](double q) {
            return q > 1.0 - 45.5 / static_cast<double>(count - 1) ? ProfileAt{1.0, 1.0, 0.0}
                                                                   : ProfileAt{3.0, 1.0, 0.0};
        },
        0, 1e30);
    const auto measured = [&](std::size_t sample) {
        starbench::StarDetectionOptions options;
        options.sample_stars = sample;
        const starbench::StarMeasurement measurement = starbench::measure_stars(image, options);
        const starbench::StarFieldSummary summary = starbench::summarise_star_field(measurement);
        // The places of the 20 brightest stars used, which frame_star_weight takes.
        std::vector<std::pair<double, double>> brightest;
        for (std::size_t i = 0; i < measurement.stars.size() && brightest.size() < 20; ++i) {
            if (summary.uses[i] == starbench::StarUse::used) {
                brightest.emplace_back(measurement.stars[i].x, measurement.stars[i].y);
            }
        }
        return std::pair{brightest, starbench::frame_star_weight(measurement, summary)};
    };
    const auto [all, all_weight] = measured(0);
    REQUIRE(all.size() == 20);
    // With a sample, the search for the brightest stars counts only stars that stay: the same
    // 20 stars as without one.
    const auto [sampled, sampled_weight] = measured(16);
    CHECK(sampled == all);
    CHECK(sampled_weight == Catch::Approx(all_weight).epsilon(0.02));
}

TEST_CASE("the search for the brightest stars takes the limit of a poor fit from the stars the "
          "summary takes it from",
          "[star_field]") {
    // A sample of nine crowded stars whose fits leave 0.12 of the amplitude beyond the noise and
    // seven isolated ones that leave 0.01, and forty isolated bright stars besides that leave
    // 0.10. Of the crowded ones the limit takes nothing: it is 0.05 (the floor, above 3 x 0.01),
    // not 3 x 0.12, so the bright ones are poor fits for the search as for the summary.
    starbench::StarMeasurement measurement;
    measurement.width = 1000;
    measurement.height = 1000;
    measurement.noise = 0.01;
    const auto star_at = [](double x, double y, double excess, bool crowded, bool extra) {
        starbench::MeasuredStar star;
        star.x = x;
        star.y = y;
        star.fwhm = star.fwhm_major = star.fwhm_minor = star.hfd = 3.0;
        star.flux = extra ? 100.0 : 10.0;
        star.amplitude = 1.0;
        star.signal_to_noise = 1e9;
        star.residual = excess;
        star.crowded = crowded;
        star.extra = extra;
        return star;
    };
    for (int k = 0; k < 40; ++k) {
        measurement.stars.push_back(star_at(50.0 + 20.0 * k, 100.0, 0.10, false, true));
    }
    for (int k = 0; k < 9; ++k) {
        measurement.stars.push_back(star_at(50.0 + 20.0 * k, 500.0, 0.12, true, false));
    }
    for (int k = 0; k < 7; ++k) {
        measurement.stars.push_back(star_at(50.0 + 20.0 * k, 900.0, 0.01, false, false));
    }
    // The sample alone, as the search has it, and every star, as the summary has it.
    const std::vector<starbench::MeasuredStar> sample(measurement.stars.begin() + 40,
                                                      measurement.stars.end());
    CHECK(starbench::detail::poor_fit_limit(sample) == Catch::Approx(0.05));
    CHECK(starbench::detail::poor_fit_limit(measurement.stars) == Catch::Approx(0.05));
    const starbench::StarFieldSummary summary = starbench::summarise_star_field(measurement);
    CHECK(summary.poor_fit == 40);
    CHECK(summary.crowded == 9);
    CHECK(summary.used == 7);
}

TEST_CASE("star measurement timing on frames of 6000 x 4000 pixels",
          "[.][star_measurement_benchmark]") {
    for (const std::size_t count : {std::size_t{500}, std::size_t{3000}, std::size_t{15000}}) {
        const starbench::Image image = capped_field(6000, 4000, count, 29);
        for (const std::size_t sample : {std::size_t{0}, std::size_t{400}, std::size_t{16}}) {
            const auto start = std::chrono::steady_clock::now();
            const Figures figures = figures_of(image, sample, 8);
            const double seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::cout << count << " stars, sample " << sample << ": " << seconds << " s, found "
                      << figures.candidates << ", fitted " << figures.fitted << ", FWHM "
                      << figures.fwhm << ", eccentricity " << figures.eccentricity << ", weight "
                      << figures.weight << "\n";
        }
        if (count == 3000) {
            for (const unsigned threads : {1U, 2U, 4U, 16U}) {
                const auto start = std::chrono::steady_clock::now();
                (void)figures_of(image, 400, threads);
                std::cout << count << " stars, sample 400 on " << threads << " threads: "
                          << std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
                                 .count()
                          << " s\n";
            }
        }
        const auto start = std::chrono::steady_clock::now();
        starbench::ExecutionContext context;
        context.thread_limit = 8;
        const starbench::PsfSignal signal = starbench::measure_psf_signal(image, {}, context);
        std::cout << count << " stars, PSF signal: "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()
                  << " s, " << signal.channels.front().stars << " stars\n";
    }
}
