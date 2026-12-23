// SPDX-License-Identifier: GPL-3.0-or-later

// Star Alignment in the engine (starbench/registration.h, starbench/registration_record.h), on
// synthetic star fields with known transformations (star_field_support.h): every model through
// align_image, the distortion model against a field with a distortion of known form (and none
// fitted where there is none), the inverse of a transformation, the flux kept by resampling, the
// ringing limit next to bright stars, frames with too few stars, the limits on a frame's
// quality, the registration record and transformations only, the same results for every number
// of threads, cancellation without half-written files, and the registration that Preprocessing
// uses unchanged bit for bit (hashes of its results; bilinear's taken before the distortion
// model, the ringing limit, the quality limits and the record existed, Lanczos-3's and bicubic's
// when the clamp's light was first given back with the ringing limit 0.3 as the default).

#include "frame_test_support.h"
#include "frames/drizzle_geometry.h"
#include "star_field_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/document.h>
#include <starbench/drizzle.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/layer.h>
#include <starbench/layer_transform.h>
#include <starbench/local_normalisation.h>
#include <starbench/process.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FrameTransform;
using starbench::Image;
using starbench::RegisteredFrame;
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

/// FNV-1a over the bits of every sample, channel by channel.
std::uint64_t hash_of(const Image& image) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (const float value : image.plane(c)) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            for (int k = 0; k < 4; ++k) {
                hash ^= (bits >> (8 * k)) & 0xFFU;
                hash *= 1099511628211ULL;
            }
        }
    }
    return hash;
}

#if defined(__linux__) && defined(__x86_64__)
std::uint64_t hash_of(const std::array<double, 9>& matrix) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const double value : matrix) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof bits);
        for (int k = 0; k < 8; ++k) {
            hash ^= (bits >> (8 * k)) & 0xFFU;
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}
#endif

} // namespace

TEST_CASE("the registration of Preprocessing gives the results it gave before",
          "[registration][star_alignment]") {
    // The hashes depend on the mathematical library of the platform (exp, sin), so they are
    // checked where they were taken: Linux on x86-64.
#if defined(__linux__) && defined(__x86_64__)
    const auto directory = starbench::test::fresh_directory("star_alignment_unchanged");
    std::vector<std::filesystem::path> paths;
    const std::vector<std::array<double, 4>> poses{{0.0, 1.0, 0.0, 0.0},
                                                   {2.5, 1.0, 11.4, -6.2},
                                                   {180.0, 1.0, -3.3, 4.4},
                                                   {-1.2, 1.01, 0.7, 9.0}};
    for (std::size_t k = 0; k < poses.size(); ++k) {
        FrameSettings settings;
        settings.transform = starbench::test::matrix_transform(starbench::test::similarity_matrix(
            width, height, poses[k][0], poses[k][1], poses[k][2], poses[k][3]));
        settings.seed = static_cast<unsigned>(40 + k);
        settings.fwhm = k == 1 ? 2.6 : 3.0;
        paths.push_back(
            starbench::test::save_frame(starbench::test::render_frame(field(), settings),
                                        directory / ("light_" + std::to_string(k) + ".fits")));
    }
    for (const auto interpolation :
         {starbench::Interpolation::lanczos3, starbench::Interpolation::bicubic,
          starbench::Interpolation::bilinear}) {
        CAPTURE(starbench::interpolation_identifier(interpolation));
        // As Preprocessing sets them (preprocessing_plan.cpp): model, mirror images and the
        // interpolation; everything else at the defaults.
        starbench::RegistrationOptions options;
        options.matching.model = starbench::TransformModel::projective;
        options.interpolation = interpolation;
        starbench::RegistrationOutput output;
        output.directory =
            directory / ("out_" + std::string(starbench::interpolation_identifier(interpolation)));
        const starbench::RegistrationReport report =
            starbench::register_frames(paths, options, output);
        REQUIRE(report.registered == 4);
        std::uint64_t combined = 0;
        for (const starbench::RegisteredFrame& frame : report.frames) {
            combined = combined * 31U + hash_of(starbench::load_image(frame.output));
            combined = combined * 31U + hash_of(frame.transform.matrix);
        }
        UNSCOPED_INFO("hash " << combined);
        const std::uint64_t expected =
            interpolation == starbench::Interpolation::lanczos3  ? 1447761509099059216ULL
            : interpolation == starbench::Interpolation::bicubic ? 10927695733740630661ULL
                                                                 : 10362206125765264059ULL;
        CHECK(combined == expected);
    }
#endif
}

namespace {

using Map = std::function<std::array<double, 2>(double, double)>;

/// A larger field for the distortion model, which needs many pairs.
constexpr std::size_t wide_width = 640;
constexpr std::size_t wide_height = 480;

const std::vector<FieldStar>& wide_field() {
    static const std::vector<FieldStar> stars =
        starbench::test::star_field(wide_width, wide_height, 900, 7);
    return stars;
}

Image render(const std::vector<FieldStar>& stars, std::size_t w, std::size_t h, const Map& map,
             unsigned seed, FrameSettings settings = {}) {
    settings.width = w;
    settings.height = h;
    settings.transform = map;
    settings.seed = seed;
    return starbench::test::render_frame(stars, settings);
}

Map identity_map() {
    return [](double x, double y) { return std::array<double, 2>{x, y}; };
}

/// The largest and the root mean square distance between the fitted and the true map over a grid
/// of points 8 pixels apart within a margin of the edges of a reference of w x h pixels.
std::array<double, 2> map_error(const FrameTransform& fitted, const Map& truth, std::size_t w,
                                std::size_t h, double margin) {
    double largest = 0.0;
    double squares = 0.0;
    std::size_t count = 0;
    for (double y = margin; y <= static_cast<double>(h) - margin; y += 8.0) {
        for (double x = margin; x <= static_cast<double>(w) - margin; x += 8.0) {
            const auto a = fitted.apply(x, y);
            const auto b = truth(x, y);
            const double d = std::hypot(a[0] - b[0], a[1] - b[1]);
            largest = std::max(largest, d);
            squares += d * d;
            ++count;
        }
    }
    return {largest, std::sqrt(squares / static_cast<double>(count))};
}

/// The distortion of the tests: a smooth cubic field of up to about 1.8 pixels that no
/// projective map can follow, in coordinates of the reference.
std::array<double, 2> distortion_at(double x, double y) {
    const double u = (x - 320.0) / 320.0;
    const double v = (y - 240.0) / 240.0;
    return {1.2 * (u * u - 1.0 / 3.0) * v + 0.6 * u * u * u, 0.9 * u * v * v - 0.4 * v * v * v};
}

/// The true map of the distortion test: the distortion, then a turn by 179.3 degrees and a shift.
Map distorted_map() {
    const auto turn = starbench::test::matrix_transform(
        starbench::test::similarity_matrix(wide_width, wide_height, 179.3, 1.0, 12.0, -7.0));
    return [turn](double x, double y) {
        const auto d = distortion_at(x, y);
        return turn(x + d[0], y + d[1]);
    };
}

std::vector<std::filesystem::path> files_in(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> files;
    if (std::filesystem::exists(directory)) {
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

} // namespace

TEST_CASE("align_image recovers shifts, turns, scales, mirror images, shear and perspective",
          "[registration][star_alignment]") {
    struct Case {
        const char* name;
        std::array<double, 9> matrix;
        TransformModel model;
        bool mirrored;
    };
    const auto similarity = [](double degrees, double scale, double dx, double dy) {
        return starbench::test::similarity_matrix(width, height, degrees, scale, dx, dy);
    };
    const std::vector<Case> cases{
        {"shift", similarity(0.0, 1.0, 7.3, -4.6), TransformModel::similarity, false},
        {"rotation", similarity(33.0, 1.0, -2.1, 3.7), TransformModel::similarity, false},
        {"half turn", similarity(180.0, 1.0, 4.4, 1.2), TransformModel::similarity, false},
        {"scale", similarity(-71.0, 1.03, 1.5, -0.5), TransformModel::similarity, false},
        {"mirror",
         {-1.0, 0.0, 323.4, 0.0, 1.0, 2.2, 0.0, 0.0, 1.0},
         TransformModel::similarity,
         true},
        {"shear",
         {1.01, 0.012, -3.0, -0.008, 0.995, 4.0, 0.0, 0.0, 1.0},
         TransformModel::affine,
         false},
        {"perspective",
         {1.0, 0.01, 2.0, 0.005, 1.0, -1.0, 4e-5, -3e-5, 1.0},
         TransformModel::projective,
         false},
    };
    const Image reference = render(field(), width, height, identity_map(), 1);
    for (const Case& c : cases) {
        CAPTURE(c.name);
        const Map truth = starbench::test::matrix_transform(c.matrix);
        const Image frame = render(field(), width, height, truth, 2);
        starbench::RegistrationOptions options;
        options.matching.model = c.model;
        options.matching.allow_mirrored = c.mirrored;
        const starbench::ImageAlignment aligned = starbench::align_image(reference, frame, options);
        CHECK(aligned.match.pairs.size() > 50);
        CHECK(aligned.summary.mirrored == c.mirrored);
        const auto error = map_error(aligned.match.transform, truth, width, height, 24.0);
        // Sub-pixel: within 0.08 pixels everywhere inside, 0.04 on the whole.
        CHECK(error[0] < 0.08);
        CHECK(error[1] < 0.04);
        CHECK(aligned.image.width() == width);
        CHECK(aligned.image.height() == height);
        // The stars of the aligned image lie where they lie in the reference: the median
        // distance of the stars found in both is below 0.1 pixels.
        const starbench::StarMeasurement found = starbench::measure_stars(aligned.image);
        const starbench::StarMeasurement wanted = starbench::measure_stars(reference);
        std::vector<double> distances;
        for (const starbench::MeasuredStar& m : found.stars) {
            double nearest = 1.0;
            for (const starbench::MeasuredStar& w : wanted.stars) {
                nearest = std::min(nearest, std::hypot(m.x - w.x, m.y - w.y));
            }
            if (nearest < 1.0) {
                distances.push_back(nearest);
            }
        }
        REQUIRE(distances.size() > 20);
        std::nth_element(distances.begin(),
                         distances.begin() + static_cast<std::ptrdiff_t>(distances.size() / 2),
                         distances.end());
        CHECK(distances[distances.size() / 2] < 0.1);
    }
}

TEST_CASE("the distortion model follows a distortion that no matrix can",
          "[registration][star_alignment]") {
    const Map truth = distorted_map();
    const Image reference = render(wide_field(), wide_width, wide_height, identity_map(), 3);
    const Image frame = render(wide_field(), wide_width, wide_height, truth, 4);
    starbench::RegistrationOptions options;
    const starbench::ImageAlignment plain = starbench::align_image(reference, frame, options);
    options.matching.distortion = true;
    const starbench::ImageAlignment corrected = starbench::align_image(reference, frame, options);
    CHECK_FALSE(plain.match.transform.distortion);
    REQUIRE(corrected.match.transform.distortion);
    const auto plain_error = map_error(plain.match.transform, truth, wide_width, wide_height, 40.0);
    const auto corrected_error =
        map_error(corrected.match.transform, truth, wide_width, wide_height, 40.0);
    UNSCOPED_INFO("matrix alone: largest " << plain_error[0] << ", RMS " << plain_error[1]);
    UNSCOPED_INFO("with the model: largest " << corrected_error[0] << ", RMS "
                                             << corrected_error[1]);
    // The matrix alone misses by up to most of a pixel; the model brings the map to within 0.08
    // pixels everywhere inside the stars, 0.03 on the whole.
    CHECK(plain_error[0] > 0.4);
    CHECK(corrected_error[0] < 0.08);
    CHECK(corrected_error[1] < 0.03);
    CHECK(corrected.match.rms_residual < plain.match.rms_residual / 2.0);
    CHECK(corrected.match.rms_without_distortion > corrected.match.rms_residual);
    CHECK(corrected.match.pairs.size() >= plain.match.pairs.size());
    const starbench::DistortionModel& model = *corrected.match.transform.distortion;
    CHECK(model.nodes.size() <= 300);
    CHECK(model.nodes.size() == model.weights.size());
    CHECK(model.largest > 0.3);
    CHECK(model.largest < 2.5);
    // The HISTORY names the model.
    bool named = false;
    for (const starbench::HeaderKeyword& keyword : corrected.image.metadata().keywords) {
        named = named || (keyword.name == "HISTORY" &&
                          keyword.comment.find("thin-plate spline") != std::string::npos);
    }
    CHECK(named);

    SECTION("the inverse of the transformation finds the reference points again") {
        for (double y = 20.0; y < 470.0; y += 37.0) {
            for (double x = 15.0; x < 630.0; x += 41.0) {
                const auto image = corrected.match.transform.apply(x, y);
                const auto back = corrected.match.transform.invert(image[0], image[1]);
                REQUIRE(back);
                CHECK(std::abs((*back)[0] - x) < 1e-7);
                CHECK(std::abs((*back)[1] - y) < 1e-7);
            }
        }
        const auto plain_back = plain.match.transform.invert(100.0, 200.0);
        REQUIRE(plain_back);
        const auto again = plain.match.transform.apply((*plain_back)[0], (*plain_back)[1]);
        CHECK(again[0] == Catch::Approx(100.0).margin(1e-9));
        CHECK(again[1] == Catch::Approx(200.0).margin(1e-9));
    }
}

TEST_CASE("no distortion model is fitted where the stars show none",
          "[registration][star_alignment]") {
    const auto matrix =
        starbench::test::similarity_matrix(wide_width, wide_height, -12.0, 1.0, 5.5, 3.25);
    const Image reference = render(wide_field(), wide_width, wide_height, identity_map(), 5);
    for (const unsigned seed : {6U, 7U, 8U}) {
        CAPTURE(seed);
        const Image frame = render(wide_field(), wide_width, wide_height,
                                   starbench::test::matrix_transform(matrix), seed);
        starbench::RegistrationOptions options;
        const starbench::ImageAlignment plain = starbench::align_image(reference, frame, options);
        options.matching.distortion = true;
        const starbench::ImageAlignment tried = starbench::align_image(reference, frame, options);
        // Noise alone predicts held-out pairs worse than no correction: the matrix alone, the
        // same bit for bit.
        CHECK_FALSE(tried.match.transform.distortion);
        CHECK(tried.match.transform.matrix == plain.match.transform.matrix);
        CHECK(starbench::test::identical(tried.image, plain.image));
    }
}

namespace {

/// The stars of the wide field as a sensor shows them through a map, each with coma: a quarter of
/// its light lies away from the axis of the optics, further out by reach pixels at the farthest
/// corner and by the square of the distance from the axis elsewhere. The axis stands still on the
/// sensor, off its centre.
std::vector<FieldStar> stars_with_coma(const Map& map, double reach) {
    constexpr double axis_x = 0.42 * static_cast<double>(wide_width);
    constexpr double axis_y = 0.56 * static_cast<double>(wide_height);
    const double corner = std::hypot(static_cast<double>(wide_width) - axis_x, axis_y);
    std::vector<FieldStar> stars;
    for (const FieldStar& star : wide_field()) {
        const auto at = map(star.x, star.y);
        const double dx = (at[0] - axis_x) / corner;
        const double dy = (at[1] - axis_y) / corner;
        const double r = std::hypot(dx, dy);
        stars.push_back({at[0], at[1], 0.75 * star.flux});
        stars.push_back({at[0] + reach * r * dx, at[1] + reach * r * dy, 0.25 * star.flux});
    }
    return stars;
}

} // namespace

TEST_CASE("the distortion model follows lopsided stars across a meridian flip only without noise",
          "[registration][star_alignment]") {
    const Map turn = starbench::test::matrix_transform(
        starbench::test::similarity_matrix(wide_width, wide_height, 180.0, 1.0, 6.0, -4.0));
    const auto aligned = [&](double noise, bool distortion) {
        FrameSettings settings;
        settings.noise = noise;
        const Image reference = render(stars_with_coma(identity_map(), 2.0), wide_width,
                                       wide_height, identity_map(), 30, settings);
        const Image frame = render(stars_with_coma(turn, 2.0), wide_width, wide_height,
                                   identity_map(), 31, settings);
        starbench::RegistrationOptions options;
        options.matching.distortion = distortion;
        return starbench::align_image(reference, frame, options);
    };
    const auto error = [&](const starbench::ImageAlignment& alignment) {
        return map_error(alignment.match.transform, turn, wide_width, wide_height, 40.0);
    };

    // Coma pulls the measured places outwards on the sensor, and after the turn the other way.
    // At a usual noise the held-out pairs do not show it: the matrix alone, bit for bit.
    const starbench::ImageAlignment plain = aligned(0.004, false);
    const starbench::ImageAlignment tried = aligned(0.004, true);
    CHECK_FALSE(tried.match.transform.distortion);
    CHECK(tried.match.transform.matrix == plain.match.transform.matrix);

    // Hardly any noise: the model is kept, and it follows the coma, not the sky, so that the map
    // is no nearer to the true one on the whole.
    const starbench::ImageAlignment clean = aligned(0.0001, false);
    const starbench::ImageAlignment followed = aligned(0.0001, true);
    REQUIRE(followed.match.transform.distortion);
    const auto clean_error = error(clean);
    const auto followed_error = error(followed);
    UNSCOPED_INFO("matrix alone: largest " << clean_error[0] << ", RMS " << clean_error[1]);
    UNSCOPED_INFO("with the model: largest " << followed_error[0] << ", RMS " << followed_error[1]);
    CHECK(followed.match.rms_residual < clean.match.rms_residual);
    CHECK(clean_error[1] > 0.05);
    CHECK(followed_error[1] > clean_error[1]);
}

TEST_CASE("resampling keeps the flux of stars", "[registration][star_alignment]") {
    // Isolated bright stars on a flat sky.
    std::vector<FieldStar> stars;
    for (int k = 0; k < 12; ++k) {
        stars.push_back({40.0 + 60.0 * (k % 4) + 0.13 * k, 50.0 + 70.0 * (k / 4) + 0.29 * k,
                         5.0 + static_cast<double>(k)});
    }
    FrameSettings settings;
    settings.noise = 0.0;
    settings.fwhm = 3.2;
    const Image reference = render(stars, width, height, identity_map(), 1, settings);
    const auto flux_at = [](const Image& image, const FieldStar& star) {
        double sum = 0.0;
        for (int dy = -9; dy <= 9; ++dy) {
            for (int dx = -9; dx <= 9; ++dx) {
                const auto px = static_cast<std::size_t>(std::floor(star.x) + dx);
                const auto py = static_cast<std::size_t>(std::floor(star.y) + dy);
                sum += image.plane(0)[py * image.width() + px] - 0.1;
            }
        }
        return sum;
    };
    struct Case {
        double degrees;
        double scale;
        double dx;
        double dy;
    };
    for (const Case c :
         {Case{0.0, 1.0, 0.37, 0.61}, Case{17.0, 1.0, -1.25, 2.5}, Case{-40.0, 1.05, 0.5, 0.5}}) {
        CAPTURE(c.degrees, c.scale);
        FrameTransform transform;
        transform.matrix =
            starbench::test::similarity_matrix(width, height, c.degrees, c.scale, c.dx, c.dy);
        const Image frame = render(
            stars, width, height, starbench::test::matrix_transform(transform.matrix), 1, settings);
        for (const auto interpolation :
             {starbench::Interpolation::lanczos3, starbench::Interpolation::bicubic,
              starbench::Interpolation::bilinear}) {
            for (const double limit : {1.0, 0.3}) {
                CAPTURE(starbench::interpolation_identifier(interpolation), limit);
                const Image result =
                    starbench::resample_frame(frame, transform, width, height,
                                              starbench::ResamplingOptions{interpolation, limit});
                // Bilinear interpolation keeps the flux of a shifted star to 0.1 per cent and of
                // a turned one to 0.5; the kernels that are clamped to the range of their
                // samples lose a little at the peak, at most 1 per cent for stars of this width.
                const bool bilinear = interpolation == starbench::Interpolation::bilinear;
                const double tolerance = !bilinear ? 0.01 : c.degrees == 0.0 ? 0.001 : 0.005;
                for (const FieldStar& star : stars) {
                    const auto in_frame = transform.apply(star.x, star.y);
                    if (in_frame[0] < 14.0 || in_frame[1] < 14.0 || in_frame[0] > width - 14.0 ||
                        in_frame[1] > height - 14.0) {
                        continue;
                    }
                    CAPTURE(star.x, star.y);
                    // The frame's pixels are larger by the scale, so the reference holds the
                    // flux divided by the scale squared.
                    const double expected = star.flux / (c.scale * c.scale);
                    CHECK(flux_at(result, star) == Catch::Approx(expected).epsilon(tolerance));
                    CHECK(flux_at(reference, star) == Catch::Approx(star.flux).epsilon(0.001));
                }
            }
        }
    }
}

TEST_CASE("the ringing limit keeps dark rings next to bright stars shallow",
          "[registration][star_alignment]") {
    // Sharp, bright stars on a sky of 0.1, shifted by half a pixel, which rings the most.
    std::vector<FieldStar> stars;
    for (int k = 0; k < 20; ++k) {
        stars.push_back({30.0 + 64.0 * (k % 5), 30.0 + 56.0 * (k / 5), 3.0});
    }
    FrameTransform half;
    half.matrix = {1.0, 0.0, 0.5, 0.0, 1.0, 0.5, 0.0, 0.0, 1.0};

    SECTION("without noise nothing falls below the sky and the light is kept") {
        FrameSettings settings;
        settings.noise = 0.0;
        settings.fwhm = 1.3;
        const Image frame = render(stars, width, height, identity_map(), 1, settings);
        for (const double limit : {1.0, 0.3, 0.0}) {
            CAPTURE(limit);
            const Image result = starbench::resample_frame(
                frame, half, width, height,
                starbench::ResamplingOptions{starbench::Interpolation::lanczos3, limit});
            float lowest = std::numeric_limits<float>::infinity();
            for (const float value : result.plane(0)) {
                if (std::isfinite(value)) {
                    lowest = std::min(lowest, value);
                }
            }
            CHECK(lowest >= 0.1F - 1e-6F);
            // The light the clamp changed is given back (sampling/clamped_light.h): the inside
            // of the field holds the frame's light. A peak can rise above the brightest sample
            // with it: these stars lie on the corners of four pixels, and the half-pixel shift
            // puts them on a pixel centre, where the truth is brighter than any sample.
            double light = 0.0;
            double frame_light = 0.0;
            for (std::size_t y = 8; y < height - 8; ++y) {
                for (std::size_t x = 8; x < width - 8; ++x) {
                    light += result.plane(0)[y * width + x];
                    frame_light += frame.plane(0)[y * width + x];
                }
            }
            CHECK(light == Catch::Approx(frame_light).epsilon(1e-6));
        }
    }

    SECTION("with noise the dark ring keeps within the stated bound") {
        FrameSettings settings;
        settings.noise = 0.002;
        settings.fwhm = 1.3;
        const Image frame = render(stars, width, height, identity_map(), 9, settings);
        const auto sample = [&](std::size_t x, std::size_t y) {
            return static_cast<double>(frame.plane(0)[y * width + x]);
        };
        // Around each star, the pixels from 1 to 4 pixels away: the half-pixel shift puts the
        // source point of the result's pixel (i, j) on the corner of the frame's pixels i and
        // i + 1, j and j + 1, the four nearest samples; Lanczos-3 reads i - 2 to i + 3.
        struct Darkness {
            std::size_t below_nearest = 0;
            std::size_t beyond_bound = 0;
            double sum_below_sky = 0.0;
            std::size_t pixels = 0;
            double worst_beyond_bound = 0.0;
            double worst_beyond_reach_bound = -1.0;
        };
        // The lower bound the clamp with the limit t holds the result's pixel (i, j) to.
        const auto bound_of = [&](std::size_t i, std::size_t j, double limit) {
            const double nearest =
                std::min({sample(i, j), sample(i + 1, j), sample(i, j + 1), sample(i + 1, j + 1)});
            double support = nearest;
            for (std::size_t y = j - 2; y <= j + 3; ++y) {
                for (std::size_t x = i - 2; x <= i + 3; ++x) {
                    support = std::min(support, sample(x, y));
                }
            }
            return nearest - limit * (nearest - support);
        };
        const auto darkness = [&](const Image& result, double limit) {
            Darkness d;
            for (const FieldStar& star : stars) {
                for (int dy = -5; dy <= 5; ++dy) {
                    for (int dx = -5; dx <= 5; ++dx) {
                        const auto i = static_cast<std::size_t>(std::floor(star.x) + dx);
                        const auto j = static_cast<std::size_t>(std::floor(star.y) + dy);
                        const double r = std::hypot(static_cast<double>(i) + 1.0 - star.x,
                                                    static_cast<double>(j) + 1.0 - star.y);
                        if (r < 1.0 || r > 4.0) {
                            continue;
                        }
                        const double nearest = std::min({sample(i, j), sample(i + 1, j),
                                                         sample(i, j + 1), sample(i + 1, j + 1)});
                        const double value = result.plane(0)[j * width + i];
                        const double bound = bound_of(i, j, limit);
                        // The lowest bound of the pixels within the reach of Lanczos-3 here (3
                        // pixels each way), below which no pixel that gives light can take it.
                        double reach_bound = bound;
                        for (std::size_t y = j - 3; y <= j + 3; ++y) {
                            for (std::size_t x = i - 3; x <= i + 3; ++x) {
                                reach_bound = std::min(reach_bound, bound_of(x, y, limit));
                            }
                        }
                        d.below_nearest += value < nearest - 1e-6 ? 1 : 0;
                        d.beyond_bound += value < bound - 1e-6 ? 1 : 0;
                        d.worst_beyond_bound = std::max(d.worst_beyond_bound, bound - value);
                        d.worst_beyond_reach_bound =
                            std::max(d.worst_beyond_reach_bound, reach_bound - value);
                        d.sum_below_sky += std::max(0.0, 0.1 - value);
                        ++d.pixels;
                    }
                }
            }
            return d;
        };
        const auto resampled = [&](double limit) {
            return starbench::resample_frame(
                frame, half, width, height,
                starbench::ResamplingOptions{starbench::Interpolation::lanczos3, limit});
        };
        const Darkness clamped = darkness(resampled(1.0), 1.0);
        const Darkness limited = darkness(resampled(0.3), 0.3);
        const Darkness none = darkness(resampled(0.0), 0.0);
        // The clamp alone lets Lanczos-3 ring below the four nearest samples next to the
        // stars; with the limit t the first pass holds no value below the lowest of the four
        // nearest samples by more than t times the step down to the lowest sample the kernel
        // reads, and with t = 0 none below the four nearest, as with bilinear interpolation.
        // Giving back the light the clamp made takes a pixel down to the lowest bound of the
        // pixels that take from it, all within the reach, which can lie below its own bound:
        // what holds is that no pixel falls below the lowest bound within its reach. Below its
        // own bound a pixel falls by 0.11 and 0.14 of the noise at most here.
        CHECK(clamped.below_nearest > clamped.pixels / 10);
        CHECK(limited.worst_beyond_reach_bound <= 1e-6);
        CHECK(none.worst_beyond_reach_bound <= 1e-6);
        CHECK(limited.worst_beyond_bound < 0.25 * settings.noise);
        CHECK(none.worst_beyond_bound < 0.25 * settings.noise);
        // The mean darkness below the sky next to the stars falls with the limit.
        CHECK(limited.sum_below_sky < 0.7 * clamped.sum_below_sky);
        CHECK(none.sum_below_sky < limited.sum_below_sky);
    }

    SECTION("a limit of 1 is the clamp alone, bit for bit") {
        FrameSettings settings;
        settings.noise = 0.002;
        settings.fwhm = 1.3;
        const Image frame = render(stars, width, height, identity_map(), 9, settings);
        const starbench::ResamplingOptions one{starbench::Interpolation::lanczos3, 1.0};

        // The first pass, before the clamp's light is given back, against Lanczos-3 written out
        // here: 6 x 6 samples about the corner of four pixels, the weights divided by their sum,
        // the value held to the range of the 36 samples. 1e-6 is some units in the last place of
        // these samples, of up to about 2.
        const auto lanczos = [](double t) {
            const double p = std::numbers::pi * t;
            return 3.0 * std::sin(p) * std::sin(p / 3.0) / (p * p);
        };
        std::array<double, 6> weights{};
        double weight_sum = 0.0;
        for (std::size_t k = 0; k < 6; ++k) {
            weights[k] = lanczos(static_cast<double>(k) - 2.5);
            weight_sum += weights[k];
        }
        const Image first =
            starbench::detail::resample_frame_plain_clamp(frame, half, width, height, one, {});
        double largest = 0.0;
        std::size_t held = 0;
        for (std::size_t j = 2; j + 3 < height; ++j) {
            for (std::size_t i = 2; i + 3 < width; ++i) {
                double sum = 0.0;
                double lowest = std::numeric_limits<double>::infinity();
                double highest = -lowest;
                for (std::size_t l = 0; l < 6; ++l) {
                    for (std::size_t k = 0; k < 6; ++k) {
                        const double sample = frame.at(i + k - 2, j + l - 2);
                        sum += weights[k] * weights[l] * sample;
                        lowest = std::min(lowest, sample);
                        highest = std::max(highest, sample);
                    }
                }
                sum /= weight_sum * weight_sum;
                const double expected = std::clamp(sum, lowest, highest);
                held += expected != sum ? 1U : 0U;
                largest = std::max(largest, std::abs(first.at(i, j) - expected));
            }
        }
        CHECK(held > 100);
        CHECK(largest < 1e-6);

        // The whole, with the light given back, has the bits of the layer transform, which knows
        // no ringing limit, away from the edges, where the two treat what lies beyond the image
        // differently: the kernel and the reach of the light take 3 pixels each.
        const Image limited_to_all = starbench::resample_frame(frame, half, width, height, one);
        starbench::Document document(frame);
        REQUIRE(document.transform_layer(document.active_layer(),
                                         starbench::LayerTransform::translation(-0.5, -0.5),
                                         starbench::Interpolation::lanczos3));
        const Image& moved = *document.layer_at(0).pixels();
        std::size_t different = 0;
        for (std::size_t j = 8; j < height - 8; ++j) {
            for (std::size_t i = 8; i < width - 8; ++i) {
                different += limited_to_all.at(i, j) != moved.at(i, j) ? 1U : 0U;
            }
        }
        CHECK(different == 0);

        // The default options are those of a call without any, and limit more than the clamp.
        const Image by_default = starbench::resample_frame(frame, half, width, height);
        CHECK(starbench::test::identical(
            by_default,
            starbench::resample_frame(frame, half, width, height, starbench::ResamplingOptions{})));
        CHECK_FALSE(starbench::test::identical(by_default, limited_to_all));
        CHECK_THROWS_AS(starbench::resample_frame(
                            frame, half, width, height,
                            starbench::ResamplingOptions{starbench::Interpolation::lanczos3, 1.5}),
                        starbench::ParameterError);
    }
}

TEST_CASE("frames with too few stars fail with the reason", "[registration][star_alignment]") {
    const std::vector<FieldStar> few(field().begin(), field().begin() + 4);
    const Image reference = render(field(), width, height, identity_map(), 1);
    const Image sparse = render(few, width, height, identity_map(), 2);
    try {
        (void)starbench::align_image(reference, sparse, starbench::RegistrationOptions{});
        FAIL("an image with too few stars was aligned");
    } catch (const starbench::ProcessError& error) {
        CHECK_THAT(std::string(error.what()), ContainsSubstring("too few stars"));
    }

    const auto directory = starbench::test::fresh_directory("star_alignment_few");
    const auto good = starbench::test::save_frame(
        render(field(), width, height,
               starbench::test::matrix_transform(
                   starbench::test::similarity_matrix(width, height, 3.0, 1.0, 2.0, 1.0)),
               3),
        directory / "good.fits");
    const auto bad = starbench::test::save_frame(sparse, directory / "sparse.fits");
    const auto first = starbench::test::save_frame(reference, directory / "reference.fits");
    starbench::RegistrationOptions options;
    options.reference = first;
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    const std::vector<std::filesystem::path> frames{first, bad, good};
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    CHECK(report.registered == 2);
    CHECK(report.failed == 1);
    CHECK(report.frames[1].status == RegisteredFrame::Status::failed);
    CHECK_THAT(report.frames[1].error, ContainsSubstring("too few stars"));
    CHECK_FALSE(std::filesystem::exists(report.frames[1].output));
    CHECK(std::filesystem::exists(report.frames[2].output));

    // With a least number of stars the frame is left out, not failed.
    options.acceptance.minimum_stars = 20;
    output.overwrite = true;
    const starbench::RegistrationReport limited =
        starbench::register_frames(frames, options, output);
    CHECK(limited.registered == 2);
    CHECK(limited.failed == 0);
    CHECK(limited.rejected == 1);
    CHECK(limited.frames[1].status == RegisteredFrame::Status::rejected);
    CHECK_THAT(limited.frames[1].error, ContainsSubstring("at least 20 are asked for"));
}

TEST_CASE("frames below the limits of quality are left out", "[registration][star_alignment]") {
    const auto directory = starbench::test::fresh_directory("star_alignment_quality");
    const auto pose = [](double degrees, double dx) {
        return starbench::test::matrix_transform(
            starbench::test::similarity_matrix(width, height, degrees, 1.0, dx, -dx));
    };
    std::vector<std::filesystem::path> frames;
    FrameSettings sharp;
    frames.push_back(starbench::test::save_frame(render(field(), width, height, pose(0.0, 0.0), 1),
                                                 directory / "a_sharp.fits"));
    FrameSettings blurred;
    blurred.fwhm = 5.0;
    frames.push_back(starbench::test::save_frame(
        render(field(), width, height, pose(2.0, 3.0), 2, blurred), directory / "b_blurred.fits"));
    FrameSettings trailed;
    trailed.elongation = 1.5;
    trailed.angle = 0.4;
    frames.push_back(starbench::test::save_frame(
        render(field(), width, height, pose(-1.0, 1.5), 3, trailed), directory / "c_trailed.fits"));
    frames.push_back(starbench::test::save_frame(
        render(field(), width, height, pose(1.0, -2.0), 4, sharp), directory / "d_sharp.fits"));
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    options.acceptance.maximum_fwhm_ratio = 1.4;
    options.acceptance.maximum_elongation = 1.3;
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    CHECK(report.registered == 2);
    CHECK(report.rejected == 2);
    CHECK(report.frames[1].status == RegisteredFrame::Status::rejected);
    CHECK_THAT(report.frames[1].error, ContainsSubstring("times as wide as the reference's"));
    CHECK(report.frames[2].status == RegisteredFrame::Status::rejected);
    CHECK_THAT(report.frames[2].error, ContainsSubstring("elongation"));
    CHECK_FALSE(std::filesystem::exists(directory / "out" / "b_blurred_registered.fits"));

    // A limit on the residual leaves out every frame but the reference when it is tiny.
    options.acceptance = {};
    options.acceptance.maximum_rms_residual = 1e-4;
    output.overwrite = true;
    const starbench::RegistrationReport strict =
        starbench::register_frames(frames, options, output);
    CHECK(strict.registered == 1);
    CHECK(strict.rejected == 3);
    CHECK_THAT(strict.frames[3].error, ContainsSubstring("residual"));

    // Limits outside their ranges are refused.
    options.acceptance = {};
    options.acceptance.maximum_fwhm_ratio = 0.5;
    CHECK_THROWS_AS(starbench::register_frames(frames, options, output), starbench::ParameterError);
}

TEST_CASE("the registration record keeps the transformations", "[registration][star_alignment]") {
    const auto directory = starbench::test::fresh_directory("star_alignment_record");
    std::vector<std::filesystem::path> frames;
    frames.push_back(starbench::test::save_frame(
        render(wide_field(), wide_width, wide_height, identity_map(), 11),
        directory / "frame_0.fits"));
    frames.push_back(starbench::test::save_frame(
        render(wide_field(), wide_width, wide_height, distorted_map(), 12),
        directory / "frame_1.fits"));
    frames.push_back(starbench::test::save_frame(
        render(std::vector<FieldStar>(wide_field().begin(), wide_field().begin() + 3), wide_width,
               wide_height, identity_map(), 13),
        directory / "frame_2.fits"));
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    options.matching.distortion = true;
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    output.record = "registration.json";
    const starbench::RegistrationReport report =
        starbench::register_frames(frames, options, output);
    REQUIRE(report.registered == 2);
    REQUIRE(report.record == directory / "out" / "registration.json");
    REQUIRE(report.frames[1].transform.distortion);

    const starbench::RegistrationRecord record = starbench::read_registration_record(report.record);
    CHECK(record.reference == frames[0]);
    CHECK(record.reference_width == wide_width);
    CHECK(record.reference_height == wide_height);
    REQUIRE(record.frames.size() == 3);
    CHECK(record.frames[0].is_reference);
    CHECK(record.frames[0].status == RegisteredFrame::Status::registered);
    CHECK(record.frames[2].status == RegisteredFrame::Status::failed);
    CHECK_THAT(record.frames[2].error, ContainsSubstring("too few stars"));
    const starbench::RecordedFrame& kept = record.frames[1];
    CHECK(kept.output == report.frames[1].output);
    CHECK(kept.width == wide_width);
    CHECK(kept.pairs == report.frames[1].pairs);
    CHECK(kept.transform.model == report.frames[1].transform.model);
    CHECK(kept.transform.matrix == report.frames[1].transform.matrix);
    REQUIRE(kept.transform.distortion);
    const starbench::DistortionModel& a = *kept.transform.distortion;
    const starbench::DistortionModel& b = *report.frames[1].transform.distortion;
    CHECK(a.nodes == b.nodes);
    CHECK(a.weights == b.weights);
    CHECK(a.affine_x == b.affine_x);
    CHECK(a.bounds == b.bounds);
    // The map read back is the map found, bit for bit.
    for (double y = 0.0; y <= 480.0; y += 60.0) {
        for (double x = 0.0; x <= 640.0; x += 80.0) {
            CHECK(kept.transform.apply(x, y) == report.frames[1].transform.apply(x, y));
        }
    }
    // Writing what was read gives the same text.
    std::string text;
    {
        std::ifstream file(report.record, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    }
    CHECK(starbench::registration_record_text(record) == text);
    CHECK(text.find("\"format\": \"starbench-registration\"") != std::string::npos);

    SECTION("transformations only") {
        starbench::RegistrationOutput only;
        only.directory = directory / "only";
        only.write_images = false;
        only.record = directory / "only.json";
        const starbench::RegistrationReport found =
            starbench::register_frames(frames, options, only);
        CHECK(found.registered == 2);
        CHECK(files_in(directory / "only").empty());
        const starbench::RegistrationRecord transforms =
            starbench::read_registration_record(directory / "only.json");
        CHECK(transforms.frames[1].output.empty());
        CHECK(transforms.frames[1].transform.matrix == report.frames[1].transform.matrix);
        // An existing record is replaced only when results may be replaced.
        try {
            (void)starbench::register_frames(frames, options, only);
            FAIL("an existing record was replaced");
        } catch (const starbench::ProcessError& error) {
            CHECK_THAT(std::string(error.what()), ContainsSubstring("exists already"));
        }
        only.overwrite = true;
        CHECK(starbench::register_frames(frames, options, only).registered == 2);
        // Without a record there would be nothing to keep.
        only.record.clear();
        CHECK_THROWS_AS(starbench::register_frames(frames, options, only),
                        starbench::ParameterError);
    }

    SECTION("texts that are no record are refused") {
        CHECK_THROWS_AS(starbench::parse_registration_record("[]"), starbench::ProcessError);
        CHECK_THROWS_AS(
            starbench::parse_registration_record(R"({"format": "something else", "version": 1})"),
            starbench::ProcessError);
        try {
            (void)starbench::parse_registration_record(
                R"({"format": "starbench-registration", "version": 3})");
            FAIL("a newer version was read");
        } catch (const starbench::ProcessError& error) {
            CHECK_THAT(std::string(error.what()), ContainsSubstring("newer"));
        }
        CHECK_THROWS_AS(starbench::read_registration_record(directory / "missing.json"),
                        starbench::ImageIoError);
    }
}

TEST_CASE("the registration record keeps every integer of an open reference's header exactly",
          "[registration][star_alignment]") {
    starbench::RegistrationRecord record;
    record.reference_image = "Stack";
    record.reference_width = 64;
    record.reference_height = 48;
    const std::vector<std::int64_t> integers{9000000000000001,
                                             -9000000000000001,
                                             std::numeric_limits<std::int64_t>::max(),
                                             std::numeric_limits<std::int64_t>::min(),
                                             0,
                                             -1};
    for (std::size_t k = 0; k < integers.size(); ++k) {
        record.reference_keywords.push_back(
            {"WHOLE" + std::to_string(k), integers[k], "an integer"});
    }
    record.reference_keywords.push_back({"REAL", 9000000000000001.0, ""});
    const std::string text = starbench::registration_record_text(record);
    const starbench::RegistrationRecord read = starbench::parse_registration_record(text);
    REQUIRE(read.reference_keywords.size() == record.reference_keywords.size());
    for (std::size_t k = 0; k < integers.size(); ++k) {
        CAPTURE(k);
        CHECK(read.reference_keywords[k].name == record.reference_keywords[k].name);
        CHECK(read.reference_keywords[k].value == starbench::HeaderValue(integers[k]));
        CHECK(read.reference_keywords[k].comment == "an integer");
    }
    CHECK(read.reference_keywords.back().value == starbench::HeaderValue(9000000000000001.0));
    CHECK(starbench::registration_record_text(read) == text);

    // An integer of a record written as a JSON number reads as before while a double holds it
    // exactly; text that is no integer, or one beyond the range, is refused.
    const auto with_value = [](const std::string& value) {
        return R"({"format": "starbench-registration", "version": 1, "coordinates": "pixels",)"
               R"( "reference": {"path": null, "width": 64, "height": 48, "open_image": "Stack",)"
               R"( "header": [{"name": "WHOLE", "kind": "integer", "value": )" +
               value + R"(, "comment": ""}]}, "frames": []})";
    };
    const starbench::RegistrationRecord number =
        starbench::parse_registration_record(with_value("4503599627370497"));
    REQUIRE(number.reference_keywords.size() == 1);
    CHECK(number.reference_keywords[0].value ==
          starbench::HeaderValue(std::int64_t{4503599627370497}));
    // Below 2^53 in magnitude a number is the one written, of either sign; from 2^53 on the
    // reader may have rounded it (2^53 + 1 reads as 2^53), so it is refused.
    for (const std::int64_t exact : {std::int64_t{9007199254740991}, std::int64_t{-9007199254740991}}) {
        CAPTURE(exact);
        const starbench::RegistrationRecord largest =
            starbench::parse_registration_record(with_value(std::to_string(exact)));
        REQUIRE(largest.reference_keywords.size() == 1);
        CHECK(largest.reference_keywords[0].value == starbench::HeaderValue(exact));
    }
    for (const char* refused : {R"("12a")", R"("")", R"("1.5")", R"("9223372036854775808")",
                                R"("-9223372036854775809")", "2.5", "1e300", "9007199254740992",
                                "-9007199254740992", "9007199254740993", "-9007199254740993"}) {
        CAPTURE(refused);
        CHECK_THROWS_AS(starbench::parse_registration_record(with_value(refused)),
                        starbench::ProcessError);
    }
}

TEST_CASE("Star Alignment gives the same results with every number of threads",
          "[registration][star_alignment]") {
    const auto directory = starbench::test::fresh_directory("star_alignment_threads");
    std::vector<std::filesystem::path> frames;
    frames.push_back(starbench::test::save_frame(
        render(wide_field(), wide_width, wide_height, identity_map(), 21),
        directory / "frame_0.fits"));
    frames.push_back(starbench::test::save_frame(
        render(wide_field(), wide_width, wide_height, distorted_map(), 22),
        directory / "frame_1.fits"));
    frames.push_back(starbench::test::save_frame(
        render(wide_field(), wide_width, wide_height,
               starbench::test::matrix_transform(starbench::test::similarity_matrix(
                   wide_width, wide_height, 2.0, 1.0, -6.0, 4.0)),
               23),
        directory / "frame_2.fits"));
    starbench::RegistrationOptions options;
    options.matching.distortion = true;
    options.ringing_limit = 0.3;
    std::vector<starbench::RegistrationReport> reports;
    std::vector<std::string> records;
    std::size_t run = 0;
    for (const auto& [threads, budget] : std::vector<std::pair<unsigned, std::size_t>>{
             {1, std::size_t{1} << 30U}, {3, 1}, {0, std::size_t{1} << 30U}}) {
        starbench::RegistrationOutput output;
        output.directory = directory / ("run_" + std::to_string(run++));
        output.memory_budget = budget;
        output.record = "registration.json";
        starbench::ExecutionContext context;
        context.thread_limit = threads;
        reports.push_back(starbench::register_frames(frames, options, output, context));
        REQUIRE(reports.back().registered == 3);
        // The record without the folders, which differ.
        starbench::RegistrationRecord record =
            starbench::read_registration_record(reports.back().record);
        for (starbench::RecordedFrame& frame : record.frames) {
            frame.output = frame.output.filename();
        }
        records.push_back(starbench::registration_record_text(record));
    }
    for (std::size_t r = 1; r < reports.size(); ++r) {
        CHECK(reports[r].reference_index == reports[0].reference_index);
        CHECK(records[r] == records[0]);
        for (std::size_t k = 0; k < frames.size(); ++k) {
            CHECK(starbench::test::identical(starbench::load_image(reports[r].frames[k].output),
                                             starbench::load_image(reports[0].frames[k].output)));
        }
    }
    // align_image as well.
    const Image reference = starbench::load_image(frames[0]);
    const Image frame = starbench::load_image(frames[1]);
    starbench::ExecutionContext one;
    one.thread_limit = 1;
    const starbench::ImageAlignment single = starbench::align_image(reference, frame, options, one);
    const starbench::ImageAlignment many = starbench::align_image(reference, frame, options);
    CHECK(starbench::test::identical(single.image, many.image));
}

TEST_CASE("a cancelled Star Alignment leaves no half-written files",
          "[registration][star_alignment]") {
    const auto directory = starbench::test::fresh_directory("star_alignment_cancel");
    std::vector<std::filesystem::path> frames;
    for (unsigned k = 0; k < 6; ++k) {
        frames.push_back(starbench::test::save_frame(
            render(field(), width, height,
                   starbench::test::matrix_transform(starbench::test::similarity_matrix(
                       width, height, static_cast<double>(k), 1.0, 1.0 * k, -0.5 * k)),
                   30 + k),
            directory / ("frame_" + std::to_string(k) + ".fits")));
    }
    starbench::RegistrationOptions options;
    options.reference = frames[0];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    output.record = "registration.json";
    std::atomic<bool> cancel{false};
    starbench::ExecutionContext context;
    context.thread_limit = 1;
    context.cancel = &cancel;
    context.progress = [&](double fraction) {
        if (fraction > 0.3) {
            cancel.store(true);
        }
    };
    CHECK_THROWS_AS(starbench::register_frames(frames, options, output, context),
                    starbench::ProcessCancelled);
    // What is there is complete: results that load, no temporary files, no record.
    const auto written = files_in(directory / "out");
    CHECK(written.size() < frames.size());
    for (const auto& file : written) {
        CAPTURE(file);
        CHECK(file.extension() == ".fits");
        CHECK(starbench::load_image(file).width() == width);
    }
    CHECK_FALSE(std::filesystem::exists(directory / "out" / "registration.json"));
    // Cancelled before it starts, nothing is made.
    cancel.store(true);
    output.directory = directory / "never";
    CHECK_THROWS_AS(starbench::register_frames(frames, options, output, context),
                    starbench::ProcessCancelled);
    CHECK(files_in(directory / "never").empty());
}

TEST_CASE("registration reads snapshots directly and returns images in frame order",
          "[registration][star_alignment]") {
    const std::vector<std::filesystem::path> names{"R", "G", "B"};
    starbench::RegistrationOptions options;
    starbench::RegistrationOutput output;
    output.write_images = false;
    output.return_images = true;
    for (std::size_t i = 0; i < names.size(); ++i) {
        FrameSettings settings;
        const double offset = static_cast<double>(i);
        settings.transform = starbench::test::matrix_transform(
            starbench::test::similarity_matrix(width, height, 0.0, 1.0, 2.0 * offset, -offset));
        settings.seed = static_cast<unsigned>(20 + i);
        settings.fwhm = i == 0 ? 2.6 : 3.0;
        auto& snapshot = options.io.images[names[i]];
        snapshot.pixels = std::make_shared<Image>(starbench::test::render_frame(field(), settings));
        snapshot.metadata.keywords = {{"FILTER", names[i].string(), ""},
                                      {"CRVAL1", 10.0 + offset, ""}};
    }
    const auto& red = *options.io.images.at("R").pixels;
    const auto original = hash_of(red);
    for (const bool automatic : {false, true}) {
        if (automatic) {
            options.reference.reset();
        } else {
            options.reference = names.front();
        }
        const auto report = starbench::register_frames(names, options, output);
        REQUIRE(report.registered == names.size());
        REQUIRE(report.images.size() == names.size());
        CHECK(report.reference_index == 0);
        CHECK(report.record.empty());
        for (std::size_t i = 0; i < names.size(); ++i) {
            REQUIRE(report.images[i]);
            CHECK(report.frames[i].output.empty());
            const auto& image = *report.images[i];
            const auto& keywords = image.metadata().keywords;
            REQUIRE(keywords.size() >= 3);
            CHECK(keywords[0].value == starbench::HeaderValue(names[i].string()));
            CHECK(keywords[1].value == starbench::HeaderValue(10.0));
            const double offset = static_cast<double>(i);
            CHECK(std::abs(report.frames[i].summary.shift_x - 2.0 * offset) < 0.2);
            CHECK(std::abs(report.frames[i].summary.shift_y + offset) < 0.2);
            if (i > 0) {
                const auto aligned = starbench::align_image(
                    red, *options.io.images.at(names[i]).pixels, options);
                CHECK(hash_of(image) == hash_of(aligned.image));
            }
        }
        CHECK(hash_of(*report.images.front()) == original);
        report.images.front()->at(0, 0) = 1.0F;
        CHECK(hash_of(red) == original);
        CHECK(red.metadata().keywords.empty());
    }

    options.reference = names.front();
    options.io.images.at("G").pixels = std::make_shared<Image>(width, height, 1);
    const auto partial = starbench::register_frames(names, options, output);
    REQUIRE(partial.images.size() == names.size());
    CHECK(partial.images.front());
    CHECK_FALSE(partial.images[1]);
    CHECK(partial.images.back());
    CHECK(partial.failed == 1);

    output.return_images = false;
    output.directory = "unused";
    output.record = "registration.json";
    CHECK_THROWS_AS(starbench::register_frames(names, options, output), starbench::ProcessError);
}

TEST_CASE("batch processes share direct frame sources and independent result buffers",
          "[frames][frame_io]") {
    const auto directory = starbench::test::fresh_directory("batch_memory");
    starbench::FrameIO io;
    io.write_files = false;
    std::vector<std::filesystem::path> keys;
    const auto stars = starbench::test::star_field(200, 150, 120, 5);
    for (unsigned i = 0; i < 5; ++i) {
        FrameSettings settings;
        settings.width = 200;
        settings.height = 150;
        settings.seed = 20 + i;
        settings.fwhm = 2.8;
        keys.emplace_back("open/channel" + std::to_string(i) + ".fits");
        io.images[keys.back()].pixels =
            std::make_shared<Image>(starbench::test::render_frame(stars, settings));
    }
    const auto& original = *io.images.at(keys.front()).pixels;
    const auto before = hash_of(original);
    const std::vector<std::filesystem::path> one{keys.front()};
    std::vector<std::vector<Image>> outputs(keys.size());
    io.receive = [&](std::size_t row, const std::filesystem::path&, Image result) {
        outputs.at(row).push_back(std::move(result));
    };
    starbench::CalibrationOptions calibration;
    calibration.measure_noise = false;
    calibration.master_bias = "master";
    calibration.io = io;
    calibration.io.images["master"].pixels = std::make_shared<Image>(200, 150, 1);
    const auto calibrated = starbench::calibrate_frames(one, calibration, {});
    REQUIRE(outputs.front().size() == 1);
    CHECK(calibrated.frames.front().output.empty());
    outputs.front().clear();

    starbench::FrameCombinationOptions combination;
    combination.io = calibration.io;
    combination.subtract = calibration.master_bias;
    const auto combined = starbench::combine_frames(keys, combination);
    CHECK(combined.image.width() == original.width());

    starbench::CosmeticCorrectionOptions cosmetic;
    cosmetic.detect = true;
    cosmetic.io = io;
    const auto corrected = starbench::cosmetic_correct_frames(one, cosmetic, {});
    CHECK(corrected.corrected == 1);
    REQUIRE(outputs.front().size() == 1);
    outputs.front().clear();

    starbench::DebayerOptions debayer;
    debayer.io = io;
    debayer.io.images.at(keys.front()).metadata.keywords.push_back(
        {"BAYERPAT", std::string("RGGB"), ""});
    starbench::DebayerOutput rgb;
    rgb.kind = starbench::DebayerOutputKind::both;
    const auto colour = starbench::debayer_frames(one, debayer, rgb);
    CHECK(colour.frames.front().outputs.empty());
    REQUIRE(outputs.front().size() == 4);
    CHECK(outputs.front().front().channels() == 3);
    outputs.front().clear();

    starbench::RegistrationOptions registration;
    registration.io = io;
    const auto registered = starbench::register_frames(keys, registration, {});
    REQUIRE(registered.registered == keys.size());
    for (auto& row : outputs) {
        REQUIRE(row.size() == 1);
        row.clear();
    }
    starbench::LocalNormalisationOptions local;
    local.io = io;
    local.reference = starbench::NormalisationReference::file;
    local.reference_file = keys.front();
    local.match_brightness = false;
    local.scale = 64;
    const auto normalised = starbench::compute_local_normalisation(keys, local);
    REQUIRE(normalised.normalised == keys.size());
    for (auto& row : outputs) {
        REQUIRE(row.size() == 1);
        row.clear();
    }

    starbench::IntegrationOptions integration;
    integration.io = io;
    integration.temporary_directory = directory / "absent";
    const auto stack = starbench::integrate_frames(keys, integration);
    CHECK(stack.report.options.io.images.empty());
    starbench::DrizzleOptions drizzle;
    drizzle.integration.io = io;
    drizzle.integration.temporary_directory = integration.temporary_directory;
    const auto result =
        starbench::drizzle_frames(starbench::registration_record(registered), {}, drizzle);
    CHECK(result.report.included == keys.size());
    CHECK(result.report.first_pass);
    CHECK(result.report.temporary_bytes == 0);
    CHECK_FALSE(std::filesystem::exists(integration.temporary_directory));

    auto mixed = keys;
    mixed.front() = starbench::test::save_frame(original, directory / "file.fits");
    const auto second = starbench::integrate_frames(mixed, integration);
    CHECK(hash_of(stack.image) == hash_of(second.image));
    registration.io.write_files = true;
    starbench::RegistrationOutput destination;
    destination.directory = directory / "registered";
    const auto both = starbench::register_frames(mixed, registration, destination);
    REQUIRE(both.registered == keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        REQUIRE(outputs[i].size() == 1);
        CHECK(hash_of(starbench::load_image(both.frames[i].output)) == hash_of(outputs[i].front()));
    }
    CHECK(hash_of(original) == before);
}
