// SPDX-License-Identifier: GPL-3.0-or-later

// Registration on synthetic star fields with known transformations (star_field_support.h):
// matching under shifts, rotations by any angle and by 180 degrees, scales, mirror images and
// affine and projective maps, with noise, hot pixels, missing stars and other exposures; the
// failures; resampling (star positions after resampling, NaN samples, pixels without a source);
// and register_frames on files: reports, outputs, the rules for files, the choice of the
// reference, and independence of the threads and the memory budget.

#include "frame_test_support.h"
#include "frames/thread_shares.h"
#include "star_field_support.h"
#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/registration.h>
#include <starbench/star_measurement.h>
#include <starbench/world_coordinates.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <random>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FrameTransform;
using starbench::Image;
using starbench::StarMatch;
using starbench::StarMeasurement;
using starbench::TransformModel;
using starbench::test::FieldStar;
using starbench::test::FrameSettings;

namespace {

constexpr std::size_t width = 320;
constexpr std::size_t height = 240;

const std::vector<FieldStar>& field() {
    static const std::vector<FieldStar> stars = starbench::test::star_field(width, height, 220, 21);
    return stars;
}

StarMeasurement reference_stars() {
    static const StarMeasurement measurement =
        starbench::measure_stars(starbench::test::render_frame(field(), FrameSettings{}));
    return measurement;
}

/// A frame of the field through the matrix (reference to frame coordinates).
Image frame_through(const std::array<double, 9>& matrix, unsigned seed = 2,
                    const FrameSettings& base = {}) {
    FrameSettings settings = base;
    settings.transform = starbench::test::matrix_transform(matrix);
    settings.seed = seed;
    return starbench::test::render_frame(field(), settings);
}

StarMatch match_through(const std::array<double, 9>& matrix,
                        const starbench::StarMatchingOptions& options = {},
                        const FrameSettings& base = {}) {
    return starbench::match_stars(
        reference_stars(), starbench::measure_stars(frame_through(matrix, 2, base)), options);
}

/// The centroid of the light above the sky in a window around (x, y) of a resampled frame.
std::array<double, 2> centroid(const Image& image, double x, double y, double sky) {
    double sum = 0.0;
    double sx = 0.0;
    double sy = 0.0;
    for (int dy = -5; dy <= 5; ++dy) {
        for (int dx = -5; dx <= 5; ++dx) {
            const auto px = static_cast<std::ptrdiff_t>(std::floor(x)) + dx;
            const auto py = static_cast<std::ptrdiff_t>(std::floor(y)) + dy;
            const double value = image.plane(
                0)[static_cast<std::size_t>(py) * image.width() + static_cast<std::size_t>(px)];
            const double above = value - sky;
            sum += above;
            sx += above * (static_cast<double>(px) + 0.5);
            sy += above * (static_cast<double>(py) + 0.5);
        }
    }
    return {sx / sum, sy / sum};
}

} // namespace

TEST_CASE("match_stars recovers shifts, rotations and scales", "[registration]") {
    struct Case {
        double degrees;
        double scale;
        double dx;
        double dy;
    };
    const Case c = GENERATE(Case{0.0, 1.0, 37.3, -21.7}, Case{33.3, 1.0, 4.2, 9.1},
                            Case{-71.0, 1.0, -12.5, 3.25}, Case{180.0, 1.0, 0.0, 0.0},
                            Case{179.6, 1.0, 15.3, -8.8}, Case{-90.0, 1.0, 2.0, 1.0},
                            Case{12.0, 1.03, -5.0, 6.0}, Case{-3.0, 0.97, 25.0, 0.5});
    CAPTURE(c.degrees, c.scale, c.dx, c.dy);
    const auto truth =
        starbench::test::similarity_matrix(width, height, c.degrees, c.scale, c.dx, c.dy);
    for (const TransformModel model :
         {TransformModel::similarity, TransformModel::affine, TransformModel::projective}) {
        starbench::StarMatchingOptions options;
        options.model = model;
        const StarMatch match = match_through(truth, options);
        CAPTURE(starbench::transform_model_identifier(model));
        // Without perspective a projective fit is not better, and the affine one is used.
        CHECK(match.transform.model ==
              (model == TransformModel::projective ? TransformModel::affine : model));
        CHECK(match.pairs.size() > 60);
        // The residuals include the faintest stars, whose positions are uncertain by about
        // 0.8 / (signal to noise ratio) pixels along each axis in both lists; the fit weighs
        // them by that and is far more precise.
        CHECK(match.rms_residual < 0.12);
        CHECK(starbench::test::largest_difference(match.transform, truth, width, height) < 0.06);
        const starbench::TransformSummary summary =
            starbench::summarise_transform(match.transform, width, height);
        double rotation = c.degrees;
        if (rotation > 180.0) {
            rotation -= 360.0;
        }
        CHECK(std::remainder(summary.rotation - rotation, 360.0) ==
              Catch::Approx(0.0).margin(0.02));
        CHECK(summary.scale == Catch::Approx(c.scale).epsilon(5e-4));
        CHECK(summary.shift_x == Catch::Approx(c.dx).margin(0.05));
        CHECK(summary.shift_y == Catch::Approx(c.dy).margin(0.05));
        CHECK_FALSE(summary.mirrored);
    }
}

TEST_CASE("match_stars copes with missing stars, hot pixels and another exposure",
          "[registration]") {
    FrameSettings settings;
    // A third of the stars are missing, the exposure is half as long and the noise higher.
    for (std::size_t i = 0; i < field().size(); i += 3) {
        settings.missing.push_back(i);
    }
    settings.exposure = 0.5;
    settings.noise = 0.003;
    for (std::size_t k = 0; k < 60; ++k) {
        settings.hot_pixels.push_back({5 + (k * 53) % 310, 7 + (k * 29) % 230});
    }
    const auto truth = starbench::test::similarity_matrix(width, height, 147.0, 1.0, 20.0, -30.0);
    const StarMatch match = match_through(truth, {}, settings);
    // Half the light and more noise leave fewer, less precise stars.
    CHECK(match.pairs.size() > 20);
    CHECK(match.rms_residual < 0.25);
    CHECK(starbench::test::largest_difference(match.transform, truth, width, height) < 0.1);
}

TEST_CASE("match_stars fits affine and projective maps", "[registration]") {
    // A shear and different scales along x and y, as differential refraction gives (much
    // exaggerated), and a slight perspective.
    const std::array<double, 9> affine{0.995, 0.012, 6.0, -0.004, 1.008, -3.5, 0.0, 0.0, 1.0};
    const std::array<double, 9> projective{1.0, 0.01, 2.0, 0.0, 0.99, 3.0, 4e-5, -3e-5, 1.0};
    {
        starbench::StarMatchingOptions options;
        options.model = TransformModel::affine;
        const StarMatch match = match_through(affine, options);
        CHECK(match.rms_residual < 0.12);
        CHECK(starbench::test::largest_difference(match.transform, affine, width, height) < 0.06);
        options.model = TransformModel::similarity;
        const StarMatch similar = match_through(affine, options);
        CHECK(similar.rms_residual > 3.0 * match.rms_residual);
    }
    {
        starbench::StarMatchingOptions options;
        options.model = TransformModel::projective;
        const StarMatch match = match_through(projective, options);
        CHECK(match.transform.model == TransformModel::projective);
        CHECK(match.rms_residual < 0.12);
        CHECK(starbench::test::largest_difference(match.transform, projective, width, height) <
              0.08);
        options.model = TransformModel::affine;
        const StarMatch affine_match = match_through(projective, options);
        CHECK(affine_match.rms_residual > 2.0 * match.rms_residual);
    }
}

TEST_CASE("match_stars finds mirror images only when allowed", "[registration]") {
    // Mirrored about the vertical line through the centre, and turned a little.
    const auto turn = starbench::test::similarity_matrix(width, height, 10.0, 1.0, 3.0, -2.0);
    const std::array<double, 9> flip{-1.0, 0.0, static_cast<double>(width), 0.0, 1.0, 0.0, 0.0,
                                     0.0,  1.0};
    std::array<double, 9> mirrored{};
    for (std::size_t r = 0; r < 3; ++r) {
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t k = 0; k < 3; ++k) {
                mirrored[r * 3 + c] += turn[r * 3 + k] * flip[k * 3 + c];
            }
        }
    }
    starbench::StarMatchingOptions options;
    CHECK_THROWS_WITH(match_through(mirrored, options), ContainsSubstring("no match"));
    options.allow_mirrored = true;
    for (const TransformModel model : {TransformModel::similarity, TransformModel::affine}) {
        options.model = model;
        const StarMatch match = match_through(mirrored, options);
        CHECK(starbench::test::largest_difference(match.transform, mirrored, width, height) < 0.06);
        CHECK(starbench::summarise_transform(match.transform, width, height).mirrored);
    }
}

TEST_CASE("match_stars fits an affine map where the pairs are too few for a projective one",
          "[registration]") {
    // 14 bright stars, all inside the frame.
    const std::vector<FieldStar> sparse =
        starbench::test::star_field(width, height, 14, 31, -20.0, 3.0, 20.0);
    const StarMeasurement reference =
        starbench::measure_stars(starbench::test::render_frame(sparse, FrameSettings{}));
    const auto truth = starbench::test::similarity_matrix(width, height, 20.0, 1.0, 6.0, -4.0);
    FrameSettings settings;
    settings.transform = starbench::test::matrix_transform(truth);
    const StarMeasurement frame =
        starbench::measure_stars(starbench::test::render_frame(sparse, settings));
    const StarMatch match = starbench::match_stars(reference, frame);
    CHECK(match.pairs.size() >= 6);
    CHECK(match.pairs.size() < 20);
    CHECK(match.transform.model == TransformModel::affine);
    CHECK(starbench::test::largest_difference(match.transform, truth, width, height) < 0.1);
}

TEST_CASE("match_stars says why it fails", "[registration]") {
    // Too few stars.
    const std::vector<FieldStar> three{{50.0, 60.0, 5.0}, {200.0, 100.0, 5.0}, {120.0, 200.0, 5.0}};
    const StarMeasurement few =
        starbench::measure_stars(starbench::test::render_frame(three, FrameSettings{}));
    CHECK_THROWS_WITH(starbench::match_stars(reference_stars(), few),
                      ContainsSubstring("too few stars: 3 stars were found in the frame") &&
                          ContainsSubstring("at least 6 pairs"));
    // Another part of the sky.
    const std::vector<FieldStar> other = starbench::test::star_field(width, height, 220, 99);
    const StarMeasurement elsewhere =
        starbench::measure_stars(starbench::test::render_frame(other, FrameSettings{}));
    CHECK_THROWS_WITH(starbench::match_stars(reference_stars(), elsewhere),
                      ContainsSubstring("no match: no transformation pairs at least 6 stars"));
    // A scale outside the tolerance.
    const auto larger = starbench::test::similarity_matrix(width, height, 0.0, 1.3, 0.0, 0.0);
    CHECK_THROWS_WITH(match_through(larger), ContainsSubstring("no match"));
    starbench::StarMatchingOptions options;
    options.scale_tolerance = 0.4;
    CHECK(match_through(larger, options).pairs.size() > 30);
    // Options.
    options = {};
    options.minimum_pairs = 2;
    CHECK_THROWS_AS(starbench::match_stars(reference_stars(), reference_stars(), options),
                    starbench::ParameterError);
    options = {};
    options.model = TransformModel::projective;
    options.minimum_pairs = 3;
    CHECK_THROWS_AS(starbench::match_stars(reference_stars(), reference_stars(), options),
                    starbench::ParameterError);
    options = {};
    options.match_radius = 0.0;
    CHECK_THROWS_AS(starbench::match_stars(reference_stars(), reference_stars(), options),
                    starbench::ParameterError);
}

TEST_CASE("match_stars keeps a match radius below half a pixel", "[registration]") {
    // The stars where a shift of 12.3 and -7.8 pixels puts them, without an error, and one of them
    // 0.4 pixels off: outside the radius, so that it makes no pair.
    StarMeasurement moved = reference_stars();
    for (starbench::MeasuredStar& star : moved.stars) {
        star.x += 12.3;
        star.y -= 7.8;
    }
    moved.stars[3].x += 0.4;
    starbench::StarMatchingOptions options;
    options.match_radius = 0.3;
    options.distortion = true;
    const StarMatch match = starbench::match_stars(reference_stars(), moved, options);
    CHECK(match.pairs.size() == moved.stars.size() - 1);
    CHECK(match.max_residual < 1e-6);
    const starbench::ChannelAlignment channel =
        starbench::fit_channel(reference_stars(), moved, match.transform, width, height, options);
    CHECK(channel.pairs == moved.stars.size() - 1);
    CHECK(channel.shift_x == Catch::Approx(0.0).margin(1e-6));
}

namespace {

/// A wide field, dense enough that a strip of a frame holds many stars: about one star per
/// 1000 pixels over a reference of 1200 x 800 pixels and 1100 pixels around it.
constexpr std::size_t wide_width = 1200;
constexpr std::size_t wide_height = 800;

const std::vector<FieldStar>& wide_field() {
    static const std::vector<FieldStar> stars =
        starbench::test::star_field(wide_width, wide_height, 10200, 31, 1100.0);
    return stars;
}

StarMeasurement wide_stars(const std::vector<FieldStar>& stars, const std::array<double, 9>& matrix,
                           unsigned seed) {
    FrameSettings settings;
    settings.width = wide_width;
    settings.height = wide_height;
    settings.transform = starbench::test::matrix_transform(matrix);
    settings.seed = seed;
    return starbench::measure_stars(starbench::test::render_frame(stars, settings));
}

/// The largest distance between the images of the points of a grid (every 8 pixels) over the
/// part x0 to x1, y0 to y1 of the reference under two transformations.
double largest_difference_within(const FrameTransform& fitted, const std::array<double, 9>& truth,
                                 double x0, double x1, double y0, double y1) {
    FrameTransform true_transform;
    true_transform.matrix = truth;
    double largest = 0.0;
    for (double y = y0; y <= y1; y += 8.0) {
        for (double x = x0; x <= x1; x += 8.0) {
            const auto a = fitted.apply(x, y);
            const auto b = true_transform.apply(x, y);
            const double difference = std::hypot(a[0] - b[0], a[1] - b[1]);
            if (!std::isfinite(difference)) {
                // std::max would pass a NaN over.
                return std::numeric_limits<double>::infinity();
            }
            largest = std::max(largest, difference);
        }
    }
    return largest;
}

} // namespace

TEST_CASE("match_stars does not match two different fields of some hundred stars",
          "[registration]") {
    // Stars spread at random, 400 a list: each seed gave a match of seven or eight pairs while
    // the winner of the search was judged as if it were the only transformation tried.
    for (const unsigned seed : {104U, 2304U, 2444U, 3923U, 4851U, 5544U, 5594U, 5673U, 5755U}) {
        // The engine's numbers alone, so that every standard library gives the same lists.
        std::mt19937 engine(seed);
        const auto unit = [&] { return static_cast<double>(engine()) / 4294967296.0; };
        StarMeasurement reference;
        StarMeasurement frame;
        reference.width = frame.width = 3000;
        reference.height = frame.height = 2000;
        for (std::size_t i = 0; i < 400; ++i) {
            for (StarMeasurement* list : {&reference, &frame}) {
                starbench::MeasuredStar star;
                star.x = 3000.0 * unit();
                star.y = 2000.0 * unit();
                const double u = unit();
                star.signal_to_noise = 5.0 + 300.0 * u * u * u;
                star.flux = 1.0;
                list->stars.push_back(star);
            }
        }
        INFO("seed " << seed);
        CHECK_THROWS_WITH(starbench::match_stars(reference, frame, {}),
                          ContainsSubstring("no match"));
    }
}

TEST_CASE("match_stars finds frames that overlap the reference only partly", "[registration]") {
    const StarMeasurement reference = wide_stars(
        wide_field(),
        starbench::test::similarity_matrix(wide_width, wide_height, 0.0, 1.0, 0.0, 0.0), 1);
    struct Case {
        double degrees;
        double overlap;
    };
    // A third, a fifth and less than a sixth of the reference, turned by 180 degrees as across
    // a meridian flip, and a sixth side by side as the panels of a mosaic.
    const Case c =
        GENERATE(Case{180.0, 0.33}, Case{180.0, 0.2}, Case{180.0, 0.15}, Case{0.0, 0.15});
    CAPTURE(c.degrees, c.overlap);
    const double field_width = static_cast<double>(wide_width);
    const double field_height = static_cast<double>(wide_height);
    // The frame shows the reference's columns from dx on (both for 0 and 180 degrees), shifted
    // a little along y as well.
    const double dx = (1.0 - c.overlap) * field_width;
    const double dy = 23.0;
    const auto truth = starbench::test::similarity_matrix(wide_width, wide_height, c.degrees, 1.0,
                                                          c.degrees == 0.0 ? -dx : dx,
                                                          c.degrees == 0.0 ? -dy : dy);
    const StarMatch match = starbench::match_stars(reference, wide_stars(wide_field(), truth, 2));
    CHECK(match.pairs.size() > 60);
    CHECK(largest_difference_within(match.transform, truth, dx, field_width, dy, field_height) <
          0.1);

    // Another part of the sky of the same density still fails, and says why it may.
    const std::vector<FieldStar> other =
        starbench::test::star_field(wide_width, wide_height, 10200, 77, 1100.0);
    CHECK_THROWS_WITH(starbench::match_stars(reference, wide_stars(other, truth, 3)),
                      ContainsSubstring("no match") &&
                          ContainsSubstring("overlap the reference too little"));
}

TEST_CASE("measure_stars and match_stars keep their stars among many hot pixels",
          "[registration]") {
    // Single hot pixels at full scale are sharper than any star; however many there are, they
    // must not set what a star looks like, or the fainter stars are lost.
    FrameSettings settings;
    settings.width = 640;
    settings.height = 480;
    static const std::vector<FieldStar> stars =
        starbench::test::star_field(settings.width, settings.height, 900, 41, 20.0);
    const StarMeasurement clean =
        starbench::measure_stars(starbench::test::render_frame(stars, settings));
    REQUIRE(clean.stars.size() > 400);
    const auto truth = starbench::test::similarity_matrix(settings.width, settings.height, 179.0,
                                                          1.0, 12.5, -7.25);
    for (const std::size_t count : {std::size_t{30}, std::size_t{300}}) {
        CAPTURE(count);
        FrameSettings hot = settings;
        hot.hot_value = 1.0;
        hot.seed = 5;
        for (std::size_t k = 0; k < count; ++k) {
            hot.hot_pixels.push_back({3 + (k * 211) % 634, 3 + (k * 97) % 474});
        }
        const StarMeasurement reference =
            starbench::measure_stars(starbench::test::render_frame(stars, hot));
        // The hot pixels are refused by their width; the stars are those of the clean frame, but
        // for the few whose light a hot pixel falls on (300 hot pixels touch about a tenth).
        CHECK(reference.stars.size() >= clean.stars.size() * 85 / 100);
        CHECK(reference.stars.size() <= clean.stars.size() + 5);
        hot.transform = starbench::test::matrix_transform(truth);
        hot.seed = 6;
        const StarMatch match = starbench::match_stars(
            reference, starbench::measure_stars(starbench::test::render_frame(stars, hot)));
        CHECK(match.pairs.size() > clean.stars.size() / 2);
        CHECK(starbench::test::largest_difference(match.transform, truth, settings.width,
                                                  settings.height) < 0.05);
    }
}

TEST_CASE("A constant distortion leaves the perspective kernel width unchanged", "[registration]") {
    Image frame(32, 16, 1);
    frame.at(8, 4) = 1.0F;
    Image shifted(32, 16, 1);
    shifted.at(12, 4) = 1.0F;
    FrameTransform transform;
    transform.model = TransformModel::projective;
    transform.matrix = {2.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.02, 0.0, 1.0};
    const auto sample = [&](const Image& image) {
        return starbench::resample_frame(image, transform, 12, 12,
                                         starbench::Interpolation::bilinear)
            .at(4, 4);
    };
    const float expected = sample(frame);
    REQUIRE(expected > 0.0F);
    auto correction = std::make_shared<starbench::DistortionModel>();
    correction->affine_x[0] = 4.0;
    transform.distortion = correction;
    CHECK(sample(shifted) == expected);
}

TEST_CASE("resample_frame puts the stars at their reference positions", "[registration]") {
    const auto truth = starbench::test::similarity_matrix(width, height, 61.0, 1.0, 7.3, -4.6);
    FrameSettings settings;
    settings.noise = 0.0005;
    const Image frame = frame_through(truth, 4, settings);
    const StarMatch match =
        starbench::match_stars(reference_stars(), starbench::measure_stars(frame));
    const Image result = starbench::resample_frame(frame, match.transform, width, height);
    REQUIRE(result.width() == width);
    REQUIRE(result.height() == height);
    // The isolated bright stars well inside the frame lie where they lie in the reference.
    std::size_t checked = 0;
    double sum_squares = 0.0;
    const StarMeasurement measured = starbench::measure_stars(result);
    for (const FieldStar& star : field()) {
        if (star.x < 20.0 || star.y < 20.0 || star.x > width - 20.0 || star.y > height - 20.0 ||
            star.flux < 1.0) {
            continue;
        }
        const bool isolated = std::none_of(field().begin(), field().end(), [&](const FieldStar& o) {
            const double d = std::hypot(o.x - star.x, o.y - star.y);
            return d > 0.0 && d < 10.0;
        });
        if (!isolated) {
            continue;
        }
        const auto c = centroid(result, star.x, star.y, 0.1);
        if (!std::isfinite(c[0]) || !std::isfinite(c[1])) {
            // Near the part of the reference that the frame does not cover.
            continue;
        }
        CHECK(std::hypot(c[0] - star.x, c[1] - star.y) < 0.1);
        for (const starbench::MeasuredStar& m : measured.stars) {
            if (std::hypot(m.x - star.x, m.y - star.y) < 1.0) {
                const double d = std::hypot(m.x - star.x, m.y - star.y);
                CHECK(d < 0.06);
                sum_squares += d * d;
                ++checked;
            }
        }
    }
    CHECK(checked > 10);
    CHECK(std::sqrt(sum_squares / static_cast<double>(checked)) < 0.03);
    // The width of the stars is kept up to what the interpolation costs.
    CHECK(measured.median_fwhm == Catch::Approx(3.0).epsilon(0.06));
}

TEST_CASE("resample_frame makes NaN where there is no source and keeps NaN samples local",
          "[registration]") {
    Image frame(40, 30, 2);
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t i = 0; i < frame.plane_size(); ++i) {
            frame.plane(c)[i] =
                0.25F + 0.01F * static_cast<float>(i % 7) + 0.1F * static_cast<float>(c);
        }
    }
    frame.metadata().keywords.push_back({"OBJECT", std::string("test"), ""});
    SECTION("the identity copies the frame") {
        const Image result = starbench::resample_frame(frame, FrameTransform::identity(), 40, 30);
        CHECK(starbench::test::identical(result, frame));
    }
    SECTION("pixels whose source lies outside are NaN") {
        FrameTransform shift;
        shift.matrix = {1.0, 0.0, 10.25, 0.0, 1.0, -5.5, 0.0, 0.0, 1.0};
        const Image result = starbench::resample_frame(frame, shift, 40, 30);
        CHECK(result.channels() == 2);
        CHECK(result.metadata() == frame.metadata());
        for (std::size_t y = 0; y < 30; ++y) {
            for (std::size_t x = 0; x < 40; ++x) {
                const double qx = static_cast<double>(x) + 0.5 + 10.25;
                const double qy = static_cast<double>(y) + 0.5 - 5.5;
                const bool inside = qx >= 0.0 && qx < 40.0 && qy >= 0.0 && qy < 30.0;
                CHECK(std::isnan(result.plane(1)[y * 40 + x]) == !inside);
            }
        }
    }
    SECTION("a NaN sample makes NaN only where the source lies in its pixel") {
        frame.plane(0)[12 * 40 + 20] = std::numeric_limits<float>::quiet_NaN();
        for (const double offset : {0.0, 0.3, 0.5, 0.75}) {
            FrameTransform shift;
            shift.matrix = {1.0, 0.0, offset, 0.0, 1.0, offset, 0.0, 0.0, 1.0};
            for (const starbench::Interpolation interpolation :
                 {starbench::Interpolation::lanczos3, starbench::Interpolation::bicubic,
                  starbench::Interpolation::bilinear}) {
                const Image result = starbench::resample_frame(frame, shift, 40, 30, interpolation);
                std::size_t nan = 0;
                for (std::size_t y = 0; y < 29; ++y) {
                    for (std::size_t x = 0; x < 39; ++x) {
                        const float value = result.plane(0)[y * 40 + x];
                        nan += std::isnan(value) ? 1U : 0U;
                        // Elsewhere the values stay within the range of the samples, for
                        // the clamped kernels widened by the light the clamp changed and gave
                        // back to the pixels near by (sampling/clamped_light.h).
                        const float beyond =
                            interpolation == starbench::Interpolation::bilinear ? 0.0F : 0.003F;
                        if (!std::isnan(value)) {
                            CHECK(value >= 0.25F - beyond);
                            CHECK(value <= 0.31F + beyond);
                        }
                        CHECK_FALSE(std::isnan(result.plane(1)[y * 40 + x]));
                    }
                }
                CHECK(nan == 1);
            }
        }
    }
    SECTION("an interpolation outside the list is refused") {
        CHECK_THROWS_AS(starbench::resample_frame(frame, FrameTransform::identity(), 40, 30,
                                                  static_cast<starbench::Interpolation>(99)),
                        starbench::ParameterError);
    }
}

TEST_CASE("choose_reference takes the sharpest of the frames with many stars", "[registration]") {
    using starbench::ReferenceCandidate;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<ReferenceCandidate> candidates{
        {100, 3.1, 1.05}, {60, 2.0, 1.0}, {95, 2.9, 1.10}, {80, 2.9, 1.02}, {0, nan, nan}};
    // Frame 2 is the sharpest, but has fewer than three quarters of the most stars; of 1, 3 and
    // 4 the smallest FWHM and then elongation wins.
    CHECK(starbench::choose_reference(candidates) == std::optional<std::size_t>(3));
    CHECK_FALSE(starbench::choose_reference(std::vector<ReferenceCandidate>{{0, nan, nan}}));
}

namespace {

/// Writes frames of the field as FITS files: the first as the field is, the others shifted,
/// turned and one by 180 degrees, and returns their paths and true matrices.
struct FrameFiles {
    std::vector<std::filesystem::path> paths;
    std::vector<std::array<double, 9>> truths;
};

FrameFiles write_frames(const std::filesystem::path& directory) {
    FrameFiles files;
    const std::vector<std::array<double, 4>> poses{{0.0, 1.0, 0.0, 0.0},
                                                   {2.5, 1.0, 11.4, -6.2},
                                                   {180.0, 1.0, -3.3, 4.4},
                                                   {-1.2, 1.0, 0.7, 19.0}};
    for (std::size_t k = 0; k < poses.size(); ++k) {
        const auto& pose = poses[k];
        const auto truth =
            starbench::test::similarity_matrix(width, height, pose[0], pose[1], pose[2], pose[3]);
        FrameSettings settings;
        // The second frame is the sharpest.
        settings.fwhm = k == 1 ? 2.6 : 3.0;
        Image image = frame_through(truth, static_cast<unsigned>(10 + k), settings);
        image.metadata().keywords.push_back({"EXPTIME", 60.0, "[s]"});
        image.metadata().keywords.push_back({"CRPIX1", 100.0 + static_cast<double>(k), ""});
        files.paths.push_back(starbench::test::save_frame(
            image, directory / ("light_" + std::to_string(k) + ".fits")));
        files.truths.push_back(truth);
    }
    return files;
}

starbench::RegistrationReport run(const FrameFiles& files, const std::filesystem::path& out,
                                  unsigned threads, std::size_t budget,
                                  const starbench::RegistrationOptions& options = {}) {
    starbench::RegistrationOutput output;
    output.directory = out;
    output.memory_budget = budget;
    starbench::ExecutionContext context;
    context.thread_limit = threads;
    return starbench::register_frames(files.paths, options, output, context);
}

} // namespace

TEST_CASE("register_frames registers files onto the chosen reference", "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_batch");
    const FrameFiles files = write_frames(directory);
    const starbench::RegistrationReport report = run(files, directory / "registered", 0, 1U << 30U);
    REQUIRE(report.registered == 4);
    CHECK(report.failed == 0);
    // The sharpest frame is the reference.
    REQUIRE(report.reference_index == std::optional<std::size_t>(1));
    CHECK(report.reference == files.paths[1]);
    CHECK_THAT(report.reference_reason, ContainsSubstring("smallest median FWHM"));
    CHECK(report.reference_star_count > 80);
    CHECK(report.reference_stars.median_fwhm == Catch::Approx(2.6).epsilon(0.05));

    // The transformation from the reference to frame k is truth_k after the inverse of
    // truth_1.
    const auto& base = files.truths[1];
    for (std::size_t k = 0; k < 4; ++k) {
        const starbench::RegisteredFrame& frame = report.frames[k];
        CAPTURE(k);
        CHECK(frame.status == starbench::RegisteredFrame::Status::registered);
        CHECK(frame.output ==
              directory / "registered" / ("light_" + std::to_string(k) + "_registered.fits"));
        CHECK(frame.is_reference == (k == 1));
        CHECK(frame.measured);
        CHECK(frame.star_count > 80);
        if (k == 1) {
            CHECK(frame.transform.matrix == FrameTransform::identity().matrix);
            continue;
        }
        CHECK(frame.pairs > 50);
        CHECK(frame.rms_residual < 0.12);
        CHECK(frame.max_residual >= frame.rms_residual);
        // Check by the stars: a point of the reference, through the inverse of the reference's
        // pose to the field and on through the frame's pose.
        FrameTransform base_transform;
        base_transform.matrix = base;
        double largest = 0.0;
        for (const FieldStar& star : field()) {
            const auto in_reference = base_transform.apply(star.x, star.y);
            const auto expected =
                FrameTransform{TransformModel::affine, files.truths[k], nullptr}.apply(star.x,
                                                                                       star.y);
            const auto fitted = frame.transform.apply(in_reference[0], in_reference[1]);
            if (in_reference[0] > 0.0 && in_reference[1] > 0.0 && in_reference[0] < width &&
                in_reference[1] < height) {
                largest =
                    std::max(largest, std::hypot(fitted[0] - expected[0], fitted[1] - expected[1]));
            }
        }
        CHECK(largest < 0.08);
        CHECK(frame.warnings.empty());
    }
    CHECK(report.frames[2].summary.rotation == Catch::Approx(177.5).margin(0.05));

    // The results: 32-bit floating point, keywords, HISTORY, the reference's world coordinates.
    const Image reference = starbench::load_image(report.frames[1].output);
    const Image turned = starbench::load_image(report.frames[2].output);
    CHECK(starbench::inspect_image(report.frames[2].output).sample_format ==
          starbench::SampleFormat::float32);
    CHECK(turned.width() == width);
    CHECK(turned.height() == height);
    std::vector<std::string> history;
    double crpix = 0.0;
    double exptime = 0.0;
    for (const starbench::HeaderKeyword& keyword : turned.metadata().keywords) {
        if (keyword.name == "HISTORY") {
            history.push_back(keyword.comment);
        } else if (keyword.name == "CRPIX1") {
            crpix = std::get<double>(keyword.value);
        } else if (keyword.name == "EXPTIME") {
            exptime = std::get<double>(keyword.value);
        }
    }
    CHECK(crpix == 101.0);
    CHECK(exptime == 60.0);
    REQUIRE(history.size() >= 5);
    CHECK(history[0] == "Starbench register: onto light_1.fits");
    // Projective by default, which is affine where the stars show no perspective.
    CHECK_THAT(history[1], ContainsSubstring("affine fit to"));
    CHECK_THAT(history[2], ContainsSubstring("shift "));
    // The line of the resampling is longer than a HISTORY card and goes on in the next.
    CHECK(std::any_of(history.begin(), history.end(), [](const std::string& line) {
        return line.starts_with("resampled with lanczos3, ringing limit 0.3");
    }));
    // Pixels without a source are NaN; the rest is finite.
    std::size_t nan = 0;
    for (const float value : turned.plane(0)) {
        nan += std::isnan(value) ? 1U : 0U;
    }
    CHECK(nan > 0);
    CHECK(nan < width * height / 4);
    // The reference is written as it is, with the HISTORY entries.
    const Image original = starbench::load_image(files.paths[1]);
    CHECK(std::equal(reference.plane(0).begin(), reference.plane(0).end(),
                     original.plane(0).begin()));
}

TEST_CASE("The frames worked on at once share all threads and no more", "[registration]") {
    using starbench::detail::ThreadShares;
    const auto [threads, frames, at_once] = GENERATE(table<unsigned, std::size_t, std::size_t>({
        {32, 36, 17}, // no multiple of the places
        {32, 2, 17},  // fewer frames than places
        {32, 12, 32},
        {32, 40, 32},
        {8, 20, 8},
        {5, 7, 3},
        {4, 9, 1},
        {1, 3, 1},
        {std::numeric_limits<unsigned>::max(), 4, 2},
    }));
    CAPTURE(threads, frames, at_once);
    ThreadShares shares(threads, frames, at_once);
    struct Working {
        std::unique_ptr<ThreadShares::Place> place;
        unsigned threads = 0;
    };
    std::vector<Working> working;
    std::size_t started = 0;
    const auto start = [&] {
        while (started < frames && working.size() < at_once) {
            working.push_back({std::make_unique<ThreadShares::Place>(shares), 0});
            ++started;
            working.back().threads = working.back().place->renew();
        }
    };
    const auto together = [&] {
        std::uint64_t sum = 0;
        for (const Working& frame : working) {
            CHECK(frame.threads >= 1);
            sum += frame.threads;
        }
        return sum;
    };
    start();
    // The first frames have every thread, shared out evenly.
    CHECK(together() == threads);
    const auto [least, most] =
        std::minmax_element(working.begin(), working.end(), [](const Working& a, const Working& b) {
            return a.threads < b.threads;
        });
    CHECK(most->threads - least->threads <= 1);
    // Frames end in a mixed order, others take their places, and the rest take new shares: never
    // more than the threads there are, and all of them once every frame has renewed its share.
    for (std::size_t step = 0; !working.empty(); ++step) {
        working.erase(working.begin() + static_cast<std::ptrdiff_t>((step * 7) % working.size()));
        if (step % 3 == 0 && started < frames) {
            // A frame left out before it takes a share.
            const ThreadShares::Place left_out(shares);
            ++started;
        }
        start();
        CHECK(together() <= threads);
        for (Working& frame : working) {
            frame.threads = frame.place->renew();
            CHECK(together() <= threads);
            CHECK(frame.threads <= 1 + (threads - 1) / working.size());
        }
        if (!working.empty()) {
            CHECK(together() == threads);
        }
    }
    CHECK(started == frames);
}

TEST_CASE("register_frames is the same for every thread count and budget", "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_determinism");
    const FrameFiles files = write_frames(directory);
    starbench::RegistrationOptions options;
    options.reference = files.paths[0];
    const starbench::RegistrationReport first =
        run(files, directory / "a", 1, std::size_t{1} << 30U, options);
    REQUIRE(first.registered == 4);
    std::size_t run_index = 0;
    for (const auto& [threads, budget] : std::vector<std::pair<unsigned, std::size_t>>{
             {2, std::size_t{1} << 30U},
             {3, std::size_t{1} << 30U},
             {7, std::size_t{1} << 30U},
             {0, 1},
             {5, 3'000'000}}) {
        const auto out = directory / ("b" + std::to_string(run_index++));
        const starbench::RegistrationReport other = run(files, out, threads, budget, options);
        REQUIRE(other.registered == 4);
        for (std::size_t k = 0; k < 4; ++k) {
            CHECK(other.frames[k].transform.matrix == first.frames[k].transform.matrix);
            CHECK(other.frames[k].pairs == first.frames[k].pairs);
            CHECK(other.frames[k].rms_residual == first.frames[k].rms_residual);
            CHECK(starbench::test::identical(starbench::load_image(other.frames[k].output),
                                             starbench::load_image(first.frames[k].output)));
        }
    }
    // Without a given reference too.
    const starbench::RegistrationReport chosen_one = run(files, directory / "c1", 1, 1);
    const starbench::RegistrationReport chosen_many = run(files, directory / "c2", 0, 1U << 30U);
    REQUIRE(chosen_one.registered == 4);
    REQUIRE(chosen_many.registered == 4);
    CHECK(chosen_one.reference_index == chosen_many.reference_index);
    for (std::size_t k = 0; k < 4; ++k) {
        CHECK(starbench::test::identical(starbench::load_image(chosen_one.frames[k].output),
                                         starbench::load_image(chosen_many.frames[k].output)));
    }
}

TEST_CASE("register_frames reports frames that fail and keeps to the rules for files",
          "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_rules");
    FrameFiles files = write_frames(directory);
    // A frame without stars and a file that does not exist.
    const Image blank = starbench::test::render_frame({}, FrameSettings{});
    files.paths.push_back(starbench::test::save_frame(blank, directory / "blank.fits"));
    files.paths.push_back(directory / "missing.fits");
    starbench::RegistrationOptions options;
    options.reference = files.paths[0];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    starbench::RegistrationReport report = starbench::register_frames(files.paths, options, output);
    CHECK(report.registered == 4);
    CHECK(report.failed == 2);
    CHECK(report.frames[4].status == starbench::RegisteredFrame::Status::failed);
    CHECK_THAT(report.frames[4].error, ContainsSubstring("blank.fits: too few stars"));
    CHECK(report.frames[5].status == starbench::RegisteredFrame::Status::failed);
    CHECK_THAT(report.frames[5].error, ContainsSubstring("missing.fits"));
    CHECK_FALSE(std::filesystem::exists(directory / "out" / "blank_registered.fits"));

    // Existing results fail unless overwrite.
    files.paths.resize(4);
    report = starbench::register_frames(files.paths, options, output);
    CHECK(report.registered == 0);
    CHECK_THAT(report.frames[2].error, ContainsSubstring("exists already"));
    output.overwrite = true;
    report = starbench::register_frames(files.paths, options, output);
    CHECK(report.registered == 4);

    // stop_on_error leaves the frames that have not started.
    output.overwrite = false;
    output.stop_on_error = true;
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    report = starbench::register_frames(files.paths, options, output, one);
    CHECK(report.failed == 1);
    CHECK(report.frames[1].status == starbench::RegisteredFrame::Status::not_started);

    // Problems of the whole run.
    output = {};
    output.directory = directory;
    output.suffix = "";
    CHECK_THROWS_WITH(starbench::register_frames(files.paths, options, output),
                      ContainsSubstring("suffix"));
    output.suffix = "_registered";
    const auto renamed = directory / "light_0_registered.fits";
    std::filesystem::copy_file(files.paths[0], renamed,
                               std::filesystem::copy_options::overwrite_existing);
    std::vector<std::filesystem::path> with_result = files.paths;
    with_result.push_back(renamed);
    CHECK_THROWS_WITH(starbench::register_frames(with_result, options, output),
                      ContainsSubstring("would be written over the input"));
    CHECK_THROWS_WITH(
        starbench::register_frames(std::vector<std::filesystem::path>{}, options, output),
        ContainsSubstring("empty"));
    options.reference = directory / "missing.fits";
    output.directory = directory / "never";
    CHECK_THROWS_AS(starbench::register_frames(files.paths, options, output),
                    starbench::ImageIoError);
    options.reference = files.paths[0];
    options.matching.minimum_pairs = 1;
    CHECK_THROWS_AS(starbench::register_frames(files.paths, options, output),
                    starbench::ParameterError);
    CHECK_FALSE(std::filesystem::exists(directory / "never"));

    // Cancellation before the start.
    options.matching = {};
    std::atomic<bool> cancel{true};
    starbench::ExecutionContext cancelled;
    cancelled.cancel = &cancel;
    CHECK_THROWS_AS(starbench::register_frames(files.paths, options, output, cancelled),
                    starbench::ProcessCancelled);
}

TEST_CASE("register_frames takes a reference that is not one of the frames", "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_outside");
    const FrameFiles files = write_frames(directory);
    starbench::RegistrationOptions options;
    options.reference = files.paths[3];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    output.format = starbench::FileFormat::fits;
    const std::vector<std::filesystem::path> frames(files.paths.begin(), files.paths.begin() + 3);
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    CHECK(report.registered == 3);
    CHECK_FALSE(report.reference_index);
    CHECK(report.reference_reason == "given");
    for (const auto& frame : report.frames) {
        CHECK_FALSE(frame.is_reference);
        CHECK(frame.pairs > 50);
    }
}

TEST_CASE("register_frames refuses a given reference without stars", "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_blank_reference");
    const FrameFiles files = write_frames(directory);
    const std::filesystem::path blank = starbench::test::save_frame(
        starbench::test::render_frame({}, FrameSettings{}), directory / "blank.fits");
    starbench::RegistrationOptions options;
    options.reference = blank;
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    std::vector<std::filesystem::path> frames = files.paths;
    CHECK_THROWS_WITH(starbench::register_frames(frames, options, output),
                      ContainsSubstring("blank.fits: no stars were found"));
    // One of the frames as the reference.
    frames.push_back(blank);
    CHECK_THROWS_AS(starbench::register_frames(frames, options, output), starbench::ProcessError);
    CHECK_FALSE(std::filesystem::exists(directory / "out"));
}

TEST_CASE("A registered frame has the world coordinate keywords of the reference alone",
          "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_coordinates");
    // RADECSYS and PSi_j are world coordinate keywords too; B_GAIN is none.
    const auto with = [](Image image, const std::string& system, const std::string& name) {
        image.metadata().keywords.push_back({"RADECSYS", system, ""});
        image.metadata().keywords.push_back({"PS1_0", name, ""});
        image.metadata().keywords.push_back({"B_GAIN", name, ""});
        return image;
    };
    const Image reference =
        with(frame_through(starbench::test::similarity_matrix(width, height, 0.0, 1.0, 0.0, 0.0)),
             "ICRS", "reference");
    const Image frame =
        with(frame_through(starbench::test::similarity_matrix(width, height, 2.0, 1.0, 5.0, -3.0)),
             "FK5", "frame");
    const auto values = [](const Image& image, const std::string& name) {
        std::vector<std::string> found;
        for (const starbench::HeaderKeyword& keyword : image.metadata().keywords) {
            if (keyword.name == name) {
                found.push_back(std::get<std::string>(keyword.value));
            }
        }
        return found;
    };
    const auto check = [&](const Image& result) {
        CHECK(values(result, "RADECSYS") == std::vector<std::string>{"ICRS"});
        CHECK(values(result, "PS1_0") == std::vector<std::string>{"reference"});
        CHECK(values(result, "B_GAIN") == std::vector<std::string>{"frame"});
    };
    check(starbench::align_image(reference, frame, {}).image);
    const std::vector<std::filesystem::path> frames{
        starbench::test::save_frame(reference, directory / "reference.fits"),
        starbench::test::save_frame(frame, directory / "frame.fits")};
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    REQUIRE(report.registered == 2);
    check(starbench::load_image(report.frames[1].output));
}

TEST_CASE("A flux calibration follows a frame onto pixels of another size", "[registration]") {
    // A pixel of the reference is 1.05 pixels of the frame wide. The samples keep their surface
    // brightness, so the sum over a star falls by 1.05^2, its zero point by 5 log10(1.05).
    constexpr double scale = 1.05;
    const auto directory = starbench::test::fresh_directory("registration_flux_scale");
    const Image reference =
        frame_through(starbench::test::similarity_matrix(width, height, 0.0, 1.0, 0.0, 0.0));
    Image frame =
        frame_through(starbench::test::similarity_matrix(width, height, 3.0, scale, 4.0, -2.0));
    frame.metadata().keywords.push_back({"PHOTZP", 25.0, ""});
    frame.metadata().keywords.push_back({"FLUXPSCL", 1.6, ""});
    const auto check = [](const Image& result) {
        const auto value = [&](const std::string& name) {
            double found = 0.0;
            for (const starbench::HeaderKeyword& keyword : result.metadata().keywords) {
                found = keyword.name == name ? std::get<double>(keyword.value) : found;
            }
            return found;
        };
        // The scale is measured on the stars.
        CHECK_THAT(value("FLUXPSCL"), Catch::Matchers::WithinAbs(1.6 * scale, 0.002));
        CHECK_THAT(value("PHOTZP"),
                   Catch::Matchers::WithinAbs(25.0 - 5.0 * std::log10(scale), 0.002));
    };
    check(starbench::align_image(reference, frame, {}).image);
    const std::vector<std::filesystem::path> frames{
        starbench::test::save_frame(reference, directory / "reference.fits"),
        starbench::test::save_frame(frame, directory / "frame.fits")};
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    REQUIRE(report.registered == 2);
    check(starbench::load_image(report.frames[1].output));
}

TEST_CASE("The pixel size and scale in the header follow a frame onto pixels of another size",
          "[registration]") {
    const auto directory = starbench::test::fresh_directory("registration_pixel_size");
    // The reference is solved at 1.575 arcseconds per pixel.
    Image reference =
        frame_through(starbench::test::similarity_matrix(width, height, 0.0, 1.0, 0.0, 0.0));
    starbench::WorldCoordinates solution;
    solution.reference = {120.0, 40.0};
    solution.reference_pixel = {160.0, 120.0};
    solution.matrix = {-1.575 / 3600.0, 0.0, 0.0, 1.575 / 3600.0};
    starbench::write_world_coordinates(reference.metadata(), solution);
    const auto with_sizes = [](Image image) {
        image.metadata().keywords.push_back({"XPIXSZ", 3.76, "[um]"});
        image.metadata().keywords.push_back({"YPIXSZ", 3.76, "[um]"});
        image.metadata().keywords.push_back({"PIXSIZE1", std::int64_t{4}, ""});
        image.metadata().keywords.push_back({"PIXSCALE", 1.5, ""});
        image.metadata().keywords.push_back({"SCALE", std::string("1.5 as"), ""});
        image.metadata().keywords.push_back({"FOCALLEN", 517.0, ""});
        return image;
    };
    const auto number = [](const Image& image, const std::string& name) {
        for (const starbench::HeaderKeyword& keyword : image.metadata().keywords) {
            if (keyword.name == name) {
                const auto* whole = std::get_if<std::int64_t>(&keyword.value);
                return whole != nullptr ? static_cast<double>(*whole)
                                        : std::get<double>(keyword.value);
            }
        }
        return std::numeric_limits<double>::quiet_NaN();
    };
    // Both ways a frame is registered: an open image, and files.
    const auto registered = [&](const Image& frame, const std::string& name) {
        const std::vector<std::filesystem::path> frames{
            starbench::test::save_frame(reference, directory / "reference.fits"),
            starbench::test::save_frame(frame, directory / (name + ".fits"))};
        starbench::RegistrationOptions options;
        options.reference = frames[0];
        starbench::RegistrationOutput output;
        output.directory = directory / "out";
        output.overwrite = true;
        const starbench::RegistrationReport report =
            starbench::register_frames(frames, options, output);
        REQUIRE(report.registered == 2);
        return std::vector<Image>{starbench::align_image(reference, frame, {}).image,
                                  starbench::load_image(report.frames[1].output)};
    };

    SECTION("a pixel of the reference is 1.05 pixels of the frame wide") {
        constexpr double scale = 1.05;
        const Image frame = with_sizes(frame_through(
            starbench::test::similarity_matrix(width, height, 3.0, scale, 4.0, -2.0)));
        for (const Image& result : registered(frame, "finer")) {
            using Catch::Matchers::WithinRel;
            CHECK_THAT(number(result, "XPIXSZ"), WithinRel(3.76 * scale, 0.001));
            CHECK_THAT(number(result, "YPIXSZ"), WithinRel(3.76 * scale, 0.001));
            CHECK_THAT(number(result, "PIXSIZE1"), WithinRel(4.0 * scale, 0.001));
            CHECK_THAT(number(result, "PIXSCALE"), WithinRel(1.5 * scale, 0.001));
            CHECK(number(result, "FOCALLEN") == 517.0);
            // The keyword and the solution taken over from the reference say the same.
            const auto carried = starbench::read_world_coordinates(result.metadata()).solution;
            REQUIRE(carried);
            CHECK_THAT(number(result, "PIXSCALE"), WithinRel(carried->pixel_scale(), 0.001));
        }
    }
    SECTION("a shift, a rotation and the error of the fit change nothing") {
        for (const double scale : {1.0, 1.001}) {
            const Image frame = with_sizes(frame_through(
                starbench::test::similarity_matrix(width, height, 25.0, scale, 12.0, -7.0)));
            for (const Image& result : registered(frame, "turned")) {
                CHECK(number(result, "XPIXSZ") == 3.76);
                CHECK(number(result, "YPIXSZ") == 3.76);
                CHECK(number(result, "PIXSIZE1") == 4.0);
                CHECK(number(result, "PIXSCALE") == 1.5);
            }
        }
    }
    SECTION("pixels that are not square on the reference's keep what the header says") {
        const Image frame = with_sizes(frame_through({1.07, 0.0, -5.0, 0.0, 1.03, 3.0, 0, 0, 1}));
        for (const Image& result : registered(frame, "stretched")) {
            CHECK(number(result, "XPIXSZ") == 3.76);
            CHECK(number(result, "PIXSCALE") == 1.5);
        }
    }
}

TEST_CASE("Registration protects a late destination and honours a record veto", "[registration]") {
    const auto root = starbench::test::fresh_directory("registration_late");
    const auto files = write_frames(root);
    starbench::RegistrationOptions options;
    options.reference = files.paths.front();
    starbench::RegistrationOutput output;
    output.directory = root / "out";
    output.before_publish = [](const auto&, const auto& file) {
        starbench::test::write_file(file, "other");
    };
    SECTION("images") {
        const auto report = starbench::register_frames(files.paths, options, output);
        CHECK(report.failed == files.paths.size());
        for (const auto& file : starbench::test::directory_entries(output.directory)) {
            REQUIRE(starbench::test::read_file(output.directory / file) == "other");
        }
    }
    output.write_images = false;
    output.record = "record.json";
    SECTION("record") {
        CHECK_THROWS(starbench::register_frames(files.paths, options, output));
        REQUIRE(starbench::test::read_file(output.directory / output.record) == "other");
    }
    SECTION("veto") {
        output.before_publish = [](const auto&, const auto&) { throw std::runtime_error("veto"); };
        CHECK_THROWS_WITH(starbench::register_frames(files.paths, options, output),
                          ContainsSubstring("veto"));
        CHECK_FALSE(std::filesystem::exists(output.directory / output.record));
    }
}
