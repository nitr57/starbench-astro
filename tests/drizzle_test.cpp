// SPDX-License-Identifier: GPL-3.0-or-later

// The drizzle integration (starbench/drizzle.h) on synthetic truth (drizzle_support.h): the
// overlap of a drop with a pixel against a brute-force count and the distortion path against the
// exact inverse; uniform frames and the analytic coverage, the weighted mean; stars narrower than
// those of registration and integration, at their places and with their flux; colour mosaics
// against the truth with a pattern offset; a trail and hot pixels rejected while faint signal
// stays; groups of frames that the integration keeps kept, and a lone outlier's share taken out
// of the spread of the samples it was made of; the rejection against its plain form; holes
// reported; frames that do not fit the record; the header; and the same bits for every number of
// threads and memory budget, cancellation and special values.

#include "drizzle_support.h"
#include "frame_test_support.h"
#include "star_field_support.h"
#include "test_support.h"

#include "frames/drizzle_geometry.h"
#include "frames/drizzle_rejection.h"
#include "frames/drizzle_vector.h"
#include "frames/integration_device.h"
#include "frames/integration_frames.h"
#include "frames/resampling_kernel.h"
#include "sampling/interpolation.h"

#include <starbench/colour_filter_array.h>
#include <starbench/drizzle.h>
#include <starbench/flux_scale.h>
#include <starbench/frame_commands.h>
#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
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
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::DrizzleOptions;
using starbench::FrameTransform;
using starbench::Image;
using starbench::test::Scene;
using starbench::test::SceneFrame;

namespace {

constexpr std::size_t width = 96;
constexpr std::size_t height = 80;

bool same_bits(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    for (std::size_t c = 0; c < a.channels(); ++c) {
        if (std::memcmp(a.plane(c).data(), b.plane(c).data(), a.plane(c).size_bytes()) != 0) {
            return false;
        }
    }
    return true;
}

DrizzleOptions plain_options() {
    DrizzleOptions options;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.rejection_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    options.integration.rejection = starbench::IntegrationRejection::none;
    options.integration.range_low = false;
    return options;
}

/// A field of stars on a grid away from the edges, with two resolved structures.
Scene star_scene(double sigma, std::array<double, 3> warm = {1.0, 1.0, 1.0},
                 std::array<double, 3> cold = {1.0, 1.0, 1.0}) {
    Scene scene;
    std::mt19937 generator(7);
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 4; ++column) {
            starbench::test::TruthStar star;
            star.x = 14.0 + 22.0 * column + static_cast<double>(generator() % 1000) / 1000.0;
            star.y = 14.0 + 25.0 * row + static_cast<double>(generator() % 1000) / 1000.0;
            star.flux = 0.4 + 0.1 * (row * 4 + column) / 11.0;
            star.sigma = sigma;
            star.colour = (row + column) % 2 == 0 ? warm : cold;
            scene.stars.push_back(star);
        }
    }
    scene.blobs.push_back({30.0, 40.0, 0.03, 5.0, {0.3, 0.6, 1.0}});
    scene.blobs.push_back({70.0, 30.0, 0.02, 3.0, {1.0, 0.5, 0.2}});
    return scene;
}

/// Second moments of a star within radius (in pixels of the image) about its centroid, the sky
/// the median of the ring from 2 to 3 radii.
struct Spot {
    double x = 0.0;
    double y = 0.0;
    double flux = 0.0;
    double fwhm = 0.0;
};

Spot measure(const Image& image, std::size_t channel, double x, double y, double radius) {
    const auto plane = image.plane(channel);
    const auto w = static_cast<std::int64_t>(image.width());
    const auto h = static_cast<std::int64_t>(image.height());
    std::vector<double> ring;
    const auto reach = static_cast<std::int64_t>(std::ceil(3.0 * radius));
    for (std::int64_t j = static_cast<std::int64_t>(y) - reach;
         j <= static_cast<std::int64_t>(y) + reach; ++j) {
        for (std::int64_t i = static_cast<std::int64_t>(x) - reach;
             i <= static_cast<std::int64_t>(x) + reach; ++i) {
            if (i < 0 || j < 0 || i >= w || j >= h) {
                continue;
            }
            const double r =
                std::hypot(static_cast<double>(i) + 0.5 - x, static_cast<double>(j) + 0.5 - y);
            if (r >= 2.0 * radius && r <= 3.0 * radius &&
                std::isfinite(plane[static_cast<std::size_t>(j * w + i)])) {
                ring.push_back(plane[static_cast<std::size_t>(j * w + i)]);
            }
        }
    }
    const double sky = starbench::test::median_of(ring);
    Spot spot{x, y, 0.0, 0.0};
    for (int round = 0; round < 3; ++round) {
        double sum = 0.0;
        double sx = 0.0;
        double sy = 0.0;
        double sxx = 0.0;
        for (std::int64_t j = static_cast<std::int64_t>(spot.y) - reach;
             j <= static_cast<std::int64_t>(spot.y) + reach; ++j) {
            for (std::int64_t i = static_cast<std::int64_t>(spot.x) - reach;
                 i <= static_cast<std::int64_t>(spot.x) + reach; ++i) {
                if (i < 0 || j < 0 || i >= w || j >= h) {
                    continue;
                }
                const double px = static_cast<double>(i) + 0.5;
                const double py = static_cast<double>(j) + 0.5;
                const double dx = px - spot.x;
                const double dy = py - spot.y;
                if (std::hypot(dx, dy) > radius) {
                    continue;
                }
                // A hole counts as sky.
                const double sample = plane[static_cast<std::size_t>(j * w + i)];
                const double v = std::isfinite(sample) ? sample - sky : 0.0;
                sum += v;
                sx += v * px;
                sy += v * py;
                sxx += v * (dx * dx + dy * dy);
            }
        }
        const double cx = sx / sum;
        const double cy = sy / sum;
        spot.flux = sum;
        spot.fwhm =
            2.0 * std::sqrt(2.0 * std::log(2.0)) * std::sqrt(std::max(sxx / sum, 0.0) / 2.0);
        spot.x = cx;
        spot.y = cy;
    }
    return spot;
}

/// The frames of the star test: sixteen, dithered, turned, two across the meridian, of stars
/// with a standard deviation of 0.4 pixels (a FWHM of 0.94 pixels), far too small for the
/// pixels: the case drizzle is made for.
struct StarFrames {
    Scene scene;
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
};

const StarFrames& star_frames() {
    static const StarFrames set = [] {
        StarFrames s;
        s.scene = star_scene(0.4);
        std::mt19937 generator(11);
        const auto uniform = [&](double low, double high) {
            return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
        };
        for (unsigned k = 0; k < 16; ++k) {
            double degrees = k == 0 ? 0.0 : uniform(-2.0, 2.0);
            if (k == 5 || k == 11) {
                degrees += 180.0;
            }
            FrameTransform transform =
                k == 0 ? FrameTransform::identity()
                       : starbench::test::similarity(width, height, degrees, uniform(-3.0, 3.0),
                                                     uniform(-3.0, 3.0));
            SceneFrame frame;
            frame.width = width;
            frame.height = height;
            frame.transform = transform;
            frame.noise = 0.002;
            frame.seed = 100 + k;
            s.frames.push_back(starbench::test::render_scene(s.scene, frame));
            s.transforms.push_back(transform);
        }
        return s;
    }();
    return set;
}

std::vector<std::filesystem::path> files_in(const std::filesystem::path& folder) {
    // With error codes: files may come and go while the drizzle runs.
    std::vector<std::filesystem::path> files;
    std::error_code error;
    std::filesystem::recursive_directory_iterator entry(folder, error);
    for (; !error && entry != std::filesystem::recursive_directory_iterator();
         entry.increment(error)) {
        files.push_back(entry->path());
    }
    return files;
}

} // namespace

TEST_CASE("the overlap of a drop with a pixel equals a fine count", "[drizzle]") {
    std::mt19937 generator(3);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    double worst = 0.0;
    for (int trial = 0; trial < 60; ++trial) {
        // A square turned, scaled, sheared and seen in perspective.
        const double angle = uniform(0.0, 2.0 * std::numbers::pi);
        const double size = uniform(0.3, 2.5);
        const double shear = uniform(-0.3, 0.3);
        const double px = uniform(-0.02, 0.02);
        const double cx = uniform(2.0, 3.0);
        const double cy = uniform(2.0, 3.0);
        const bool mirrored = trial % 2 == 1;
        starbench::detail::DropQuad quad{};
        const std::array<std::array<double, 2>, 4> unit{
            {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}}};
        for (std::size_t k = 0; k < 4; ++k) {
            const double u = (mirrored ? -1.0 : 1.0) * unit[k][0] + shear * unit[k][1];
            const double v = unit[k][1];
            const double w = 1.0 + px * u;
            const double x = size * (std::cos(angle) * u - std::sin(angle) * v) / w;
            const double y = size * (std::sin(angle) * u + std::cos(angle) * v) / w;
            quad[k] = {cx + x, cy + y};
        }
        double total = 0.0;
        for (std::int64_t y = 0; y < 6; ++y) {
            for (std::int64_t x = 0; x < 6; ++x) {
                const double area = starbench::detail::quad_cell_overlap(quad, x, y);
                total += area;
                // A fine count: the share of 400 x 400 points of the pixel inside the quad.
                constexpr int n = 400;
                int inside = 0;
                for (int sy = 0; sy < n; ++sy) {
                    for (int sx = 0; sx < n; ++sx) {
                        const double qx = static_cast<double>(x) + (sx + 0.5) / n;
                        const double qy = static_cast<double>(y) + (sy + 0.5) / n;
                        int sign = 0;
                        bool in = true;
                        for (std::size_t k = 0; k < 4 && in; ++k) {
                            const auto& a = quad[k];
                            const auto& b = quad[(k + 1) % 4];
                            const double cross =
                                (b[0] - a[0]) * (qy - a[1]) - (b[1] - a[1]) * (qx - a[0]);
                            const int s = cross > 0 ? 1 : -1;
                            if (sign == 0) {
                                sign = s;
                            } else if (s != sign) {
                                in = false;
                            }
                        }
                        inside += in ? 1 : 0;
                    }
                }
                worst = std::max(worst, std::abs(area - inside / static_cast<double>(n * n)));
            }
        }
        CHECK(total == Catch::Approx(starbench::detail::quad_area(quad)).epsilon(1e-12));
    }
    std::cout << "drizzle overlap: largest difference to a count of 400 x 400 points " << worst
              << '\n';
    CHECK(worst < 4e-3);
}

TEST_CASE("the overlap of a disc with a polygon equals a fine count", "[drizzle]") {
    std::mt19937 generator(5);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    double worst = 0.0;
    for (int trial = 0; trial < 60; ++trial) {
        // A quadrilateral of a pixel's corners about the disc's centre, turned and sheared, in
        // either direction: inside the disc, around it, cutting it or apart from it.
        const double radius = uniform(0.2, 1.5);
        const double angle = uniform(0.0, 2.0 * std::numbers::pi);
        const double size = uniform(0.3, 2.5);
        const double shear = uniform(-0.3, 0.3);
        const double cx = uniform(-1.5, 1.5);
        const double cy = uniform(-1.5, 1.5);
        std::array<starbench::detail::DropPoint, 4> quad{};
        const std::array<std::array<double, 2>, 4> unit{
            {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}}};
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t j = trial % 2 == 1 ? 3 - k : k;
            const double u = unit[j][0] + shear * unit[j][1];
            const double v = unit[j][1];
            quad[k] = {cx + size * (std::cos(angle) * u - std::sin(angle) * v),
                       cy + size * (std::sin(angle) * u + std::cos(angle) * v)};
        }
        const double area = starbench::detail::disc_polygon_overlap(radius, quad.data(), 4);
        // A fine count: the share of 800 x 800 points of the disc's square inside both.
        constexpr int n = 800;
        int inside = 0;
        for (int sy = 0; sy < n; ++sy) {
            for (int sx = 0; sx < n; ++sx) {
                const double qx = radius * (2.0 * (sx + 0.5) / n - 1.0);
                const double qy = radius * (2.0 * (sy + 0.5) / n - 1.0);
                if (qx * qx + qy * qy > radius * radius) {
                    continue;
                }
                int sign = 0;
                bool in = true;
                for (std::size_t k = 0; k < 4 && in; ++k) {
                    const auto& a = quad[k];
                    const auto& b = quad[(k + 1) % 4];
                    const double cross = (b[0] - a[0]) * (qy - a[1]) - (b[1] - a[1]) * (qx - a[0]);
                    const int s = cross > 0 ? 1 : -1;
                    if (sign == 0) {
                        sign = s;
                    } else if (s != sign) {
                        in = false;
                    }
                }
                inside += in ? 1 : 0;
            }
        }
        const double counted = 4.0 * radius * radius * inside / static_cast<double>(n * n);
        worst = std::max(worst, std::abs(area - counted) / (radius * radius));
    }
    CHECK(worst < 2e-3);
    // A polygon around the whole disc gives the disc; one apart from it gives nothing.
    const std::array<starbench::detail::DropPoint, 4> around{
        {{-2.0, -2.0}, {2.0, -2.0}, {2.0, 2.0}, {-2.0, 2.0}}};
    CHECK(starbench::detail::disc_polygon_overlap(0.7, around.data(), 4) ==
          Catch::Approx(std::numbers::pi * 0.49).epsilon(1e-14));
    const std::array<starbench::detail::DropPoint, 4> apart{
        {{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}};
    CHECK(starbench::detail::disc_polygon_overlap(0.7, apart.data(), 4) == 0.0);
    CHECK(starbench::detail::disc_polygon_overlap(0.0, around.data(), 4) == 0.0);
}

TEST_CASE("the distortion path follows the exact inverse of the transformation", "[drizzle]") {
    FrameTransform transform = starbench::test::similarity(width, height, 33.0, 2.3, -1.7);
    transform.matrix[6] = 2e-5;
    transform.matrix[7] = -1e-5;
    transform.model = starbench::TransformModel::projective;
    {
        const starbench::detail::FrameToReference map(transform, width, height, {});
        CHECK_FALSE(map.distorted());
        double worst = 0.0;
        for (double y = -0.5; y <= height + 0.5; y += 3.7) {
            for (double x = -0.5; x <= width + 0.5; x += 2.9) {
                const auto exact = *transform.invert(x, y);
                const auto mapped = map(x, y);
                worst = std::max(worst, std::hypot(exact[0] - mapped[0], exact[1] - mapped[1]));
            }
        }
        CHECK(worst < 1e-10);
    }
    // A frame of the size of a camera's with a distortion of up to 3 pixels, turned by 33 degrees
    // so that the edges of the model's bounds cross the frame, at scattered points; then the
    // small frames of the other tests with a distortion as strong over 96 pixels as 3 pixels
    // over a few thousand would never be. The first bound is what drizzle_geometry.h says of the
    // interpolation; the second pins what was measured, 0.063 and 0.064 pixels, since no simple
    // formula gives the error where the spline bends within a cell. No noise enters either.
    struct Case {
        std::size_t width;
        std::size_t height;
        double largest;
        double limit;
    };
    for (const Case& c : {Case{6000, 4000, 3.0, 1e-4}, Case{width, height, 1.5, 0.07}}) {
        CAPTURE(c.width, c.largest);
        FrameTransform distorted = starbench::test::similarity(c.width, c.height, 33.0, 2.3, -1.7);
        distorted.distortion = starbench::test::smooth_distortion(c.width, c.height, c.largest);
        const starbench::detail::FrameToReference map(distorted, c.width, c.height, {});
        CHECK(map.distorted());
        std::mt19937 generator(9);
        double worst = 0.0;
        double moved = 0.0;
        for (int k = 0; k < 20000; ++k) {
            const double x = static_cast<double>(generator() % (c.width * 64 + 65)) / 64.0 - 0.5;
            const double y = static_cast<double>(generator() % (c.height * 64 + 65)) / 64.0 - 0.5;
            const auto exact = *distorted.invert(x, y);
            const auto mapped = map(x, y);
            worst = std::max(worst, std::hypot(exact[0] - mapped[0], exact[1] - mapped[1]));
            // Back through the forward transformation.
            const auto back = distorted.apply(mapped[0], mapped[1]);
            moved = std::max(moved, std::hypot(back[0] - x, back[1] - y));
        }
        std::cout << "drizzle distortion path: frame of " << c.width << " x " << c.height
                  << " pixels, distortion up to " << c.largest
                  << " pixels: largest difference to the exact inverse " << worst
                  << " pixels, round trip " << moved << " pixels\n";
        CHECK(worst < c.limit);
        CHECK(moved < c.limit);
    }
}
TEST_CASE("the first result is resampled as resample_frame's plain clamp resamples within a "
          "float's rounding",
          "[drizzle]") {
    // A frame of three channels with stars, noise and holes, resampled for the first result of
    // the rejection and by resample_frame without giving back the light of the clamp
    // (resample_frame_plain_clamp) with Lanczos-3 and a ringing limit: through the
    // identity, a turn, a turn that shrinks the frame (a wider kernel), a perspective, a
    // distortion, both of them, and a transformation of each channel's own.
    constexpr std::size_t side_x = 120;
    constexpr std::size_t side_y = 90;
    Image frame(side_x, side_y, 3);
    std::mt19937 generator(17);
    std::normal_distribution<double> noise(0.0, 0.01);
    for (std::size_t c = 0; c < 3; ++c) {
        auto plane = frame.plane(c);
        for (std::size_t y = 0; y < side_y; ++y) {
            for (std::size_t x = 0; x < side_x; ++x) {
                double value = 0.1 + 0.02 * static_cast<double>(c) + noise(generator);
                for (const auto& star : {std::array<double, 3>{30.3, 20.6, 0.9},
                                         std::array<double, 3>{71.8, 55.2, 0.4},
                                         std::array<double, 3>{99.5, 70.1, 2.5}}) {
                    const double dx = static_cast<double>(x) + 0.5 - star[0];
                    const double dy = static_cast<double>(y) + 0.5 - star[1];
                    value += star[2] * std::exp(-(dx * dx + dy * dy) / 1.4);
                }
                plane[y * side_x + x] = generator() % 97 == 0
                                            ? std::numeric_limits<float>::quiet_NaN()
                                            : static_cast<float>(value);
            }
        }
    }
    FrameTransform turned = starbench::test::similarity(side_x, side_y, 0.4, 1.3, -0.7);
    FrameTransform shrinking = turned;
    for (const std::size_t k : {0U, 1U, 3U, 4U}) {
        shrinking.matrix[k] *= 1.4;
    }
    FrameTransform perspective = starbench::test::similarity(side_x, side_y, -1.1, -2.2, 0.6);
    perspective.matrix[6] = 2e-4;
    perspective.matrix[7] = -1e-4;
    perspective.model = starbench::TransformModel::projective;
    FrameTransform distorted = turned;
    distorted.distortion = starbench::test::smooth_distortion(side_x, side_y, 1.5);
    // A perspective that shrinks the frame, with a distortion: the matrix alone widens the
    // kernel.
    FrameTransform distorted_perspective = perspective;
    for (const std::size_t k : {0U, 1U, 3U, 4U}) {
        distorted_perspective.matrix[k] *= 1.3;
    }
    distorted_perspective.distortion = starbench::test::smooth_distortion(side_x, side_y, 1.5);
    // Shifts that leave the source points a rounding, or little more, beside the samples: the
    // weight of the sample next to the point must not come from a quotient of tiny numbers.
    const auto shifted = [](double by) {
        FrameTransform transform = FrameTransform::identity();
        transform.matrix[2] = by;
        transform.matrix[5] = -by;
        return transform;
    };
    const std::vector<std::vector<FrameTransform>> cases{{FrameTransform::identity()},
                                                         {turned},
                                                         {shrinking},
                                                         {perspective},
                                                         {distorted},
                                                         {distorted_perspective},
                                                         {turned, perspective, shrinking},
                                                         {shifted(0x1p-53)},
                                                         {shifted(1e-13)},
                                                         {shifted(1e-10)},
                                                         {shifted(1e-7)},
                                                         {shifted(3.0 + 0x1p-50)}};
    double worst = 0.0;
    for (const double limit : {0.3, 1.0}) {
        for (std::size_t n = 0; n < cases.size(); ++n) {
            CAPTURE(limit, n);
            const starbench::ResamplingOptions options{starbench::Interpolation::lanczos3, limit};
            Image expected = starbench::detail::resample_frame_plain_clamp(frame, cases[n][0],
                                                                           side_x, side_y, options);
            for (std::size_t c = 1; c < cases[n].size(); ++c) {
                const Image channel = starbench::detail::resample_frame_plain_clamp(
                    frame, cases[n][c], side_x, side_y, options);
                std::copy(channel.plane(c).begin(), channel.plane(c).end(),
                          expected.plane(c).begin());
            }
            const Image result =
                starbench::detail::resample_first_pass(frame, cases[n], side_x, side_y, limit, {});
            REQUIRE(result.channels() == 3);
            std::size_t different_nan = 0;
            for (std::size_t c = 0; c < 3; ++c) {
                for (std::size_t i = 0; i < side_x * side_y; ++i) {
                    const float a = expected.plane(c)[i];
                    const float b = result.plane(c)[i];
                    if (std::isnan(a) || std::isnan(b)) {
                        different_nan += std::isnan(a) != std::isnan(b) ? 1U : 0U;
                        continue;
                    }
                    worst = std::max(worst, static_cast<double>(std::abs(a - b)) /
                                                std::max(1.0, static_cast<double>(std::abs(a))));
                }
            }
            CHECK(different_nan == 0);
            if (n == 0) {
                CHECK(same_bits(result, frame));
            }
        }
    }
    std::cout << "drizzle first result: largest difference to resample_frame " << worst
              << " of the value\n";
    // A unit in the last place of a float is 1.2e-7 of the value at most.
    CHECK(worst <= 2.4e-7);
}

TEST_CASE("a turned reduction keeps the samples of the kernel and the ringing limit",
          "[registration][drizzle]") {
    namespace detail = starbench::detail;
    const starbench::ResamplingOptions options{starbench::Interpolation::lanczos3, 0.3};
    // A last row that is not 0, 0, 1 but changes no number: every pixel gets its own widening.
    constexpr double slightest = 1e-30;

    // A hollow square of 4 x 4 samples about the source point of the pixel (16, 16). The kernel is
    // widened by 2 along both axes: the ringing limit takes two samples on each side of the
    // point, the square's rim among them. A widening one unit in the last place below 2 leaves
    // it the hollow alone, and the pixel gets 0.269.
    Image hollow(64, 64, 1);
    for (std::size_t y = 31; y <= 34; ++y) {
        for (std::size_t x = 31; x <= 34; ++x) {
            if (x == 31 || x == 34 || y == 31 || y == 34) {
                hollow.at(x, y, 0) = 1.0F;
            }
        }
    }
    // Twice the cosine and the sine of 8.15 degrees as numbers, the same with every library; the
    // root of their squares is 2 within a fifth of a unit in the last place below it.
    constexpr double a = 1.9798006424765029;
    constexpr double b = 0.28353027360341293;
    for (const double tilt : {0.0, slightest}) {
        CAPTURE(tilt != 0.0);
        starbench::FrameTransform transform;
        transform.matrix = {a,   -b,  33.0 - (a - b) * 16.5, b, a, 33.0 - (a + b) * 16.5,
                            tilt, 0.0, 1.0};
        const Image plain =
            detail::resample_frame_plain_clamp(hollow, transform, 32, 32, options);
        const Image first = detail::resample_first_pass(hollow, std::span(&transform, 1), 32, 32,
                                                        options.ringing_limit, {});
        CHECK(std::abs(plain.at(16, 16, 0) - first.at(16, 16, 0)) <= 2.4e-7F);
        const Image result = starbench::resample_frame(hollow, transform, 32, 32, options);
        CHECK(std::abs(result.at(16, 16, 0) - 0.4636875689F) <= 2.4e-7F);
    }

    // Whole and simple fractional widenings, where taps enter the kernel, over many turns about
    // the middle of a sample, which gives distances from it that are whole in the source.
    Image noise(64, 64, 1);
    std::mt19937 generator(31);
    std::uniform_real_distribution<float> level(0.0F, 1.0F);
    for (float& value : noise.plane(0)) {
        value = level(generator);
    }
    double worst = 0.0;
    for (const double scale : {1.0, 1.25, 4.0 / 3.0, 1.5, 1.75, 2.0, 2.5, 3.0}) {
        for (int step = 0; step < 90; ++step) {
            const double angle = 0.0698 * step;
            const double c = scale * std::cos(angle);
            const double s = scale * std::sin(angle);
            for (const double tilt : {0.0, slightest}) {
                starbench::FrameTransform transform;
                transform.matrix = {c,   -s,  32.5 - (c - s) * 10.5, s, c, 32.5 - (c + s) * 10.5,
                                    tilt, 0.0, 1.0};
                const Image plain =
                    detail::resample_frame_plain_clamp(noise, transform, 21, 21, options);
                const Image first = detail::resample_first_pass(
                    noise, std::span(&transform, 1), 21, 21, options.ringing_limit, {});
                for (std::size_t i = 0; i < 21 * 21; ++i) {
                    const float p = plain.plane(0)[i];
                    const float q = first.plane(0)[i];
                    REQUIRE(std::isnan(p) == std::isnan(q));
                    if (!std::isnan(p)) {
                        worst = std::max(worst, static_cast<double>(std::abs(p - q)));
                    }
                }
            }
        }
    }
    CHECK(worst <= 2.4e-7);
}

TEST_CASE("a quarter of the kernel is enough where the other samples are missing",
          "[registration][drizzle]") {
    // The frame begins at the column and the row 20; before them every sample is missing. The
    // source point of the pixel (15, 15) lies on the corner of its first sample, so that the
    // finite samples have a quarter of the weight but for the rounding: the pixel is their mean,
    // for registration as for drizzle's first result, not the first sample alone.
    namespace detail = starbench::detail;
    Image frame(64, 64, 1);
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            frame.at(x, y, 0) = x < 20 || y < 20 ? std::numeric_limits<float>::quiet_NaN()
                                : x + y == 40    ? 0.5F
                                : x % 2 == 0     ? 4.0F
                                                 : 0.0F;
        }
    }
    for (const double scale : {1.0, 7.0 / 6.0, 1.25, 4.0 / 3.0, 1.5, 1.75, 2.0, 2.2}) {
        for (const double tilt : {0.0, 1e-30}) {
            CAPTURE(scale, tilt != 0.0);
            FrameTransform transform;
            transform.matrix = {scale, 0.0,  20.0 - 15.5 * scale, 0.0, scale, 20.0 - 15.5 * scale,
                                tilt,  0.0, 1.0};
            for (const double limit : {0.3, 1.0}) {
                const Image plain = detail::resample_frame_plain_clamp(
                    frame, transform, 24, 24, {starbench::Interpolation::lanczos3, limit});
                const Image first =
                    detail::resample_first_pass(frame, std::span(&transform, 1), 24, 24, limit, {});
                CHECK(std::abs(plain.at(15, 15, 0) - first.at(15, 15, 0)) <= 2.4e-7F);
                CHECK(std::abs(plain.at(15, 15, 0) - 0.5F) > 0.02F);
            }
        }
    }
}

TEST_CASE("under a perspective registration and drizzle's first result use the same samples",
          "[registration][drizzle]") {
    namespace detail = starbench::detail;
    const starbench::ResamplingOptions options{starbench::Interpolation::lanczos3, 0.3};

    // The pixel (16, 16) shows the point (32.5, 32), with a widening of 1 along x: the columns
    // at a distance of 3 do not belong to the kernel. A widening one unit in the last place
    // above 1 gives them a weight of some 1e-17, and their value, 1, raises the clamp.
    Image dark(64, 64, 1);
    for (std::size_t y = 0; y < 64; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            dark.at(x, y, 0) = x <= 29 || x >= 35 ? 1.0F : (y == 31 || y == 32 ? 0.5F : 0.0F);
        }
    }
    FrameTransform tilted;
    tilted.matrix = {1.0004729559363441,  -0.077723996492604489, 17.274642169178296,
                     0.07767399649260448, 0.99402295593634404,   14.317000284922347,
                     0.0001,              -0.0001,               1.0};
    const Image plain = detail::resample_frame_plain_clamp(dark, tilted, 32, 32, options);
    const Image first = detail::resample_first_pass(dark, std::span(&tilted, 1), 32, 32,
                                                    options.ringing_limit, {});
    CHECK(first.at(16, 16, 0) == 0.5F);
    CHECK(std::abs(plain.at(16, 16, 0) - 0.5F) <= 2.4e-7F);
    const Image result = starbench::resample_frame(dark, tilted, 32, 32, options);
    CHECK(std::abs(result.at(16, 16, 0) - 0.4858086407F) <= 2.4e-7F);

    // Random perspectives with samples at the thresholds of the kernel.
    constexpr std::size_t side = starbench::test::threshold_side;
    std::mt19937 generator(43);
    std::size_t different = 0;
    double worst = 0.0;
    for (int k = 0; k < 20'000; ++k) {
        const auto [frame, transform] = starbench::test::threshold_frame(generator, 3.0);
        const Image a = detail::resample_frame_plain_clamp(frame, transform, side, side, options);
        const Image b = detail::resample_first_pass(frame, std::span(&transform, 1), side, side,
                                                    options.ringing_limit, {});
        for (std::size_t i = 0; i < side * side; ++i) {
            const float p = a.plane(0)[i];
            const float q = b.plane(0)[i];
            if (std::isnan(p) || std::isnan(q)) {
                different += std::isnan(p) != std::isnan(q) ? 1U : 0U;
                continue;
            }
            const double difference = std::abs(static_cast<double>(p) - static_cast<double>(q));
            worst = std::max(worst, difference);
            different += difference > 2.4e-7 ? 1U : 0U;
        }
    }
    CAPTURE(worst);
    CHECK(different == 0);
}

namespace {

// The plain form of resample_first_pass (frames/drizzle_geometry.cpp) as it was before its
// ordinary six taps of an axis and their interpolation took a way of their own, one thread:
// the reference that the fast form must match bit for bit.

constexpr std::size_t plain_most_taps = 16;

struct PlainTapAngles {
    double widen = 0.0;
    std::array<double, plain_most_taps> cos_step{};
    std::array<double, plain_most_taps> sin_step{};
    std::array<double, plain_most_taps> cos_third{};
    std::array<double, plain_most_taps> sin_third{};

    void prepare(double for_widen) {
        if (for_widen == widen) {
            return;
        }
        widen = for_widen;
        const double d = std::numbers::pi / widen;
        const double cos_d = std::cos(d);
        const double sin_d = std::sin(d);
        const double cos_d3 = std::cos(d / 3.0);
        const double sin_d3 = std::sin(d / 3.0);
        cos_step[0] = 1.0;
        sin_step[0] = 0.0;
        cos_third[0] = 1.0;
        sin_third[0] = 0.0;
        for (std::size_t k = 1; k < plain_most_taps; ++k) {
            cos_step[k] = cos_step[k - 1] * cos_d - sin_step[k - 1] * sin_d;
            sin_step[k] = sin_step[k - 1] * cos_d + cos_step[k - 1] * sin_d;
            cos_third[k] = cos_third[k - 1] * cos_d3 - sin_third[k - 1] * sin_d3;
            sin_third[k] = sin_third[k - 1] * cos_d3 + cos_third[k - 1] * sin_d3;
        }
    }
};

struct PlainAxisTaps {
    std::size_t count = 0;
    bool consecutive = false;
    std::array<std::size_t, plain_most_taps> index{};
    std::array<double, plain_most_taps> weight{};
};

bool plain_lanczos3_taps(double q, double widen, std::size_t size, PlainTapAngles& angles,
                         PlainAxisTaps& taps) {
    const auto last = static_cast<double>(size - 1);
    const auto clamped = [last](double i) {
        return static_cast<std::size_t>(std::clamp(i, 0.0, last));
    };
    const double position = q - 0.5;
    const double reach = 3.0 * widen;
    const double end = std::floor(position + reach);
    const double start = std::ceil(position - reach);
    taps.count = 0;
    if (!(end >= start)) {
        taps.index[0] = clamped(std::floor(q));
        taps.weight[0] = 1.0;
        taps.count = 1;
        taps.consecutive = true;
        return true;
    }
    if (end - start >= static_cast<double>(plain_most_taps)) {
        return false;
    }
    angles.prepare(widen);
    const bool unwidened = widen == 1.0;
    const double third_first =
        std::numbers::pi / 3.0 * (unwidened ? start - position : (start - position) / widen);
    const double sin_first_third = std::sin(third_first);
    const double cos_first_third = std::cos(third_first);
    const double sin_first = sin_first_third * (3.0 - 4.0 * sin_first_third * sin_first_third);
    const double cos_first = cos_first_third * (4.0 * cos_first_third * cos_first_third - 3.0);
    const bool whole = unwidened && position == std::floor(position);
    constexpr double scale = 3.0 / (std::numbers::pi * std::numbers::pi);
    constexpr double direct_within = 1.0 / 16.0;
    double sum = 0.0;
    std::size_t k = 0;
    for (double i = start; i <= end; i += 1.0, ++k) {
        const double t = unwidened ? i - position : (i - position) / widen;
        const double a = std::abs(t);
        double weight = 0.0;
        if (a >= 3.0) {
            weight = 0.0;
        } else if (a == 0.0) {
            weight = 1.0;
        } else if (whole || a == std::floor(a)) {
            weight = 0.0;
        } else if (a < direct_within) {
            const double x = std::numbers::pi * a;
            weight = 3.0 * std::sin(x) * std::sin(x / 3.0) / (x * x);
        } else {
            const double sine = sin_first * angles.cos_step[k] + cos_first * angles.sin_step[k];
            const double third =
                sin_first_third * angles.cos_third[k] + cos_first_third * angles.sin_third[k];
            weight = scale * sine * third / (t * t);
            if (weight == 0.0) {
                weight = starbench::detail::resampling_lanczos3(t);
            }
        }
        if (weight == 0.0) {
            continue;
        }
        taps.index[taps.count] = clamped(i);
        taps.weight[taps.count] = weight;
        ++taps.count;
        sum += weight;
    }
    if (taps.count == 0) {
        taps.index[0] = clamped(std::floor(q));
        taps.weight[0] = 1.0;
        taps.count = 1;
        taps.consecutive = true;
        return true;
    }
    const double reciprocal = 1.0 / sum;
    taps.consecutive = true;
    for (std::size_t n = 0; n < taps.count; ++n) {
        taps.weight[n] *= reciprocal;
        taps.consecutive = taps.consecutive && taps.index[n] == taps.index[0] + n;
    }
    return true;
}

template <bool track>
double plain_interpolate_taps(const float* plane, std::size_t plane_width,
                              const PlainAxisTaps& columns, const PlainAxisTaps& rows,
                              std::size_t nearest_column, std::size_t nearest_row, double* range) {
    const float nearest = plane[nearest_row * plane_width + nearest_column];
    if (!std::isfinite(nearest)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    double sum = 0.0;
    double weights = 0.0;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -std::numeric_limits<double>::infinity();
    bool missing = false;
    for (std::size_t r = 0; r < rows.count; ++r) {
        const float* row = plane + rows.index[r] * plane_width;
        double row_sum = 0.0;
        double row_weights = 0.0;
        const auto add = [&](float sample, double weight) {
            if (!std::isfinite(sample)) {
                missing = true;
                return;
            }
            const double value = sample;
            row_sum += weight * value;
            row_weights += weight;
            lowest = std::min(lowest, value);
            highest = std::max(highest, value);
        };
        for (std::size_t k = 0; k < columns.count; ++k) {
            add(row[columns.index[k]], columns.weight[k]);
        }
        sum += rows.weight[r] * row_sum;
        weights += rows.weight[r] * row_weights;
    }
    if (missing) {
        if (!(weights >= starbench::detail::least_known_weight)) {
            if constexpr (track) {
                range[0] = -std::numeric_limits<double>::infinity();
                range[1] = std::numeric_limits<double>::infinity();
            }
            return static_cast<double>(nearest);
        }
        sum /= weights;
    }
    if constexpr (track) {
        range[0] = lowest;
        range[1] = highest;
    }
    return std::clamp(sum, lowest, highest);
}

/// The plain form, for one transformation of all channels and no distortion.
Image plain_resample_first_pass(const Image& frame, const FrameTransform& transform,
                                std::size_t out_width, std::size_t out_height, double limit) {
    namespace detail = starbench::detail;
    Image result = Image::uninitialized(out_width, out_height, frame.channels());
    const std::size_t frame_width = frame.width();
    const std::size_t frame_height = frame.height();
    const auto& m = transform.matrix;
    const bool perspective = m[6] != 0.0 || m[7] != 0.0;
    const auto widen = [](double a, double b) {
        return starbench::detail::resampling_widening(a, b);
    };
    const double affine_widen_x = widen(m[0], m[1]);
    const double affine_widen_y = widen(m[3], m[4]);
    const auto width_d = static_cast<double>(frame_width);
    const auto height_d = static_cast<double>(frame_height);
    const bool limited = limit < 1.0;
    PlainAxisTaps columns;
    PlainAxisTaps rows;
    detail::Taps wide_columns;
    detail::Taps wide_rows;
    PlainTapAngles column_angles;
    PlainTapAngles row_angles;
    for (std::size_t j = 0; j < out_height; ++j) {
        for (std::size_t i = 0; i < out_width; ++i) {
            const std::size_t pixel = j * out_width + i;
            const double px = static_cast<double>(i) + 0.5;
            const double py = static_cast<double>(j) + 0.5;
            const double w = m[6] * px + m[7] * py + m[8];
            const double qx = (m[0] * px + m[1] * py + m[2]) / w;
            const double qy = (m[3] * px + m[4] * py + m[5]) / w;
            if (!(qx >= 0.0 && qx < width_d && qy >= 0.0 && qy < height_d && w > 0.0)) {
                for (std::size_t c = 0; c < frame.channels(); ++c) {
                    result.plane(c)[pixel] = std::numeric_limits<float>::quiet_NaN();
                }
                continue;
            }
            double widen_x = affine_widen_x;
            double widen_y = affine_widen_y;
            if (perspective) {
                widen_x = widen((m[0] - qx * m[6]) / w, (m[1] - qx * m[7]) / w);
                widen_y = widen((m[3] - qy * m[6]) / w, (m[4] - qy * m[7]) / w);
            }
            const bool narrow =
                plain_lanczos3_taps(qx, widen_x, frame_width, column_angles, columns) &&
                plain_lanczos3_taps(qy, widen_y, frame_height, row_angles, rows);
            if (!narrow) {
                detail::axis_taps(starbench::Interpolation::lanczos3, qx, widen_x, frame_width,
                                  wide_columns);
                detail::axis_taps(starbench::Interpolation::lanczos3, qy, widen_y, frame_height,
                                  wide_rows);
            }
            const auto nearest_column = static_cast<std::size_t>(qx);
            const auto nearest_row = static_cast<std::size_t>(qy);
            const detail::RingingBox box =
                limited ? detail::ringing_box(qx, qy, widen_x, widen_y, frame_width, frame_height)
                        : detail::RingingBox{};
            for (std::size_t c = 0; c < frame.channels(); ++c) {
                const float* source = frame.plane(c).data();
                double value = 0.0;
                if (limited) {
                    std::array<double, 2> range{};
                    value = narrow ? plain_interpolate_taps<true>(source, frame_width, columns,
                                                                  rows, nearest_column, nearest_row,
                                                                  range.data())
                                   : detail::interpolate_known<true, true>(
                                         source, frame_width, wide_columns, wide_rows,
                                         nearest_column, nearest_row, range.data());
                    double lower = 0.0;
                    value = detail::ringing_limited(value, range.data(), limit, source, frame_width,
                                                    box, lower);
                } else {
                    value =
                        narrow ? plain_interpolate_taps<false>(source, frame_width, columns, rows,
                                                               nearest_column, nearest_row, nullptr)
                               : detail::interpolate_known<true>(source, frame_width, wide_columns,
                                                                 wide_rows, nearest_column,
                                                                 nearest_row);
                }
                result.plane(c)[pixel] = static_cast<float>(value);
            }
        }
    }
    return result;
}

} // namespace

TEST_CASE("the first result's ordinary six taps give the plain form's bits", "[drizzle]") {
    // A frame of two channels with stars, noise, holes of one pixel and of 3 x 3 and samples
    // that are not finite next to the border, resampled by resample_first_pass and by its plain
    // form: unturned with whole, half and slight shifts (taps at whole distances, the point
    // within 1/16 of a tap, a rounding beside it), turned a little and by 180 degrees, with a
    // kernel widened slightly, by a rounding and by a perspective, with and without the ringing
    // limit. Every point near the border has taps beyond it.
    constexpr std::size_t side_x = 64;
    constexpr std::size_t side_y = 48;
    Image frame(side_x, side_y, 2);
    std::mt19937 generator(29);
    std::normal_distribution<double> noise(0.0, 0.01);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (std::size_t c = 0; c < 2; ++c) {
        auto plane = frame.plane(c);
        for (std::size_t y = 0; y < side_y; ++y) {
            for (std::size_t x = 0; x < side_x; ++x) {
                double value = 0.1 + 0.03 * static_cast<double>(c) + noise(generator);
                for (const auto& star : {std::array<double, 3>{20.3, 15.6, 0.9},
                                         std::array<double, 3>{44.8, 30.2, 2.5}}) {
                    const double dx = static_cast<double>(x) + 0.5 - star[0];
                    const double dy = static_cast<double>(y) + 0.5 - star[1];
                    value += star[2] * std::exp(-(dx * dx + dy * dy) / 1.2);
                }
                plane[y * side_x + x] = generator() % 61 == 0 ? nan : static_cast<float>(value);
            }
        }
        for (std::size_t y = 30; y < 33; ++y) {
            for (std::size_t x = 10; x < 13; ++x) {
                plane[y * side_x + x] = nan;
            }
        }
        plane[1 * side_x + 1] = std::numeric_limits<float>::infinity();
        plane[(side_y - 2) * side_x + side_x - 3] = nan;
    }
    const auto shifted = [](double x, double y) {
        FrameTransform transform = FrameTransform::identity();
        transform.matrix[2] = x;
        transform.matrix[5] = y;
        return transform;
    };
    const auto scaled = [](FrameTransform transform, double by) {
        for (const std::size_t k : {0U, 1U, 3U, 4U}) {
            transform.matrix[k] *= by;
        }
        return transform;
    };
    FrameTransform perspective = starbench::test::similarity(side_x, side_y, 2.0, 0.3, -0.4);
    perspective.matrix[6] = 3e-4;
    perspective.matrix[7] = -2e-4;
    perspective.model = starbench::TransformModel::projective;
    const FrameTransform turned = starbench::test::similarity(side_x, side_y, 3.0, 1.3, -0.7);
    const std::vector<FrameTransform> cases{
        shifted(2.0, -1.0),
        shifted(0.5, -0.5),
        shifted(0.03, 0.0625),
        shifted(1.0 / 16.0 + 0x1p-40, -1.0 / 16.0),
        shifted(0x1p-50, 0.25),
        turned,
        starbench::test::similarity(side_x, side_y, 180.0, 0.4, 0.2),
        starbench::test::similarity(side_x, side_y, -0.5, 0.0, 0.0),
        scaled(turned, 1.0 + 0x1p-52),
        scaled(turned, 0.999),
        scaled(turned, 1.01),
        scaled(shifted(0.2, 0.3), 1.0 + 0x1p-52),
        perspective,
    };
    std::size_t compared = 0;
    for (const double limit : {0.3, 1.0}) {
        for (std::size_t n = 0; n < cases.size(); ++n) {
            CAPTURE(limit, n);
            const Image plain = plain_resample_first_pass(frame, cases[n], side_x, side_y, limit);
            const std::array<FrameTransform, 1> one{cases[n]};
            const Image fast =
                starbench::detail::resample_first_pass(frame, one, side_x, side_y, limit, {});
            CHECK(same_bits(fast, plain));
            for (std::size_t c = 0; c < 2; ++c) {
                for (const float value : fast.plane(c)) {
                    compared += std::isfinite(value) ? 1U : 0U;
                }
            }
        }
    }
    CHECK(compared > 50000);
}

TEST_CASE("uniform frames give a uniform result and the analytic coverage", "[drizzle]") {
    const auto folder = starbench::test::fresh_directory("drizzle_uniform");
    // Frames shifted by fractions of a pixel along both axes; the drops' sides stay parallel.
    const std::vector<std::array<double, 2>> shifts{
        {0.0, 0.0}, {0.25, 0.5}, {0.5, 0.125}, {0.75, 0.875}, {0.375, 0.625}};
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (const auto& shift : shifts) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.25F);
        frames.push_back(frame);
        FrameTransform transform = FrameTransform::identity();
        transform.matrix[2] = shift[0];
        transform.matrix[5] = shift[1];
        transforms.push_back(transform);
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    for (const double scale : {1.0, 2.0, 2.5}) {
        for (const double shrink : {1.0, 0.6}) {
            CAPTURE(scale, shrink);
            DrizzleOptions options = plain_options();
            options.scale = scale;
            options.drop_shrink = shrink;
            const starbench::Drizzle result = starbench::drizzle_frames(record, options);
            REQUIRE(result.weight_map);
            const Image& weights = *result.weight_map;
            // The coverage of output pixel [X, X + 1] by the drops of a frame along one axis:
            // drop k of the frame lies on the reference at k + 0.5 - shift +- shrink / 2.
            const auto cover = [&](std::size_t index, double shift, std::size_t frame_size) {
                double covered = 0.0;
                const double low = static_cast<double>(index) / scale;
                const double high = static_cast<double>(index + 1) / scale;
                for (std::size_t k = 0; k < frame_size; ++k) {
                    const double centre = static_cast<double>(k) + 0.5 - shift;
                    const double a = std::max(low, centre - shrink / 2.0);
                    const double b = std::min(high, centre + shrink / 2.0);
                    covered += std::max(0.0, b - a);
                }
                return covered * scale;
            };
            double worst_value = 0.0;
            double worst_weight = 0.0;
            for (std::size_t y = 0; y < result.image.height(); ++y) {
                for (std::size_t x = 0; x < result.image.width(); ++x) {
                    double expected = 0.0;
                    for (const auto& shift : shifts) {
                        expected += cover(x, shift[0], width) * cover(y, shift[1], height);
                    }
                    const std::size_t at = y * result.image.width() + x;
                    const double w = weights.plane(0)[at];
                    worst_weight = std::max(worst_weight, std::abs(w - expected));
                    if (expected > 0.0) {
                        worst_value =
                            std::max(worst_value, std::abs(result.image.plane(0)[at] - 0.25));
                    } else {
                        CHECK(std::isnan(result.image.plane(0)[at]));
                    }
                }
            }
            CHECK(worst_value < 1e-6);
            CHECK(worst_weight < 1e-5);
        }
    }
}

TEST_CASE("the disc's overlap with a polygon is exact where the centre lies on a side or a corner, "
          "a side touches the circle, points repeat or lie on one line, at any radius",
          "[drizzle]") {
    using Point = starbench::detail::DropPoint;
    const double pi = std::numbers::pi;
    // Both directions of every polygon give one area.
    const auto overlap = [](double radius, std::vector<Point> points) {
        const double forward =
            starbench::detail::disc_polygon_overlap(radius, points.data(), points.size());
        std::reverse(points.begin(), points.end());
        const double backward =
            starbench::detail::disc_polygon_overlap(radius, points.data(), points.size());
        CHECK(forward == Catch::Approx(backward).epsilon(1e-14).margin(1e-15 * radius * radius));
        return forward;
    };
    for (const double r : {1e-150, 1e-10, 1e-3, 0.3}) {
        CAPTURE(r);
        const double disc = pi * r * r;
        // The centre on a side: half the disc.
        CHECK(overlap(r, {{0.0, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.0, 0.5}}) ==
              Catch::Approx(disc / 2.0).epsilon(1e-14));
        // On a side along (3, 4) that does not lie on an axis, not at its middle.
        CHECK(overlap(r, {{-0.375, -0.5}, {0.75, 1.0}, {1.25, 0.625}, {0.125, -0.875}}) ==
              Catch::Approx(disc / 2.0).epsilon(1e-14));
        // On a corner of a right angle, and of an angle of 60 degrees.
        CHECK(overlap(r, {{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}) ==
              Catch::Approx(disc / 4.0).epsilon(1e-14));
        CHECK(overlap(r, {{0.0, 0.0}, {1.0, 0.0}, {0.5, std::sqrt(0.75)}}) ==
              Catch::Approx(disc / 6.0).epsilon(1e-14));
        // Points repeated, the centre on a side.
        CHECK(overlap(
                  r, {{0.0, -0.5}, {1.0, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.0, 0.5}, {0.0, 0.5}}) ==
              Catch::Approx(disc / 2.0).epsilon(1e-14));
        // Sides that touch the circle: a square about it gives the disc, one beside it nothing.
        CHECK(overlap(r, {{-r, -r}, {r, -r}, {r, r}, {-r, r}}) ==
              Catch::Approx(disc).epsilon(1e-14));
        const auto none = Catch::Approx(0.0).margin(1e-14 * disc);
        CHECK(overlap(r, {{r, -1.0}, {2.0, -1.0}, {2.0, 1.0}, {r, 1.0}}) == none);
        CHECK(overlap(r, {{-1.0, r}, {1.0, r}, {1.0, 2.0}, {-1.0, 2.0}}) == none);
        // Within a polygon far larger than it: the disc.
        CHECK(overlap(r, {{-1e8, -1e8}, {1e8, -1e8}, {1e8, 1e8}, {-1e8, 1e8}}) ==
              Catch::Approx(disc).epsilon(1e-14));
        // Points on one line, through the centre or beside it: no area.
        CHECK(overlap(r, {{-1.0, 0.0}, {0.0, 0.0}, {1.0, 0.0}}) == 0.0);
        CHECK(overlap(r, {{-1.0, r / 2.0}, {0.0, r / 2.0}, {1.0, r / 2.0}}) == none);
        CHECK(overlap(r, {{-1.0, -1.0}, {1.0, 1.0}, {2.0, 2.0}}) == 0.0);
    }
    // A radius far larger than the polygon gives the polygon's area, also one whose square
    // overflows; a half plane of a disc of radius 1 is half of it.
    for (const double r : {1e6, 1e100, 1e200}) {
        CAPTURE(r);
        CHECK(overlap(r, {{0.0, -0.5}, {1.0, -0.5}, {1.0, 0.5}, {0.0, 0.5}}) ==
              Catch::Approx(1.0).epsilon(1e-14));
    }
    CHECK(overlap(1.0, {{0.0, -1e8}, {1e8, -1e8}, {1e8, 1e8}, {0.0, 1e8}}) ==
          Catch::Approx(pi / 2.0).epsilon(1e-14));
}

TEST_CASE("circular drops lay each frame pixel's value on the output by the area its disc shares "
          "with each output pixel",
          "[drizzle]") {
    // One frame of values that change from pixel to pixel, at a scale at which the discs do not
    // line up with the output pixels, with whole drops whose discs overlap their neighbours'.
    // Each output pixel's value is the mean of the frame's values weighted by the areas its
    // pixels' discs share with it; the areas are counted here on a fine grid of points. A wrong
    // distribution, as that of square drops of the same side, misses by far more than the
    // count's error.
    const auto folder = starbench::test::fresh_directory("drizzle_circular_weights");
    Image frame(width, height, 1);
    std::mt19937 generator(29);
    std::uniform_real_distribution<float> uniform(0.05F, 0.95F);
    for (float& sample : frame.plane(0)) {
        sample = uniform(generator);
    }
    const auto record =
        starbench::test::write_scene_record(folder, {frame}, {FrameTransform::identity()}, 0);
    constexpr double scale = 1.5;
    constexpr double shrink = 1.0;
    DrizzleOptions options = plain_options();
    options.kernel = starbench::DrizzleKernel::circular;
    options.scale = scale;
    options.drop_shrink = shrink;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.weight_map);
    const std::size_t out_width = result.image.width();
    const double radius = shrink / std::sqrt(std::numbers::pi);
    // The value and the weight (in output pixel areas) of an output pixel, by a count of n x n
    // points, with the disc or with the square drop.
    constexpr int n = 160;
    const auto counted = [&](std::size_t ox, std::size_t oy, bool disc) {
        double sum = 0.0;
        double weight = 0.0;
        for (int sy = 0; sy < n; ++sy) {
            for (int sx = 0; sx < n; ++sx) {
                const double fx = (static_cast<double>(ox) + (sx + 0.5) / n) / scale;
                const double fy = (static_cast<double>(oy) + (sy + 0.5) / n) / scale;
                for (auto j = static_cast<std::int64_t>(std::floor(fy - 1.5));
                     j <= static_cast<std::int64_t>(std::floor(fy + 0.5)); ++j) {
                    for (auto i = static_cast<std::int64_t>(std::floor(fx - 1.5));
                         i <= static_cast<std::int64_t>(std::floor(fx + 0.5)); ++i) {
                        const double dx = fx - (static_cast<double>(i) + 0.5);
                        const double dy = fy - (static_cast<double>(j) + 0.5);
                        const bool in =
                            disc ? dx * dx + dy * dy <= radius * radius
                                 : std::abs(dx) <= shrink / 2.0 && std::abs(dy) <= shrink / 2.0;
                        if (in) {
                            const double value =
                                frame.plane(0)[static_cast<std::size_t>(j) * width +
                                               static_cast<std::size_t>(i)];
                            sum += value;
                            weight += 1.0;
                        }
                    }
                }
            }
        }
        return std::array<double, 2>{sum / weight, weight / (n * n)};
    };
    double worst_value = 0.0;
    double worst_weight = 0.0;
    double wrong = 0.0;
    // Every pixel of the area is covered: its value, its weight and both counts are finite, so
    // that none can hide in the largest difference.
    std::size_t not_finite = 0;
    for (std::size_t oy = 40; oy < 56; ++oy) {
        for (std::size_t ox = 50; ox < 66; ++ox) {
            const auto [value, weight] = counted(ox, oy, true);
            const double square = counted(ox, oy, false)[0];
            const std::size_t at = oy * out_width + ox;
            const double drizzled = result.image.plane(0)[at];
            const double drizzled_weight = result.weight_map->plane(0)[at];
            if (!std::isfinite(value) || !std::isfinite(weight) || !std::isfinite(square) ||
                !std::isfinite(drizzled) || !std::isfinite(drizzled_weight) || !(value > 0.0)) {
                ++not_finite;
                continue;
            }
            worst_value = std::max(worst_value, std::abs(drizzled - value) / value);
            worst_weight = std::max(worst_weight, std::abs(drizzled_weight - weight));
            wrong = std::max(wrong, std::abs(square - value) / value);
        }
    }
    CHECK(not_finite == 0);
    std::cout << "circular drops against a count: value " << worst_value << ", weight "
              << worst_weight << "; square drops " << wrong << "\n";
    CHECK(worst_value < 2e-3);
    CHECK(worst_weight < 5e-3);
    CHECK(wrong > 20.0 * 2e-3);
}

TEST_CASE("circular drops give a uniform result and cover each pixel by their area", "[drizzle]") {
    const auto folder = starbench::test::fresh_directory("drizzle_circular");
    // Frames shifted by fractions of a pixel, one of them turned by 30 degrees.
    const std::vector<std::array<double, 3>> moves{
        {0.0, 0.0, 0.0}, {0.25, 0.5, 0.0}, {0.5, 0.125, 0.0}, {0.75, 0.875, 30.0}};
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (const auto& move : moves) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.25F);
        frames.push_back(frame);
        transforms.push_back(move[2] == 0.0
                                 ? FrameTransform::identity()
                                 : starbench::test::similarity(width, height, move[2], 0.0, 0.0));
        transforms.back().matrix[2] += move[0];
        transforms.back().matrix[5] += move[1];
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    for (const double scale : {1.0, 2.5, 4.0}) {
        CAPTURE(scale);
        DrizzleOptions options = plain_options();
        options.kernel = starbench::DrizzleKernel::circular;
        options.scale = scale;
        options.drop_shrink = 0.8;
        const starbench::Drizzle result = starbench::drizzle_frames(record, options);
        REQUIRE(result.weight_map);
        CHECK(result.report.options.kernel == starbench::DrizzleKernel::circular);
        double worst = 0.0;
        std::size_t reached = 0;
        for (std::size_t at = 0; at < result.image.plane(0).size(); ++at) {
            if (result.weight_map->plane(0)[at] > 0.0F) {
                ++reached;
                worst = std::max(worst, std::abs(result.image.plane(0)[at] - 0.25));
            } else {
                CHECK(std::isnan(result.image.plane(0)[at]));
            }
        }
        CHECK(reached > result.image.plane(0).size() / 2);
        CHECK(worst < 1e-6);
    }
    // Two unshifted frames at scale 1 with whole drops: each disc lies within its pixel and its
    // four neighbours, so an inner pixel takes the area of one drop of each frame, 2 in all.
    const auto single_folder = starbench::test::fresh_directory("drizzle_circular_single");
    const auto single = starbench::test::write_scene_record(
        single_folder, {frames[0], frames[1]},
        {FrameTransform::identity(), FrameTransform::identity()}, 0);
    DrizzleOptions options = plain_options();
    options.kernel = starbench::DrizzleKernel::circular;
    options.scale = 1.0;
    options.drop_shrink = 1.0;
    const starbench::Drizzle result = starbench::drizzle_frames(single, options);
    double worst = 0.0;
    for (std::size_t y = 2; y + 2 < height; ++y) {
        for (std::size_t x = 2; x + 2 < width; ++x) {
            worst = std::max(worst, std::abs(result.weight_map->plane(0)[y * width + x] - 2.0));
        }
    }
    CHECK(worst < 1e-5);
}

TEST_CASE("with whole drops at scale 1 and no shifts the result is the weighted mean",
          "[drizzle]") {
    const auto folder = starbench::test::fresh_directory("drizzle_mean");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    const std::vector<double> exposures{60.0, 120.0, 30.0, 90.0};
    for (std::size_t k = 0; k < exposures.size(); ++k) {
        Image frame = starbench::test::varied_image(width, height, 1, static_cast<unsigned>(k + 1));
        for (float& value : frame.plane(0)) {
            if (!std::isfinite(value)) {
                value = 0.5F;
            }
        }
        frame.metadata() = {};
        starbench::test::set_keyword(frame, "EXPTIME", exposures[k]);
        frames.push_back(frame);
        transforms.push_back(FrameTransform::identity());
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    for (const auto kernel : {starbench::DrizzleKernel::square, starbench::DrizzleKernel::point,
                              starbench::DrizzleKernel::gaussian}) {
        CAPTURE(starbench::identifier(kernel));
        DrizzleOptions options = plain_options();
        options.scale = 1.0;
        options.drop_shrink = 1.0;
        options.kernel = kernel;
        options.integration.weighting = starbench::IntegrationWeighting::exposure_time;
        const starbench::Drizzle result = starbench::drizzle_frames(record, options);
        double worst = 0.0;
        for (std::size_t i = 0; i < width * height; ++i) {
            double sum = 0.0;
            double weights = 0.0;
            for (std::size_t k = 0; k < frames.size(); ++k) {
                sum += exposures[k] / exposures[0] * frames[k].plane(0)[i];
                weights += exposures[k] / exposures[0];
            }
            worst = std::max(worst, std::abs(result.image.plane(0)[i] - sum / weights));
        }
        CHECK(worst < 2e-6);
        CHECK(result.report.included == frames.size());
        CHECK(result.report.frames[1].weight[0] == Catch::Approx(2.0));
    }
}

TEST_CASE("drizzle recovers narrower stars than registration and integration", "[drizzle]") {
    const StarFrames& set = star_frames();
    const auto folder = starbench::test::fresh_directory("drizzle_stars");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);

    // Interpolate, then integrate, as Star Alignment (with its defaults: Lanczos-3, a ringing
    // limit of 0.3) and Integration do, onto the same grid of twice the reference's pixels.
    std::vector<std::filesystem::path> registered;
    starbench::ResamplingOptions resampling;
    resampling.interpolation = starbench::Interpolation::lanczos3;
    resampling.ringing_limit = 0.3;
    for (std::size_t k = 0; k < set.frames.size(); ++k) {
        FrameTransform finer = set.transforms[k];
        for (std::size_t row = 0; row < 3; ++row) {
            finer.matrix[row * 3] *= 0.5;
            finer.matrix[row * 3 + 1] *= 0.5;
        }
        registered.push_back(starbench::test::save_frame(
            starbench::resample_frame(set.frames[k], finer, 2 * width, 2 * height, resampling),
            folder / ("registered_" + std::to_string(k) + ".fits")));
    }
    const starbench::Integration interpolated = starbench::integrate_frames(registered);

    const starbench::Drizzle drizzle = starbench::drizzle_frames(record, DrizzleOptions{});
    REQUIRE(drizzle.report.included == set.frames.size());
    REQUIRE(drizzle.image.width() == 2 * width);
    REQUIRE(drizzle.image.height() == 2 * height);

    // The truth on the same grid, each pixel the mean of the scene over its area.
    SceneFrame fine;
    fine.width = 2 * width;
    fine.height = 2 * height;
    fine.transform.matrix = {2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 1.0};
    fine.noise = 0.0;
    const Image truth = starbench::test::render_scene(set.scene, fine);

    // Every star as the star measurement fits it, found near its true place.
    const auto near = [](const std::vector<starbench::MeasuredStar>& stars, double x,
                         double y) -> const starbench::MeasuredStar* {
        for (const auto& star : stars) {
            if (std::hypot(star.x - x, star.y - y) < 1.5) {
                return &star;
            }
        }
        return nullptr;
    };
    const auto truth_stars = starbench::measure_stars(truth).stars;
    const auto interpolated_stars = starbench::measure_stars(interpolated.image).stars;
    const auto drizzled_stars = starbench::measure_stars(drizzle.image).stars;
    std::vector<double> width_ratios;
    std::vector<double> peak_ratios;
    std::vector<double> widths_truth;
    std::vector<double> widths_interpolated;
    std::vector<double> widths_drizzled;
    double worst_position = 0.0;
    double worst_flux = 0.0;
    for (const auto& star : set.scene.stars) {
        const double x = 2.0 * star.x;
        const double y = 2.0 * star.y;
        const auto* t = near(truth_stars, x, y);
        const auto* a = near(interpolated_stars, x, y);
        const auto* d = near(drizzled_stars, x, y);
        REQUIRE(t != nullptr);
        REQUIRE(a != nullptr);
        REQUIRE(d != nullptr);
        widths_truth.push_back(t->fwhm / 2.0);
        widths_interpolated.push_back(a->fwhm / 2.0);
        widths_drizzled.push_back(d->fwhm / 2.0);
        width_ratios.push_back(d->fwhm / a->fwhm);
        peak_ratios.push_back((d->amplitude / d->flux) / (a->amplitude / a->flux));
        // Places against those of the truth, in reference pixels.
        worst_position = std::max(worst_position, std::hypot(d->x - t->x, d->y - t->y) / 2.0);
        // The light within 5 output pixels against the truth's.
        const Spot truth_light = measure(truth, 0, t->x, t->y, 5.0);
        const Spot drizzled_light = measure(drizzle.image, 0, t->x, t->y, 5.0);
        worst_flux = std::max(worst_flux,
                              std::abs(drizzled_light.flux - truth_light.flux) / truth_light.flux);
    }
    const double width_ratio = starbench::test::median_of(width_ratios);
    const double peak_ratio = starbench::test::median_of(peak_ratios);
    std::cout << "drizzle stars: median FWHM in reference pixels: truth "
              << starbench::test::median_of(widths_truth) << ", interpolated and integrated "
              << starbench::test::median_of(widths_interpolated) << ", drizzled "
              << starbench::test::median_of(widths_drizzled) << "; median ratio " << width_ratio
              << "; peak over flux " << peak_ratio << " times that of the interpolation"
              << "; largest position difference to the truth " << worst_position
              << " reference pixels; largest difference of the light within 2.5 reference "
                 "pixels "
              << worst_flux << '\n';
    CHECK(width_ratio < 0.97);
    CHECK(peak_ratio > 1.04);
    CHECK(worst_position < 0.06);
    CHECK(worst_flux < 0.03);

    // The total light of the inside of the field against the truth's.
    double result_total = 0.0;
    double truth_total = 0.0;
    for (std::size_t y = 16; y < 2 * height - 16; ++y) {
        for (std::size_t x = 16; x < 2 * width - 16; ++x) {
            result_total += drizzle.image.plane(0)[y * 2 * width + x];
            truth_total += truth.plane(0)[y * 2 * width + x];
        }
    }
    const double total_difference = std::abs(result_total - truth_total) / truth_total;
    std::cout << "drizzle stars: total light inside the field differs from the truth's by "
              << total_difference << '\n';
    CHECK(total_difference < 2e-3);
}

namespace {

void set_text(Image& image, const std::string& name, const std::string& value) {
    auto& keywords = image.metadata().keywords;
    std::erase_if(keywords, [&](const starbench::HeaderKeyword& k) { return k.name == name; });
    keywords.push_back({name, starbench::HeaderValue{value}, ""});
}

const starbench::HeaderKeyword* keyword(const Image& image, const std::string& name) {
    for (const auto& k : image.metadata().keywords) {
        if (k.name == name) {
            return &k;
        }
    }
    return nullptr;
}

/// Frames of a scene, dithered by random shifts and small turns (two across the meridian).
struct SceneSet {
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
};

SceneSet scene_frames(const Scene& scene, std::size_t count, unsigned seed,
                      std::optional<starbench::CfaPattern> mosaic = std::nullopt,
                      std::size_t channels = 1, double distortion = 0.0, double noise = 0.002) {
    SceneSet set;
    std::mt19937 generator(seed);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    for (std::size_t k = 0; k < count; ++k) {
        double degrees = k == 0 ? 0.0 : uniform(-1.5, 1.5);
        if (k % 5 == 3) {
            degrees += 180.0;
        }
        FrameTransform transform =
            k == 0 ? FrameTransform::identity()
                   : starbench::test::similarity(width, height, degrees, uniform(-4.0, 4.0),
                                                 uniform(-4.0, 4.0));
        if (distortion > 0.0 && k % 2 == 1) {
            transform.distortion = starbench::test::smooth_distortion(width, height, distortion);
        }
        SceneFrame frame;
        frame.transform = transform;
        frame.mosaic = mosaic;
        frame.channels = channels;
        frame.seed = seed * 100 + static_cast<unsigned>(k);
        frame.noise = noise;
        Image image = starbench::test::render_scene(scene, frame);
        if (mosaic) {
            set_text(image, "BAYERPAT", mosaic->text());
        }
        set.frames.push_back(std::move(image));
        set.transforms.push_back(transform);
    }
    return set;
}

/// The truth on a grid of scale times the reference's pixels, each pixel the mean over its area.
Image truth_at(const Scene& scene, double scale, std::size_t channels = 1) {
    SceneFrame fine;
    fine.width = static_cast<std::size_t>(std::llround(static_cast<double>(width) * scale));
    fine.height = static_cast<std::size_t>(std::llround(static_cast<double>(height) * scale));
    fine.transform.matrix = {scale, 0.0, 0.0, 0.0, scale, 0.0, 0.0, 0.0, 1.0};
    fine.channels = channels;
    fine.noise = 0.0;
    fine.subsamples = 6;
    return starbench::test::render_scene(scene, fine);
}

} // namespace

TEST_CASE("distorted frames keep their stars in place with their light", "[drizzle]") {
    const Scene scene = star_scene(0.6);
    const SceneSet set = scene_frames(scene, 10, 21, std::nullopt, 1, 0.5);
    const auto folder = starbench::test::fresh_directory("drizzle_distorted");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    DrizzleOptions options;
    options.scale = 1.5;
    // As in the test of mosaics: the scale of these small frames is too uncertain to normalise by.
    options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.included == set.frames.size());
    REQUIRE(result.image.width() == 144);
    REQUIRE(result.image.height() == 120);
    const Image truth = truth_at(scene, 1.5);
    const auto truth_stars = starbench::measure_stars(truth).stars;
    const auto stars = starbench::measure_stars(result.image).stars;
    double worst_position = 0.0;
    double worst_flux = 0.0;
    for (const auto& t : truth_stars) {
        for (const auto& d : stars) {
            if (std::hypot(d.x - t.x, d.y - t.y) < 1.5) {
                worst_position = std::max(worst_position, std::hypot(d.x - t.x, d.y - t.y) / 1.5);
                const double a = measure(truth, 0, t.x, t.y, 4.0).flux;
                const double b = measure(result.image, 0, t.x, t.y, 4.0).flux;
                worst_flux = std::max(worst_flux, std::abs(b - a) / a);
            }
        }
    }
    std::cout << "drizzle with distortion at scale 1.5: largest position difference "
              << worst_position << " reference pixels, largest light difference " << worst_flux
              << '\n';
    CHECK(truth_stars.size() >= 12);
    CHECK(worst_position < 0.06);
    CHECK(worst_flux < 0.03);
}

TEST_CASE("raw colour frames are drizzled colour by colour from their mosaic", "[drizzle]") {
    // Stars of a FWHM of 2.4 pixels, red and blue, as a colour camera samples them; little
    // noise, so that the colours measured are those the drizzle gives.
    const Scene scene = star_scene(1.0, {1.0, 0.7, 0.4}, {0.35, 0.6, 1.0});
    const auto rggb = *starbench::parse_cfa_pattern("RGGB");
    const SceneSet set = scene_frames(scene, 16, 31, rggb, 1, 0.0, 0.0005);
    const auto folder = starbench::test::fresh_directory("drizzle_mosaic");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    // The scale of a colour of these small frames is too uncertain to normalise by: their sky
    // has a few thousand samples of each, real frames millions.
    DrizzleOptions options;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.colour_mosaic);
    REQUIRE(result.image.channels() == 3);
    REQUIRE(result.report.included == set.frames.size());
    CHECK(result.report.frames[0].mosaic);
    CHECK(result.report.frames[0].pattern == "RGGB");
    CHECK(keyword(result.image, "BAYERPAT") == nullptr);
    const Image truth = truth_at(scene, 2.0, 3);

    // The colours of the stars: the ratios of their light within 4 reference pixels against
    // the truth's.
    double worst_colour = 0.0;
    for (const auto& star : scene.stars) {
        std::array<double, 3> light{};
        std::array<double, 3> truth_light{};
        for (std::size_t c = 0; c < 3; ++c) {
            light[c] = measure(result.image, c, 2.0 * star.x, 2.0 * star.y, 8.0).flux;
            truth_light[c] = measure(truth, c, 2.0 * star.x, 2.0 * star.y, 8.0).flux;
        }
        for (const std::size_t c : {0U, 2U}) {
            const double ratio = (light[c] / light[1]) / (truth_light[c] / truth_light[1]);
            worst_colour = std::max(worst_colour, std::abs(ratio - 1.0));
        }
    }
    // Fringes: the colour of a star must stay the star's across its profile. Per channel the
    // mean above the sky in rings of one reference pixel about the star's centre, divided by
    // the star's share of light in the channel, is the same for every channel but for the
    // structures nearby; the drizzle's profiles less the truth's must therefore agree between
    // the channels. The fringe is the largest difference of red's and blue's from green's, as
    // a share of the peak of green's profile.
    constexpr std::size_t rings = 4;
    using Profile = std::array<std::array<double, rings>, 3>;
    const auto profile_of = [&](const Image& image, const starbench::test::TruthStar& star) {
        const auto cx = static_cast<std::int64_t>(2.0 * star.x);
        const auto cy = static_cast<std::int64_t>(2.0 * star.y);
        Profile sums{};
        std::array<double, rings> counts{};
        for (std::size_t c = 0; c < 3; ++c) {
            std::vector<double> ring;
            for (std::int64_t y = cy - 20; y <= cy + 20; ++y) {
                for (std::int64_t x = cx - 20; x <= cx + 20; ++x) {
                    const double r =
                        std::hypot(static_cast<double>(x - cx), static_cast<double>(y - cy));
                    if (r >= 14.0 && r <= 20.0 && x >= 0 && y >= 0 &&
                        x < static_cast<std::int64_t>(image.width()) &&
                        y < static_cast<std::int64_t>(image.height())) {
                        ring.push_back(image.plane(c)[static_cast<std::size_t>(y) * image.width() +
                                                      static_cast<std::size_t>(x)]);
                    }
                }
            }
            const double sky = starbench::test::median_of(ring);
            for (std::int64_t y = cy - 8; y <= cy + 8; ++y) {
                for (std::int64_t x = cx - 8; x <= cx + 8; ++x) {
                    const auto band = static_cast<std::size_t>(
                        std::hypot(static_cast<double>(x) + 0.5 - 2.0 * star.x,
                                   static_cast<double>(y) + 0.5 - 2.0 * star.y) /
                        2.0);
                    if (band >= rings) {
                        continue;
                    }
                    const auto at =
                        static_cast<std::size_t>(y) * image.width() + static_cast<std::size_t>(x);
                    sums[c][band] += (image.plane(c)[at] - sky) / star.colour[c];
                    counts[band] += c == 0 ? 1.0 : 0.0;
                }
            }
        }
        for (auto& channel : sums) {
            for (std::size_t band = 0; band < rings; ++band) {
                channel[band] /= counts[band];
            }
        }
        return sums;
    };
    double worst_fringe = 0.0;
    for (const auto& star : scene.stars) {
        const Profile drizzled = profile_of(result.image, star);
        const Profile true_profile = profile_of(truth, star);
        double peak = 0.0;
        double fringe = 0.0;
        for (std::size_t band = 0; band < rings; ++band) {
            peak = std::max(peak, true_profile[1][band]);
            const double green = drizzled[1][band] - true_profile[1][band];
            for (const std::size_t c : {0U, 2U}) {
                fringe =
                    std::max(fringe, std::abs(drizzled[c][band] - true_profile[c][band] - green));
            }
        }
        worst_fringe = std::max(worst_fringe, fringe / peak);
    }
    std::cout << "drizzle of a mosaic: largest colour ratio error of the stars " << worst_colour
              << ", largest colour fringe next to a star " << worst_fringe
              << " of its peak; empty pixels " << result.report.empty_share[0] << ", "
              << result.report.empty_share[1] << ", " << result.report.empty_share[2] << '\n';
    CHECK(worst_colour < 0.06);
    CHECK(worst_fringe < 0.12);
    // Green has two places of four, red and blue one: the weight follows.
    CHECK(result.report.median_weight[1] ==
          Catch::Approx(2.0 * result.report.median_weight[0]).epsilon(0.15));

    SECTION("a pattern offset by one column is respected") {
        // The same sky, recorded with GRBG at the first pixel; the header says RGGB with an
        // offset of one column, which is the same.
        const auto grbg = *starbench::parse_cfa_pattern("GRBG");
        SceneSet shifted = scene_frames(scene, 6, 41, grbg);
        const auto folder_plain = starbench::test::fresh_directory("drizzle_mosaic_plain");
        const auto plain = starbench::test::write_scene_record(folder_plain, shifted.frames,
                                                               shifted.transforms, 0);
        for (Image& frame : shifted.frames) {
            set_text(frame, "BAYERPAT", "RGGB");
            starbench::test::set_keyword(frame, "XBAYROFF", 1.0);
        }
        const auto folder_offset = starbench::test::fresh_directory("drizzle_mosaic_offset");
        const auto offset = starbench::test::write_scene_record(folder_offset, shifted.frames,
                                                                shifted.transforms, 0);
        DrizzleOptions offset_options = options;
        offset_options.integration.rejection = starbench::IntegrationRejection::none;
        const starbench::Drizzle a = starbench::drizzle_frames(plain, offset_options);
        const starbench::Drizzle b = starbench::drizzle_frames(offset, offset_options);
        CHECK(a.report.frames[0].pattern == "GRBG");
        CHECK(b.report.frames[0].pattern == "GRBG");
        CHECK(same_bits(a.image, b.image));
        // Read without the offset the colours would be swapped: red and green change places.
        for (Image& frame : shifted.frames) {
            std::erase_if(frame.metadata().keywords,
                          [](const starbench::HeaderKeyword& k) { return k.name == "XBAYROFF"; });
        }
        const auto folder_wrong = starbench::test::fresh_directory("drizzle_mosaic_wrong");
        const auto wrong = starbench::test::write_scene_record(folder_wrong, shifted.frames,
                                                               shifted.transforms, 0);
        const starbench::Drizzle c = starbench::drizzle_frames(wrong, offset_options);
        CHECK_FALSE(same_bits(a.image, c.image));
    }
}

TEST_CASE("the rejection removes a trail and hot pixels and keeps faint light", "[drizzle]") {
    Scene scene = star_scene(0.6);
    // A faint structure: its peak 2.5 times the noise of one frame.
    scene.blobs.push_back({50.0, 62.0, 0.005, 2.5, {1.0, 1.0, 1.0}});
    SceneSet set = scene_frames(scene, 12, 51);
    // Hot pixels at the same places of the sensor in every frame, and a satellite trail across
    // one frame.
    std::mt19937 generator(5);
    std::vector<std::size_t> hot;
    for (int k = 0; k < 25; ++k) {
        hot.push_back((generator() % height) * width + generator() % width);
    }
    // The same frames without them, drizzled without rejection: what the rejection must give.
    const auto clean_folder = starbench::test::fresh_directory("drizzle_rejection_clean");
    const auto clean_record =
        starbench::test::write_scene_record(clean_folder, set.frames, set.transforms, 0);
    DrizzleOptions without;
    without.integration.rejection = starbench::IntegrationRejection::none;
    const starbench::Drizzle clean = starbench::drizzle_frames(clean_record, without);
    for (Image& frame : set.frames) {
        for (const std::size_t at : hot) {
            frame.plane(0)[at] = 3.0F;
        }
    }
    for (std::size_t x = 0; x < width; ++x) {
        const double y = 10.0 + 0.6 * static_cast<double>(x);
        for (int dy = -1; dy <= 1; ++dy) {
            const auto row = static_cast<std::int64_t>(y) + dy;
            if (row >= 0 && row < static_cast<std::int64_t>(height)) {
                set.frames[4].plane(0)[static_cast<std::size_t>(row) * width + x] += 0.5F;
            }
        }
    }
    const auto folder = starbench::test::fresh_directory("drizzle_rejection");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);

    // The largest difference to the drizzle of the clean frames inside the field (away from the
    // edges that not every frame covers).
    const auto worst_against_clean = [&](const Image& image) {
        double worst = 0.0;
        for (std::size_t y = 16; y < image.height() - 16; ++y) {
            for (std::size_t x = 16; x < image.width() - 16; ++x) {
                const std::size_t at = y * image.width() + x;
                worst = std::max(worst, std::abs(static_cast<double>(image.plane(0)[at]) -
                                                 clean.image.plane(0)[at]));
            }
        }
        return worst;
    };
    const starbench::Drizzle plain = starbench::drizzle_frames(record, without);
    const starbench::Drizzle cleaned = starbench::drizzle_frames(record, DrizzleOptions{});
    REQUIRE(cleaned.report.first_pass);
    const double before = worst_against_clean(plain.image);
    const double after = worst_against_clean(cleaned.image);

    // The faint structure's light and the stars' light against those of the clean frames.
    // (Against the truth both differ by the normalisation of these small frames, see the test of
    // mosaics.)
    const double faint_truth = measure(clean.image, 0, 100.0, 124.0, 6.0).flux;
    const double faint = measure(cleaned.image, 0, 100.0, 124.0, 6.0).flux;
    double worst_star = 0.0;
    for (const auto& star : scene.stars) {
        const double a = measure(clean.image, 0, 2.0 * star.x, 2.0 * star.y, 5.0).flux;
        const double b = measure(cleaned.image, 0, 2.0 * star.x, 2.0 * star.y, 5.0).flux;
        worst_star = std::max(worst_star, std::abs(b - a) / a);
    }
    std::uint64_t low = 0;
    std::uint64_t high = 0;
    for (const auto& frame : cleaned.report.frames) {
        low += frame.rejected_low[0];
        high += frame.rejected_high[0];
    }
    const double samples = static_cast<double>(set.frames.size() * width * height);
    std::cout
        << "drizzle rejection: largest difference to the clean frames' drizzle without rejection "
        << before << ", with " << after << "; faint structure's light " << faint << " against "
        << faint_truth << "; largest star light difference " << worst_star << "; rejected low "
        << static_cast<double>(low) / samples << ", high " << static_cast<double>(high) / samples
        << " of the samples\n";
    CHECK(before > 0.1);
    CHECK(after < 0.01);
    CHECK(std::abs(faint - faint_truth) / faint_truth < 0.03);
    CHECK(worst_star < 0.03);
    CHECK(static_cast<double>(low + high) / samples < 0.01);
    CHECK(cleaned.report.rejected_high[0] == high);
}

namespace {

/// Frames of a star field large enough for the smooth background of the statistics (256 x 192
/// pixels: 4 x 3 cells), shifted by whole pixels, with a smooth linear gradient added to frames
/// 1 and 3 if gradient; mono or RGGB mosaics.
std::vector<Image> gradient_frames(bool gradient, bool mosaic,
                                   std::vector<FrameTransform>& transforms) {
    constexpr std::size_t side_x = 256;
    constexpr std::size_t side_y = 192;
    Scene scene;
    std::mt19937 generator(31);
    for (int k = 0; k < 40; ++k) {
        starbench::test::TruthStar star;
        star.x = 12.0 + static_cast<double>(generator() % 232);
        star.y = 12.0 + static_cast<double>(generator() % 168);
        star.flux = 0.05 + 0.01 * static_cast<double>(generator() % 20);
        star.sigma = 0.9;
        scene.stars.push_back(star);
    }
    const std::vector<std::array<double, 2>> shifts{
        {0.0, 0.0}, {3.0, -2.0}, {-4.0, 1.0}, {2.0, 5.0}};
    std::vector<Image> frames;
    transforms.clear();
    for (std::size_t k = 0; k < shifts.size(); ++k) {
        FrameTransform transform = FrameTransform::identity();
        transform.matrix[2] = shifts[k][0];
        transform.matrix[5] = shifts[k][1];
        SceneFrame frame;
        frame.width = side_x;
        frame.height = side_y;
        frame.transform = transform;
        frame.noise = 0.002;
        frame.seed = 700 + static_cast<unsigned>(k);
        frame.subsamples = 2;
        if (mosaic) {
            frame.mosaic = starbench::CfaPattern{};
        }
        Image image = starbench::test::render_scene(scene, frame);
        if (mosaic) {
            set_text(image, "BAYERPAT", "RGGB");
        }
        if (gradient && k % 2 == 1) {
            // Across the frame 0.05 along x and 0.03 along y: a raw spread several times the
            // noise.
            for (std::size_t y = 0; y < side_y; ++y) {
                for (std::size_t x = 0; x < side_x; ++x) {
                    image.plane(0)[y * side_x + x] +=
                        static_cast<float>(0.05 * static_cast<double>(x) / side_x +
                                           0.03 * static_cast<double>(y) / side_y);
                }
            }
        }
        frames.push_back(std::move(image));
        transforms.push_back(transform);
    }
    return frames;
}

} // namespace

TEST_CASE("drizzle measures scales and weights as integration does and leaves gradients out",
          "[drizzle]") {
    DrizzleOptions options;
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::none;
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        std::vector<FrameTransform> transforms;
        const std::vector<Image> plain = gradient_frames(false, mosaic, transforms);
        const std::vector<Image> sloped = gradient_frames(true, mosaic, transforms);
        const auto plain_folder = starbench::test::fresh_directory(
            mosaic ? "drizzle_gradient_plain_mosaic" : "drizzle_gradient_plain");
        const auto sloped_folder = starbench::test::fresh_directory(
            mosaic ? "drizzle_gradient_sloped_mosaic" : "drizzle_gradient_sloped");
        const starbench::Drizzle without = starbench::drizzle_frames(
            starbench::test::write_scene_record(plain_folder, plain, transforms, 0), options);
        const starbench::Drizzle with = starbench::drizzle_frames(
            starbench::test::write_scene_record(sloped_folder, sloped, transforms, 0), options);
        REQUIRE(with.report.included == sloped.size());
        REQUIRE(with.report.colour_mosaic == mosaic);
        // The gradient changes neither a frame's scale nor its weight.
        double worst_scale = 0.0;
        double worst_weight = 0.0;
        for (std::size_t k = 0; k < sloped.size(); ++k) {
            for (std::size_t c = 0; c < with.report.channels; ++c) {
                const auto& a = without.report.frames[k];
                const auto& b = with.report.frames[k];
                worst_scale = std::max(worst_scale, std::abs(b.scale[c] / a.scale[c] - 1.0));
                worst_weight = std::max(worst_weight, std::abs(b.weight[c] / a.weight[c] - 1.0));
            }
        }
        std::cout << "drizzle statistics of " << (mosaic ? "mosaics" : "mono frames")
                  << " with a gradient against those without: scales within " << worst_scale
                  << ", weights within " << worst_weight << '\n';
        CHECK(worst_scale < 0.01);
        CHECK(worst_weight < 0.02);
        if (mosaic) {
            continue;
        }
        // Mono frames: the same as integrate_frames measures on the same frames, but for the
        // samples outside the sky all frames see, which drizzle leaves out.
        std::vector<std::filesystem::path> paths;
        for (std::size_t k = 0; k < sloped.size(); ++k) {
            paths.push_back(sloped_folder / ("frame_" + std::to_string(k) + ".fits"));
        }
        starbench::IntegrationOptions integration = options.integration;
        integration.rejection_maps = false;
        const starbench::Integration integrated = starbench::integrate_frames(paths, integration);
        double worst_location = 0.0;
        worst_scale = 0.0;
        worst_weight = 0.0;
        for (std::size_t k = 0; k < sloped.size(); ++k) {
            const auto& d = with.report.frames[k];
            const auto& i = integrated.report.frames[k];
            CHECK(d.noise[0] == i.noise[0]);
            worst_location = std::max(worst_location, std::abs(d.location[0] - i.location[0]));
            worst_scale = std::max(worst_scale, std::abs(d.scale[0] / i.scale[0] - 1.0));
            worst_weight = std::max(worst_weight, std::abs(d.weight[0] / i.weight[0] - 1.0));
        }
        std::cout << "drizzle statistics against integration's: locations within " << worst_location
                  << ", scales within " << worst_scale << ", weights within " << worst_weight
                  << '\n';
        // The median of a frame with a gradient follows the area measured, the scale does not.
        CHECK(worst_location < 0.005);
        CHECK(worst_scale < 0.01);
        CHECK(worst_weight < 0.02);
    }
}

TEST_CASE("drizzle judges the samples in the rejection normalisation", "[drizzle]") {
    // Three exposures of a flat sky at 0.1, 0.2 and 0.3 with a noise of 0.001, a hot pixel in
    // the second.
    const auto folder = starbench::test::fresh_directory("drizzle_rejection_normalisation");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 3; ++k) {
        SceneFrame frame;
        frame.noise = 0.001;
        frame.seed = 800 + k;
        frame.subsamples = 1;
        Scene scene;
        scene.sky = 0.1 * static_cast<double>(k + 1);
        frames.push_back(starbench::test::render_scene(scene, frame));
        transforms.push_back(FrameTransform::identity());
    }
    constexpr std::size_t hot = 40 * width + 50;
    frames[1].plane(0)[hot] += 0.05F;
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options;
    options.scale = 1.0;
    options.integration.rejection_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.first_pass);
    std::uint64_t rejected = 0;
    for (const auto& frame : result.report.frames) {
        rejected += frame.rejected_low[0] + frame.rejected_high[0];
    }
    std::cout << "drizzle with additive rejection normalisation: " << rejected
              << " samples rejected, the hot pixel's frame "
              << result.report.frames[1].rejected_high[0] << " high\n";
    // The hot pixel goes, and nothing of the flat sky.
    CHECK(result.report.frames[1].rejected_high[0] >= 1);
    CHECK(rejected == result.report.frames[1].rejected_high[0]);
    CHECK(rejected <= 2);
    // Without output normalisation the result is the mean of the three levels.
    CHECK(result.image.plane(0)[hot] == Catch::Approx(0.2).margin(0.003));
    CHECK(result.image.plane(0)[10 * width + 10] == Catch::Approx(0.2).margin(0.003));

    // The output normalisation changes the result, not what is rejected.
    options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
    const starbench::Drizzle levelled = starbench::drizzle_frames(record, options);
    for (std::size_t k = 0; k < 3; ++k) {
        CHECK(levelled.report.frames[k].rejected_low == result.report.frames[k].rejected_low);
        CHECK(levelled.report.frames[k].rejected_high == result.report.frames[k].rejected_high);
    }
    CHECK(levelled.image.plane(0)[10 * width + 10] == Catch::Approx(0.1).margin(0.003));
}

TEST_CASE("the sigma limits of the drizzle count with every rejection method", "[drizzle]") {
    // Three frames of one value, their noise given, and a sample 9 times the noise above it in
    // the second: percentile clipping leaves it in the first result, and the sigma limits decide.
    const auto folder = starbench::test::fresh_directory("drizzle_sigma_every_method");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 3; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.1F);
        starbench::test::set_keyword(frame, "NOISE00", 0.0005);
        frames.push_back(std::move(frame));
        transforms.push_back(FrameTransform::identity());
    }
    frames[1].plane(0)[40 * width + 50] += 0.0045F;
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    const starbench::ProcessDeclaration& declaration = starbench::drizzle_integration_declaration();
    for (const char* method : {"percentile_clipping", "min_max", "linear_fit_clipping",
                               "generalised_esd", "sigma_clipping"}) {
        CAPTURE(method);
        starbench::ParameterSet parameters(declaration);
        parameters.set("rejection", std::string(method));
        parameters.set("rejection_normalisation", std::string("none"));
        parameters.set("normalisation", std::string("none"));
        parameters.set("weights", std::string("none"));
        parameters.set("rejection_tolerance", 0.0);
        const auto rejected = [&](double sigma_high) {
            parameters.set("sigma_high", sigma_high);
            const starbench::Drizzle result = starbench::drizzle_frames(
                record, starbench::drizzle_integration_options(parameters));
            return result.report.frames[1].rejected_high[0];
        };
        CHECK(rejected(3.0) == 1);
        CHECK(rejected(10.0) == 0);
        // The fields are not switched off.
        for (const char* identifier : {"sigma_low", "sigma_high"}) {
            CHECK(starbench::parameter_used(*declaration.find_parameter(identifier), parameters));
        }
    }
    starbench::ParameterSet none(declaration);
    none.set("rejection", std::string("none"));
    CHECK_FALSE(starbench::parameter_used(*declaration.find_parameter("sigma_low"), none));
}

TEST_CASE("drizzle rejects in frames without a spread", "[drizzle]") {
    // Three frames of one value each, their noise given: the offsets of an additive rejection
    // normalisation need no spread, so the first result is made and nothing is rejected but
    // the one sample that stands out.
    const auto folder = starbench::test::fresh_directory("drizzle_constant_frames");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 3; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.1F * static_cast<float>(k + 1));
        starbench::test::set_keyword(frame, "NOISE00", 0.001);
        frames.push_back(std::move(frame));
        transforms.push_back(FrameTransform::identity());
    }
    constexpr std::size_t hot = 40 * width + 50;
    frames[1].plane(0)[hot] += 0.05F;
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options;
    options.scale = 1.0;
    options.integration.rejection_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::none;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.first_pass);
    CHECK(result.report.frames[1].rejected_high[0] == 1);
    CHECK(result.report.frames[0].rejected_high[0] + result.report.frames[0].rejected_low[0] == 0);
    CHECK(result.report.frames[2].rejected_high[0] + result.report.frames[2].rejected_low[0] == 0);
    CHECK(result.image.plane(0)[10 * width + 10] == Catch::Approx(0.2).margin(1e-6));
}

TEST_CASE("a lone outlier's share is taken out of the spread of the samples it was made of",
          "[drizzle]") {
    // Four frames of 0.1, their noise 0.001 given, no normalisation, sigma clipping with limits
    // of 3 and no tolerance. At one pixel the third frame holds 0.19 and the fourth no sample
    // that counts: the integration keeps 0.1, 0.1 and 0.19 (a spread of 0.052 about 0.13), and
    // 0.19 taken out of those three leaves two samples without spread, so it goes. Taken out as
    // one of four, it would leave a spread of 0.041 and a high limit of 0.12, beyond its 0.06,
    // and stay. The fourth frame's sample is missing (a NaN), beyond the frame's edge, in a hole,
    // or there and rejected by the integration (min/max).
    const auto folder = starbench::test::fresh_directory("drizzle_outlier_spread");
    constexpr std::size_t hot = 40 * width + 48;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 4; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.1F);
        starbench::test::set_keyword(frame, "NOISE00", 0.001);
        frames.push_back(std::move(frame));
        transforms.push_back(FrameTransform::identity());
    }
    frames[2].plane(0)[hot] = 0.19F;
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::sigma_clipping;
    options.integration.sigma_low = 3.0;
    options.integration.sigma_high = 3.0;
    options.rejection_tolerance = 0.0;
    std::uint64_t rejected_fourth = 0;
    SECTION("the fourth frame's sample is not finite") { frames[3].plane(0)[hot] = nan; }
    SECTION("the pixel is beyond the fourth frame's edge") {
        // 60 pixels across, either way off the frame from column 48 of 96.
        transforms[3] = starbench::test::similarity(width, height, 0.0, 60.0, 0.0);
    }
    SECTION("the pixel is in a hole of the fourth frame") {
        // The pixel on the hole's first row.
        for (std::size_t y = 40; y < 50; ++y) {
            for (std::size_t x = 44; x < 54; ++x) {
                frames[3].plane(0)[y * width + x] = nan;
            }
        }
    }
    SECTION("the integration rejects the fourth frame's sample") {
        frames[3].plane(0)[hot] = 5.0F;
        options.integration.rejection = starbench::IntegrationRejection::min_max;
        options.integration.min_max_low = 0;
        options.integration.min_max_high = 1;
        rejected_fourth = 1;
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.first_pass);
    CHECK(result.report.frames[2].rejected_high[0] == 1);
    CHECK(result.report.frames[3].rejected_high[0] == rejected_fourth);
    for (const std::size_t k : {std::size_t{0}, std::size_t{1}}) {
        CHECK(result.report.frames[k].rejected_high[0] + result.report.frames[k].rejected_low[0] ==
              0);
    }
    CHECK(result.image.plane(0)[hot] == Catch::Approx(0.1).margin(1e-6));
}

TEST_CASE("sensor noise clipping in drizzle takes the gain from EGAIN of the frames", "[drizzle]") {
    // A sensor of 0.25 e-/DN and 1.5 e- read noise under a sky of 60 DN.
    const auto folder = starbench::test::fresh_directory("drizzle_egain");
    const auto scene = [&](const std::string& name, std::size_t count, bool recorded) {
        std::mt19937 random(5);
        std::vector<Image> frames;
        std::vector<FrameTransform> transforms;
        for (std::size_t k = 0; k < count; ++k) {
            Image frame(width, height, 1);
            std::poisson_distribution<int> light(60.0 * 0.25);
            std::normal_distribution<double> read(0.0, 1.5);
            for (float& sample : frame.plane(0)) {
                sample = static_cast<float>((static_cast<double>(light(random)) + read(random)) /
                                            0.25 / 65535.0);
            }
            starbench::test::set_keyword(frame, "NOISE00", 11.5 / 65535.0);
            if (recorded) {
                starbench::test::set_keyword(frame, "EGAIN", 0.25);
            }
            frames.push_back(std::move(frame));
            transforms.push_back(FrameTransform::identity());
        }
        return starbench::test::write_scene_record(folder / name, frames, transforms, 0);
    };
    const auto rejection_entry = [](const Image& image) {
        std::string history;
        for (const auto& keyword : image.metadata().keywords) {
            if (keyword.name == "HISTORY") {
                history += keyword.comment;
            }
        }
        return history;
    };
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::sensor_noise_clipping;
    options.integration.sensor_gain_from_header = true;
    const auto warned = [](const starbench::DrizzleReport& report) {
        return std::any_of(
            report.warnings.begin(), report.warnings.end(), [](const std::string& warning) {
                return warning.find("no frame records its gain") != std::string::npos;
            });
    };
    SECTION("recorded") {
        const auto result = starbench::drizzle_frames(scene("all", 8, true), options);
        REQUIRE(result.report.first_pass);
        CHECK_FALSE(warned(result.report));
        CHECK(result.report.options.integration.sensor_gain == 0.25);
        CHECK(result.report.options.integration.sensor_gain_from_header);
        CHECK(result.report.options.integration.sensor_read_noise ==
              Catch::Approx(1.5).margin(0.5));
        CHECK(rejection_entry(result.image).find("gain 0.25 e-/DN (EGAIN)") != std::string::npos);
    }
    SECTION("not recorded") {
        const auto result = starbench::drizzle_frames(scene("none", 8, false), options);
        CHECK(warned(result.report));
        CHECK(result.report.options.integration.sensor_gain == 1.0);
        CHECK(result.report.options.integration.sensor_read_noise == 10.0);
        CHECK(rejection_entry(result.image).find("EGAIN") == std::string::npos);
    }
    SECTION("too few frames for a rejection") {
        const auto result = starbench::drizzle_frames(scene("few", 2, true), options);
        REQUIRE_FALSE(result.report.first_pass);
        CHECK_FALSE(result.report.options.integration.sensor_gain_from_header);
        CHECK(rejection_entry(result.image).find("EGAIN") == std::string::npos);
    }
    SECTION("another rejection") {
        options.integration.rejection = starbench::IntegrationRejection::sigma_clipping;
        const auto result = starbench::drizzle_frames(scene("other", 8, true), options);
        REQUIRE(result.report.first_pass);
        CHECK_FALSE(result.report.options.integration.sensor_gain_from_header);
        CHECK(result.report.options.integration.sensor_gain == 1.0);
    }
}

TEST_CASE("a lone outlier's own curvature is taken out with the samples it was made of",
          "[drizzle]") {
    // The frames of the case above with the tolerance at its default and stars of FWHM 3 in the
    // record (a variance of 1.62 square pixels). The first result is 0.13 at the pixel, 0.1
    // about it: a Laplacian of 0.12, all of it the outlier's own, 4 x 0.06 / (3 - 1) among the
    // three samples kept. Taken out as one of four frames (4 x 0.06 / 3 = 0.08), the curvature
    // left would raise the high limit to 0.076, beyond the outlier's 0.06; taken out with the
    // three it leaves 0.027.
    const auto folder = starbench::test::fresh_directory("drizzle_outlier_curvature");
    constexpr std::size_t hot = 40 * width + 48;
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 4; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.1F);
        starbench::test::set_keyword(frame, "NOISE00", 0.001);
        frames.push_back(std::move(frame));
        transforms.push_back(FrameTransform::identity());
    }
    frames[2].plane(0)[hot] = 0.19F;
    frames[3].plane(0)[hot] = std::numeric_limits<float>::quiet_NaN();
    const auto path = starbench::test::write_scene_record(folder, frames, transforms, 0);
    starbench::RegistrationRecord record = starbench::read_registration_record(path);
    for (auto& frame : record.frames) {
        frame.median_fwhm = 3.0;
    }
    starbench::write_registration_record(record, path);
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::sigma_clipping;
    options.integration.sigma_low = 3.0;
    options.integration.sigma_high = 3.0;
    REQUIRE(options.rejection_tolerance == 0.8);
    const starbench::Drizzle result = starbench::drizzle_frames(path, options);
    REQUIRE(result.report.first_pass);
    REQUIRE(result.report.rejection_fwhm == 3.0);
    CHECK(result.report.frames[2].rejected_high[0] == 1);
    CHECK(result.image.plane(0)[hot] == Catch::Approx(0.1).margin(1e-6));
}

TEST_CASE("an outlier among samples equal but for the rounding of the first result leaves no "
          "spread",
          "[drizzle]") {
    // Three samples of 0.5, 0.5 and 0.5 + 2u at a pixel (u = 2^-24, the spacing of floats at
    // 0.5), the fourth frame's missing, a noise far below u, no tolerance. Their mean is
    // 0.5 + 2u / 3, which the first result holds as 0.5 + u: the outlier stands u above it, the
    // two others u below. The spread of the three about their own mean, with u taken out as the
    // outlier's share, would leave a spread of about 1.08 u where the two samples left are
    // equal, and a limit of three times that would keep it. Its deviation from the mean the
    // spread is about, 4u / 3, leaves nothing; that of the two others, 2u / 3, leaves the
    // spread of 0.5 and the outlier, 1.41 u, which keeps them.
    const auto folder = starbench::test::fresh_directory("drizzle_outlier_rounding");
    constexpr std::size_t hot = 40 * width + 48;
    const float outlier = std::nextafter(std::nextafter(0.5F, 1.0F), 1.0F);
    REQUIRE(static_cast<double>(outlier) == 0.5 + std::ldexp(1.0, -23));
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 4; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), 0.5F);
        starbench::test::set_keyword(frame, "NOISE00", 1e-10);
        frames.push_back(std::move(frame));
        transforms.push_back(FrameTransform::identity());
    }
    frames[2].plane(0)[hot] = outlier;
    frames[3].plane(0)[hot] = std::numeric_limits<float>::quiet_NaN();
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::sigma_clipping;
    options.integration.sigma_low = 3.0;
    options.integration.sigma_high = 3.0;
    options.rejection_tolerance = 0.0;
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.first_pass);
    CHECK(result.report.frames[0].rejected_low[0] == 0);
    CHECK(result.report.frames[1].rejected_low[0] == 0);
    CHECK(result.report.frames[2].rejected_high[0] == 1);
    CHECK(result.image.plane(0)[hot] == 0.5F);

    // spread_without itself, with the spread as a float holds it: the outlier's share taken out
    // with its deviation from the first result and from the samples' mean, and an ordinary case
    // that the rounding allowed for leaves as it was.
    const double u = std::ldexp(1.0, -24);
    const auto spread = static_cast<double>(static_cast<float>(std::sqrt(4.0 * u * u / 3.0)));
    const double offset = static_cast<double>(static_cast<float>(-u / 3.0));
    CHECK(starbench::detail::spread_without(spread, u, 3) > u);
    CHECK(starbench::detail::spread_without(spread, u - offset, 3,
                                            starbench::detail::float_rounding * u / 3.0) == 0.0);
    CHECK(starbench::detail::spread_without(spread, -u - offset, 3) ==
          Catch::Approx(std::sqrt(2.0) * u).epsilon(1e-6));
    CHECK(starbench::detail::spread_without(0.01, 0.02, 10, starbench::detail::float_rounding) ==
          starbench::detail::spread_without(0.01, 0.02, 10));
}

TEST_CASE("a sample on the horizon of a projective transformation is not judged", "[drizzle]") {
    // The matrix (1 0 0; 0 1 0; 2 0 1) maps the reference to the frame: the inverse's
    // denominator, 1 - 2 x, is 0 at x = 0.5, the centre of the frame's first column, whose
    // points lie at infinity. They are left unjudged, on either path of the judging, before any
    // of them is made a whole number; the second column's points lie off the first result.
    namespace detail = starbench::detail;
    constexpr std::size_t side = 8;
    FrameTransform transform = FrameTransform::identity();
    transform.matrix = {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 2.0, 0.0, 1.0};
    const detail::FrameToReference to_reference(transform, side, side, {});
    CHECK_FALSE(std::isfinite(to_reference(0.5, 3.5)[0]));
    Image first(side, side, 1);
    std::fill(first.plane(0).begin(), first.plane(0).end(), 0.1F);
    detail::KeptSpread kept_spread;
    kept_spread.spread = Image(side, side, 1);
    kept_spread.kept.assign(side * side, 4);
    kept_spread.offset = Image(side, side, 1);
    starbench::IntegratedFrame statistics;
    statistics.noise = {0.001};
    statistics.output_reference = {0.0};
    statistics.output_scale = {1.0};
    statistics.output_offset = {0.0};
    statistics.rejection_offset = {0.0};
    statistics.rejection_scale = {1.0};
    statistics.rejection_reference = {0.0};
    detail::PreparedFrame frame;
    frame.layout.width = side;
    frame.layout.height = side;
    frame.layout.channels = 1;
    frame.values.assign(side * side, 5.0F);
    frame.usable.assign(side * side, 1);
    DrizzleOptions options;
    for (const auto path : {detail::BlotLanes::scalar, detail::BlotLanes::lanes2}) {
        if (!detail::blot_lanes_available(path)) {
            continue;
        }
        CAPTURE(static_cast<int>(path));
        detail::use_blot_lanes(path);
        detail::PreparedFrame judged = frame;
        detail::DrizzlePlane excess;
        std::vector<std::uint64_t> low(1, 0);
        std::vector<std::uint64_t> high(1, 0);
        detail::reject_outliers(judged, excess, to_reference, first, kept_spread, statistics,
                                options, {}, low, high, {});
        detail::use_blot_lanes(path, true);
        for (std::size_t y = 0; y < side; ++y) {
            CHECK(excess[y * side] == 0.0F);
            CHECK(judged.usable[y * side] == 1);
        }
        CHECK(low[0] == 0);
    }
}

TEST_CASE("holes are reported and samples that are not finite weigh nothing", "[drizzle]") {
    const auto folder = starbench::test::fresh_directory("drizzle_holes");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (int k = 0; k < 2; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), k == 0 ? 0.2F : 0.3F);
        frames.push_back(frame);
        transforms.push_back(FrameTransform::identity());
    }
    // A block of NaN in the second frame: there only the first counts.
    for (std::size_t y = 20; y < 30; ++y) {
        for (std::size_t x = 40; x < 50; ++x) {
            frames[1].plane(0)[y * width + x] = std::numeric_limits<float>::quiet_NaN();
        }
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options = plain_options();
    options.scale = 2.0;
    options.drop_shrink = 0.4;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    const Image& weights = *result.weight_map;
    // The drop of frame pixel k covers output [2k + 0.6, 2k + 1.4] along each axis: every
    // output pixel receives 0.4 x 0.4 of it.
    std::size_t empty = 0;
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < weights.plane(0).size(); ++i) {
        const bool hole = weights.plane(0)[i] == 0.0F;
        empty += hole ? 1U : 0U;
        wrong += hole != std::isnan(result.image.plane(0)[i]) ? 1U : 0U;
    }
    CHECK(empty == 0);
    CHECK(wrong == 0);
    CHECK(result.report.empty_pixels[0] == 0);
    // The NaN block: only the first frame's value, half the weight.
    const std::size_t inside = (2 * 25) * (2 * width) + 2 * 45;
    CHECK(result.image.plane(0)[inside] == Catch::Approx(0.2));
    const std::size_t outside = (2 * 5) * (2 * width) + 2 * 5;
    CHECK(result.image.plane(0)[outside] == Catch::Approx(0.25));
    CHECK(weights.plane(0)[inside] == Catch::Approx(weights.plane(0)[outside] / 2.0));
    CHECK(result.report.frames[1].unusable_samples == 100);

    SECTION("drops too small to cover the grid leave holes") {
        options.kernel = starbench::DrizzleKernel::point;
        const starbench::Drizzle holes = starbench::drizzle_frames(record, options);
        // Every frame pixel's centre lands in one output pixel of its 2 x 2 cell.
        CHECK(holes.report.empty_share[0] == Catch::Approx(0.75).margin(0.01));
        CHECK(holes.report.empty_pixels[0] ==
              static_cast<std::uint64_t>(4 * width * height - width * height));
        bool warned = false;
        for (const std::string& warning : holes.report.warnings) {
            warned = warned || warning.find("75") != std::string::npos;
        }
        CHECK(warned);
        std::size_t nan = 0;
        for (const float value : holes.image.plane(0)) {
            nan += std::isnan(value) ? 1U : 0U;
        }
        CHECK(nan == holes.report.empty_pixels[0]);
    }
}

TEST_CASE("a sample whose drop with its frame's weight would overflow the sums weighs nothing",
          "[drizzle]") {
    // Two flat frames at 0.2 and 0.3, the second with a weight from its keyword far above the
    // first's. A sample, or a weight, within 2^100 by itself can still make a drop beyond the
    // largest float: such samples count as unusable, and the result stays finite.
    const auto folder = starbench::test::fresh_directory("drizzle_weighted_overflow");
    const auto drizzled = [&](double heavy, float spike) {
        std::vector<Image> frames;
        std::vector<FrameTransform> transforms;
        for (int k = 0; k < 2; ++k) {
            Image frame(width, height, 1);
            std::fill(frame.plane(0).begin(), frame.plane(0).end(), k == 0 ? 0.2F : 0.3F);
            starbench::test::set_keyword(frame, "MYWEIGHT", k == 0 ? 1.0 : heavy);
            frames.push_back(frame);
            transforms.push_back(FrameTransform::identity());
        }
        frames[1].plane(0)[10 * width + 10] = spike;
        const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
        DrizzleOptions options = plain_options();
        options.scale = 1.0;
        options.drop_shrink = 1.0;
        options.kernel = starbench::DrizzleKernel::point;
        options.integration.weighting = starbench::IntegrationWeighting::keyword;
        options.integration.weight_keyword = "MYWEIGHT";
        options.integration.minimum_weight = 0.0;
        return starbench::drizzle_frames(record, options);
    };
    SECTION("a sample below 2^100 times a weight of 2^40") {
        const starbench::Drizzle result = drizzled(std::ldexp(1.0, 40), std::ldexp(1.0F, 95));
        REQUIRE(result.report.frames[1].weight[0] == std::ldexp(1.0, 40));
        CHECK(result.report.frames[1].unusable_samples == 1);
        // Only the first frame's sample there; elsewhere the second frame's almost alone.
        CHECK(result.image.plane(0)[10 * width + 10] == Catch::Approx(0.2));
        CHECK(result.image.plane(0)[20 * width + 20] == Catch::Approx(0.3));
    }
    SECTION("a weight beyond 2^100") {
        const starbench::Drizzle result = drizzled(1e40, 0.3F);
        CHECK(result.report.frames[1].unusable_samples == width * height);
        std::size_t wrong = 0;
        for (const float value : result.image.plane(0)) {
            wrong += value == Catch::Approx(0.2) ? 0U : 1U;
        }
        CHECK(wrong == 0);
        for (const float value : result.weight_map->plane(0)) {
            wrong += std::isfinite(value) ? 0U : 1U;
        }
        CHECK(wrong == 0);
    }
}

TEST_CASE("a sample that normalisation takes beyond 2^100 weighs nothing", "[drizzle]") {
    // The second frame's sky is 2^-40 of the first's, and so is its weight: its sample of 2^100,
    // within the bound as read, is 2^140 normalised, beyond what float holds, though with the
    // weight its drop would be 2^100. It counts as unusable, and the result stays finite.
    const auto folder = starbench::test::fresh_directory("drizzle_normalised_beyond");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (int k = 0; k < 2; ++k) {
        const double sky = k == 0 ? 1.0 : std::ldexp(1.0, -40);
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), static_cast<float>(sky));
        starbench::test::set_keyword(frame, "MYWEIGHT", sky);
        frames.push_back(frame);
        transforms.push_back(FrameTransform::identity());
    }
    frames[1].plane(0)[10 * width + 10] = std::ldexp(1.0F, 100);
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.drop_shrink = 1.0;
    options.kernel = starbench::DrizzleKernel::point;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::multiplicative;
    options.integration.weighting = starbench::IntegrationWeighting::keyword;
    options.integration.weight_keyword = "MYWEIGHT";
    options.integration.minimum_weight = 0.0;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.frames[1].weight[0] == std::ldexp(1.0, -40));
    CHECK(result.report.frames[1].unusable_samples == 1);
    std::size_t wrong = 0;
    for (const float value : result.image.plane(0)) {
        wrong += value == Catch::Approx(1.0) ? 0U : 1U;
    }
    CHECK(wrong == 0);
}

TEST_CASE("a Gaussian drop that one pixel takes whole is bounded by its area", "[drizzle]") {
    // The second frame's pixels are 1.125 reference pixels wide: at scale 1 and a drop of 1 its
    // Gaussian drop covers 1.27 output pixels, all of which a pixel takes where the drop's centre
    // meets its centre. With a weight of 0.9 x 2^100 its samples of 0.3 stay within 2^100 for a
    // drop of area 1, not for theirs: they count as unusable, and the first frame's sky is left.
    // The same with a trace of perspective, whose drops differ in area from pixel to pixel.
    const double perspective = GENERATE(0.0, 1e-6);
    CAPTURE(perspective);
    const auto folder = starbench::test::fresh_directory("drizzle_gaussian_area");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (int k = 0; k < 2; ++k) {
        Image frame(width, height, 1);
        std::fill(frame.plane(0).begin(), frame.plane(0).end(), k == 0 ? 0.2F : 0.3F);
        starbench::test::set_keyword(frame, "MYWEIGHT", k == 0 ? 1.0 : 0.9 * std::ldexp(1.0, 100));
        frames.push_back(frame);
        FrameTransform transform = FrameTransform::identity();
        if (k == 1) {
            transform.matrix[0] = 1.0 / 1.125;
            transform.matrix[4] = 1.0 / 1.125;
            transform.matrix[6] = perspective;
        }
        transforms.push_back(transform);
    }
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.drop_shrink = 1.0;
    options.kernel = starbench::DrizzleKernel::gaussian;
    options.integration.weighting = starbench::IntegrationWeighting::keyword;
    options.integration.weight_keyword = "MYWEIGHT";
    options.integration.minimum_weight = 0.0;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    CHECK(result.report.frames[1].unusable_samples == width * height);
    std::size_t wrong = 0;
    for (std::size_t y = 4; y + 4 < height; ++y) {
        for (std::size_t x = 4; x + 4 < width; ++x) {
            wrong += result.image.plane(0)[y * width + x] == Catch::Approx(0.2) ? 0U : 1U;
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("samples the drops leave out are left out of the frames' statistics too", "[drizzle]") {
    // Two frames of sky at 0.2 and 0.3 with a noise of 0.001; in the second the upper 60 % of the
    // rows hold 2^101, beyond what a drop takes. Its location and noise come from the sky that
    // is left, which the additive normalisation brings to the first frame's.
    const auto folder = starbench::test::fresh_directory("drizzle_statistics_beyond");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    std::mt19937 generator(5);
    std::normal_distribution<double> noise(0.0, 0.001);
    for (int k = 0; k < 2; ++k) {
        Image frame(width, height, 1);
        for (float& sample : frame.plane(0)) {
            sample = static_cast<float>((k == 0 ? 0.2 : 0.3) + noise(generator));
        }
        frames.push_back(frame);
        transforms.push_back(FrameTransform::identity());
    }
    const std::size_t beyond_rows = height * 6 / 10;
    std::fill_n(frames[1].plane(0).begin(), beyond_rows * width, std::ldexp(1.0F, 101));
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options = plain_options();
    options.scale = 1.0;
    options.drop_shrink = 1.0;
    options.kernel = starbench::DrizzleKernel::point;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.weighting = starbench::IntegrationWeighting::noise;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    const starbench::DrizzledFrame& second = result.report.frames[1];
    CHECK(second.unusable_samples == beyond_rows * width);
    CHECK_THAT(second.location[0], Catch::Matchers::WithinAbs(0.3, 2e-4));
    CHECK_THAT(second.noise[0], Catch::Matchers::WithinRel(0.001, 0.1));
    CHECK_THAT(second.weight[0], Catch::Matchers::WithinRel(1.0, 0.2));
    // Below the rows beyond both frames count, at the first frame's sky.
    const std::size_t at = (height - 10) * width + width / 2;
    CHECK_THAT(result.weight_map->plane(0)[at], Catch::Matchers::WithinRel(2.0, 0.2));
    std::vector<double> lower;
    for (std::size_t i = (beyond_rows + 2) * width; i < height * width; ++i) {
        lower.push_back(result.image.plane(0)[i]);
    }
    std::sort(lower.begin(), lower.end());
    CHECK_THAT(lower[lower.size() / 2], Catch::Matchers::WithinAbs(0.2, 2e-4));
}

TEST_CASE("frames that do not fit the record are left out with a reason", "[drizzle]") {
    const Scene scene = star_scene(0.6);
    SceneSet set = scene_frames(scene, 6, 61);
    const auto folder = starbench::test::fresh_directory("drizzle_unfitting");
    const auto record_path =
        starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    starbench::RegistrationRecord record = starbench::read_registration_record(record_path);
    // Frame 1 is gone; frame 2 has another size; frame 3 was left out by the frame acceptance;
    // frame 4 failed; frame 5 has three channels.
    std::filesystem::remove(record.frames[1].input);
    starbench::test::save_frame(Image(width + 2, height, 1), record.frames[2].input);
    record.frames[3].status = starbench::RegisteredFrame::Status::rejected;
    record.frames[3].error = "too few stars";
    record.frames[4].status = starbench::RegisteredFrame::Status::failed;
    record.frames[4].error = "no match";
    starbench::test::save_frame(Image(width, height, 3), record.frames[5].input);
    // Paths relative to the record's folder are found there.
    record.frames[0].input = record.frames[0].input.filename();
    const starbench::Drizzle result = starbench::drizzle_frames(record, folder, plain_options());
    REQUIRE(result.report.frames.size() == 6);
    CHECK(result.report.included == 1);
    CHECK(result.report.frames[0].included);
    CHECK(result.report.frames[0].path == folder / "frame_0.fits");
    for (std::size_t k = 1; k < 6; ++k) {
        CAPTURE(k, result.report.frames[k].reason);
        CHECK_FALSE(result.report.frames[k].included);
        CHECK_FALSE(result.report.frames[k].reason.empty());
    }
    CHECK_THAT(result.report.frames[3].reason, ContainsSubstring("too few stars"));
    CHECK_THAT(result.report.frames[4].reason, ContainsSubstring("no match"));

    SECTION("without a usable frame there is no result") {
        record.frames[0].status = starbench::RegisteredFrame::Status::failed;
        record.frames[5].status = starbench::RegisteredFrame::Status::failed;
        CHECK_THROWS_AS(starbench::drizzle_frames(record, folder, plain_options()),
                        starbench::ProcessError);
    }
}

TEST_CASE("drizzle measures anew the PSF signals of another profile among mixed ones",
          "[drizzle]") {
    // Four frames of one field. Three carry the PSF signal as it is measured now, the fourth
    // one of an earlier profile that reads ten times the light.
    const Scene scene = star_scene(0.9);
    SceneSet set = scene_frames(scene, 4, 91);
    const auto mark = [&](Image& frame, const char* profile, double factor) {
        starbench::PsfSignal signal = starbench::measure_psf_signal(frame);
        for (auto& channel : signal.channels) {
            channel.flux *= factor;
            channel.mean_flux *= factor;
        }
        signal.profile = profile;
        for (const auto& k : starbench::psf_signal_keywords(signal)) {
            frame.metadata().keywords.push_back(k);
        }
    };
    const auto weights = [&](const char* name, const char* others) {
        std::vector<Image> frames = set.frames;
        for (std::size_t k = 0; k < 3; ++k) {
            mark(frames[k], others, 1.0);
        }
        mark(frames[3], "Moffat", 10.0);
        const auto folder = starbench::test::fresh_directory(name);
        const auto record = starbench::test::write_scene_record(folder, frames, set.transforms, 0);
        DrizzleOptions options;
        options.scale = 1.0;
        options.integration.weighting = starbench::IntegrationWeighting::psf_signal;
        options.integration.rejection = starbench::IntegrationRejection::none;
        const starbench::Drizzle result = starbench::drizzle_frames(record, options);
        std::vector<double> list;
        for (const auto& frame : result.report.frames) {
            list.push_back(frame.weight.at(0));
        }
        return list;
    };
    // Mixed: the fourth is measured as the others are, and weighs as they do.
    const std::vector<double> mixed = weights("drizzle_psf_mixed", "Moffat4");
    std::cout << "drizzle PSF signal weights, profiles mixed: " << mixed[0] << " " << mixed[3]
              << "\n";
    CHECK(mixed[3] / mixed[0] > 0.7);
    CHECK(mixed[3] / mixed[0] < 1.4);
    // All of the earlier profile: the values of the headers stand, a hundred times the weight.
    const std::vector<double> earlier = weights("drizzle_psf_earlier", "Moffat");
    CHECK(earlier[3] / earlier[0] > 50.0);
}

TEST_CASE("drizzle warns of a replaced reference, a frame that dominates and an earlier profile",
          "[drizzle]") {
    // Five frames of one field with their noise and PSF signal in the header; the weights are
    // those of the PSF signal, proportional to the light given for each.
    const auto warnings = [](const char* name, const std::vector<double>& light,
                             const char* profile, std::size_t drizzled) {
        SceneSet set = scene_frames(star_scene(0.9), light.size(), 57);
        for (std::size_t k = 0; k < light.size(); ++k) {
            Image& frame = set.frames[k];
            starbench::test::set_keyword(frame, "NOISE00", 0.002);
            starbench::test::set_keyword(frame, "PSFFLX00", light[k]);
            starbench::test::set_keyword(frame, "PSFMFL00", 1.0);
            starbench::test::set_keyword(frame, "PSFMST00", 1.0);
            starbench::test::set_keyword(frame, "PSFSGN00", 40.0);
            frame.metadata().keywords.push_back({"PSFSGTYP", std::string(profile), ""});
        }
        const auto folder = starbench::test::fresh_directory(name);
        const auto record =
            starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
        DrizzleOptions options = plain_options();
        options.scale = 1.0;
        options.integration.weighting = starbench::IntegrationWeighting::psf_signal;
        const starbench::Drizzle result = starbench::drizzle_frames(record, options);
        CHECK(result.report.included == drizzled);
        return result.report.warnings;
    };
    const auto count = [](const std::vector<std::string>& list, std::string_view part) {
        return std::count_if(list.begin(), list.end(), [&](const std::string& warning) {
            return warning.find(part) != std::string::npos;
        });
    };
    const std::string present(starbench::psf_signal_profile);
    const std::string replaced = "is the reference instead";
    const std::string dominates = "times the median weight of the frames";
    const std::string earlier = "measured with an earlier profile";

    const auto even =
        warnings("drizzle_warnings_even", {1.0, 1.0, 1.0, 1.0, 1.0}, present.c_str(), 5);
    CHECK(count(even, replaced) == 0);
    CHECK(count(even, dominates) == 0);
    CHECK(count(even, earlier) == 0);
    const auto weak =
        warnings("drizzle_warnings_weak", {1e-4, 1.0, 1.0, 1.1, 1.0}, present.c_str(), 4);
    CHECK(count(weak, replaced) == 1);
    CHECK(count(weak, dominates) == 0);
    const auto strong =
        warnings("drizzle_warnings_strong", {1.0, 1.0, 4.0, 1.0, 1.0}, present.c_str(), 5);
    CHECK(count(strong, dominates) == 1);
    CHECK(count(strong, replaced) == 0);
    const auto old = warnings("drizzle_warnings_old", {1.0, 1.0, 1.0, 1.0, 1.0}, "Moffat", 5);
    CHECK(count(old, earlier) == 1);
}

TEST_CASE("the drizzle's header carries the solution scaled and the history", "[drizzle]") {
    const Scene scene = star_scene(0.6);
    SceneSet set = scene_frames(scene, 4, 71, *starbench::parse_cfa_pattern("RGGB"));
    starbench::WorldCoordinates solution;
    solution.reference = {150.0, 30.0};
    solution.reference_pixel = {48.0, 40.0};
    solution.matrix = {-2e-4, 0.0, 0.0, 2e-4};
    starbench::FluxScale flux;
    flux.channels = {
        {.zero_point = 21.5, .zero_point_error = 0.01, .pivot_wavelength = 550.0, .passband = "V"}};
    flux.pixel_scale = 0.72;
    for (Image& frame : set.frames) {
        starbench::write_world_coordinates(frame.metadata(), solution);
        starbench::test::set_keyword(frame, "XPIXSZ", 3.76);
        starbench::test::set_keyword(frame, "NCOMBINE", 1.0);
        starbench::test::set_keyword(frame, "EXPTIME", 90.0);
        starbench::test::set_keyword(frame, "PSFFLX00", 12.0);
        starbench::write_flux_scale(frame.metadata(), flux);
    }
    const auto folder = starbench::test::fresh_directory("drizzle_header");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    DrizzleOptions options;
    options.scale = 2.5;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    CHECK(result.image.width() == 240);
    CHECK(result.image.height() == 200);
    const auto reading = starbench::read_world_coordinates(result.image.metadata());
    REQUIRE(reading.solution);
    // The same sky at the same place of the field.
    for (const auto& p : {std::array<double, 2>{10.0, 12.0}, std::array<double, 2>{80.0, 70.0}}) {
        const auto before = solution.pixel_to_sky({p[0], p[1]});
        const auto after = reading.solution->pixel_to_sky({2.5 * p[0], 2.5 * p[1]});
        CHECK(starbench::angular_distance(before, after) * 3600.0 < 1e-3);
    }
    const auto* pixel = keyword(result.image, "XPIXSZ");
    REQUIRE(pixel != nullptr);
    CHECK(std::get<double>(pixel->value) == Catch::Approx(3.76 / 2.5));
    CHECK(keyword(result.image, "BAYERPAT") == nullptr);
    const auto* combined = keyword(result.image, "NCOMBINE");
    REQUIRE(combined != nullptr);
    CHECK(std::get<std::int64_t>(combined->value) == 4);
    // The exposure is the total of the frames, that of each is DIT, as for an integration.
    for (const auto& [name, seconds] :
         {std::pair<const char*, double>{"EXPTIME", 360.0}, {"TEXPTIME", 360.0}, {"DIT", 90.0}}) {
        const auto* exposure = keyword(result.image, name);
        REQUIRE(exposure != nullptr);
        CHECK(std::get<double>(exposure->value) == seconds);
    }
    CHECK(keyword(result.image, "PSFFLX00") == nullptr);
    // The flux calibration was that of the reference frame alone, and the report says that it went.
    CHECK_FALSE(starbench::holds_flux_scale(result.image.metadata()));
    CHECK_FALSE(starbench::holds_flux_scale(result.weight_map->metadata()));
    CHECK(std::count_if(result.report.warnings.begin(), result.report.warnings.end(),
                        [](const std::string& warning) {
                            return warning.find("flux calibration") != std::string::npos;
                        }) == 1);
    std::size_t drizzle_history = 0;
    for (const auto& k : result.image.metadata().keywords) {
        if (k.name == "HISTORY" && k.comment.find("drizzle") != std::string::npos) {
            ++drizzle_history;
        }
    }
    CHECK(drizzle_history > 0);
    REQUIRE(result.weight_map);
    CHECK(result.weight_map->channels() == 3);
}

TEST_CASE("the drizzle's header has the pixel size of the reference where that is not drizzled",
          "[drizzle]") {
    // Frames of a finer sampling than the reference's, which the record rejects.
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    std::mt19937 generator(3);
    const double finer = GENERATE(1.0, 1.003, 1.25);
    CAPTURE(finer);
    for (std::size_t k = 0; k < 3; ++k) {
        Image frame(width, height, 1);
        for (float& value : frame.plane(0)) {
            value = static_cast<float>(0.2 + 0.01 * starbench::test::gaussian(generator));
        }
        starbench::test::set_keyword(frame, "XPIXSZ", 4.0);
        starbench::test::set_keyword(frame, "YPIXSZ", 4.0);
        starbench::test::set_keyword(frame, "PIXSCALE", 1.0);
        frames.push_back(std::move(frame));
        FrameTransform transform;
        transform.model = starbench::TransformModel::similarity;
        transform.matrix =
            starbench::test::similarity_matrix(width, height, 0.0, k == 0 ? 1.0 : finer, 0.0, 0.0);
        transforms.push_back(transform);
    }
    const auto folder = starbench::test::fresh_directory("drizzle_other_reference");
    const auto path = starbench::test::write_scene_record(folder, frames, transforms, 0);
    starbench::RegistrationRecord record = starbench::read_registration_record(path);
    record.frames[0].status = starbench::RegisteredFrame::Status::rejected;
    record.frames[0].error = "too few stars";
    DrizzleOptions options = plain_options();
    options.scale = 2.0;
    const starbench::Drizzle result = starbench::drizzle_frames(record, folder, options);
    REQUIRE(result.report.included == 2);
    // A pixel of the reference is finer times as large as one of the frames; Star Alignment's bound
    // of 0.5 % holds here too.
    const double factor = finer > 1.005 ? finer : 1.0;
    for (const auto& [name, size] :
         {std::pair<const char*, double>{"XPIXSZ", 4.0}, {"YPIXSZ", 4.0}, {"PIXSCALE", 1.0}}) {
        CAPTURE(name);
        const auto* value = keyword(result.image, name);
        REQUIRE(value != nullptr);
        CHECK(std::get<double>(value->value) == Catch::Approx(size * factor / options.scale));
    }
}

TEST_CASE("every colour of a large mosaic is measured", "[drizzle]") {
    // Frames of 2048 x 2048: the statistics take every second row, which evenly spaced would
    // all be odd rows and hold no red sample. Each colour has a sky and a noise of its own.
    constexpr std::size_t side = 2048;
    const auto rggb = *starbench::parse_cfa_pattern("RGGB");
    const std::array<float, 4> sky{0.10F, 0.20F, 0.20F, 0.30F};
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    for (unsigned k = 0; k < 2; ++k) {
        Image image(side, side, 1);
        std::mt19937 generator(900 + k);
        std::normal_distribution<float> noise(0.0F, 0.002F);
        for (std::size_t y = 0; y < side; ++y) {
            for (std::size_t x = 0; x < side; ++x) {
                image.at(x, y) = sky[(y % 2) * 2 + x % 2] + noise(generator);
            }
        }
        set_text(image, "BAYERPAT", rggb.text());
        frames.push_back(std::move(image));
        transforms.push_back(FrameTransform::identity());
    }
    const auto folder = starbench::test::fresh_directory("drizzle_large_mosaic");
    const auto record = starbench::test::write_scene_record(folder, frames, transforms, 0);
    DrizzleOptions options;
    options.scale = 1.0;
    options.integration.rejection = starbench::IntegrationRejection::none;
    const starbench::Drizzle result = starbench::drizzle_frames(record, options);
    REQUIRE(result.report.colour_mosaic);
    for (const auto& frame : result.report.frames) {
        REQUIRE(frame.location.size() == 3);
        CHECK(std::abs(frame.location[0] - 0.10) < 0.001);
        CHECK(std::abs(frame.location[1] - 0.20) < 0.001);
        CHECK(std::abs(frame.location[2] - 0.30) < 0.001);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(frame.scale[c] > 0.0);
        }
    }
}

TEST_CASE("the drizzle refuses options outside their ranges", "[drizzle]") {
    const SceneSet set = scene_frames(star_scene(0.6), 3, 81);
    const auto folder = starbench::test::fresh_directory("drizzle_options");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    const auto refused = [&](const std::function<void(DrizzleOptions&)>& change) {
        DrizzleOptions options;
        change(options);
        CHECK_THROWS_AS(starbench::drizzle_frames(record, options), starbench::ParameterError);
    };
    refused([](DrizzleOptions& o) {
        o.integration.local_normalisation.push_back(
            std::make_shared<starbench::LocalNormalisationData>());
    });
    refused([](DrizzleOptions& o) { o.scale = 0.9; });
    refused([](DrizzleOptions& o) { o.scale = 4.1; });
    refused([](DrizzleOptions& o) { o.scale = std::numeric_limits<double>::quiet_NaN(); });
    refused([](DrizzleOptions& o) { o.drop_shrink = 0.0; });
    refused([](DrizzleOptions& o) { o.drop_shrink = 1.01; });
    refused([](DrizzleOptions& o) { o.rejection_tolerance = -0.1; });
    refused([](DrizzleOptions& o) {
        o.integration.combination = starbench::IntegrationCombination::median;
    });
    CHECK(starbench::drizzle_kernel_from("gaussian") == starbench::DrizzleKernel::gaussian);
    CHECK(starbench::drizzle_kernel_from("circular") == starbench::DrizzleKernel::circular);
    CHECK_FALSE(starbench::drizzle_kernel_from("lanczos"));
}

TEST_CASE("the drizzle gives the same bits for every number of threads and memory budget",
          "[drizzle]") {
    const Scene scene = star_scene(0.6, {1.0, 0.7, 0.4}, {0.35, 0.6, 1.0});
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        SceneSet set = mosaic ? scene_frames(scene, 7, 91, *starbench::parse_cfa_pattern("BGGR"))
                              : scene_frames(scene, 7, 91, std::nullopt, 3, 0.3);
        for (Image& frame : set.frames) {
            starbench::test::add_special_values(frame, 3);
        }
        const auto folder =
            starbench::test::fresh_directory(mosaic ? "drizzle_bits_mosaic" : "drizzle_bits");
        const auto record =
            starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
        std::optional<starbench::Drizzle> first;
        for (const unsigned threads : {1U, 3U, 8U}) {
            for (const std::size_t budget : {std::size_t{1} << 30U, std::size_t{200000}}) {
                CAPTURE(threads, budget);
                DrizzleOptions options;
                options.scale = 1.7;
                options.integration.memory_budget = budget;
                starbench::ExecutionContext context;
                context.thread_limit = threads;
                starbench::Drizzle result = starbench::drizzle_frames(record, options, context);
                std::size_t infinite = 0;
                for (std::size_t c = 0; c < result.image.channels(); ++c) {
                    for (const float value : result.image.plane(c)) {
                        infinite += std::isinf(value) ? 1U : 0U;
                    }
                }
                CHECK(infinite == 0);
                // The median weight is the middle of the positive weights as nth_element finds it.
                for (std::size_t c = 0; c < result.weight_map->channels(); ++c) {
                    std::vector<float> positive;
                    for (const float w : result.weight_map->plane(c)) {
                        if (w > 0.0F) {
                            positive.push_back(w);
                        }
                    }
                    REQUIRE_FALSE(positive.empty());
                    const auto middle =
                        positive.begin() + static_cast<std::ptrdiff_t>(positive.size() / 2);
                    std::nth_element(positive.begin(), middle, positive.end());
                    CHECK(result.report.median_weight[c] == static_cast<double>(*middle));
                }
                if (!first) {
                    first = std::move(result);
                    continue;
                }
                CHECK(same_bits(result.image, first->image));
                CHECK(same_bits(*result.weight_map, *first->weight_map));
            }
        }
    }
}

TEST_CASE("circular drops give the same bits for every number of threads and memory budget",
          "[drizzle]") {
    const SceneSet set = scene_frames(star_scene(0.6), 5, 93);
    const auto folder = starbench::test::fresh_directory("drizzle_circular_bits");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    std::optional<starbench::Drizzle> first;
    for (const unsigned threads : {1U, 3U, 8U}) {
        for (const std::size_t budget : {std::size_t{1} << 30U, std::size_t{200000}}) {
            CAPTURE(threads, budget);
            DrizzleOptions options;
            options.kernel = starbench::DrizzleKernel::circular;
            options.scale = 4.0;
            options.integration.memory_budget = budget;
            starbench::ExecutionContext context;
            context.thread_limit = threads;
            starbench::Drizzle result = starbench::drizzle_frames(record, options, context);
            CHECK(result.image.width() == 4 * width);
            if (!first) {
                first = std::move(result);
                continue;
            }
            CHECK(same_bits(result.image, first->image));
            CHECK(same_bits(*result.weight_map, *first->weight_map));
        }
    }
}

TEST_CASE("a cancelled drizzle leaves no files behind", "[drizzle]") {
    const SceneSet set = scene_frames(star_scene(0.6), 5, 101);
    const auto folder = starbench::test::fresh_directory("drizzle_cancel");
    const auto record = starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
    const auto temporary = starbench::test::fresh_directory("drizzle_cancel_temporary");
    for (const double at : {0.1, 0.3, 0.6, 0.9}) {
        CAPTURE(at);
        std::atomic<bool> cancel{false};
        std::atomic<bool> seen_files{false};
        starbench::ExecutionContext context;
        context.cancel = &cancel;
        context.progress = [&](double fraction) {
            if (!files_in(temporary).empty()) {
                seen_files = true;
            }
            if (fraction >= at) {
                cancel = true;
            }
        };
        DrizzleOptions options;
        options.integration.temporary_directory = temporary;
        CHECK_THROWS_AS(starbench::drizzle_frames(record, options, context),
                        starbench::ProcessCancelled);
        CHECK(files_in(temporary).empty());
        if (at == 0.3) {
            CHECK(seen_files);
        }
    }
}

namespace {

/// A star series: stars of one FWHM on a grid of a reference of series_side pixels, each at a
/// random place within its cell and of a peak spread evenly in its logarithm from 5 to 1000 times
/// the noise of a frame; frames shifted by random fractions of pixels, every fourth turned by 180
/// degrees, each with its own seeing (the FWHM times 1 plus up to +-seeing_spread, the light
/// kept); every pixel the integral of the stars' Gaussians over its square plus a sky of 0.1, a
/// sky noise of 0.002 and the stars' shot noise at the sky's gain. The stars are white, so the
/// frames are also RGGB mosaics of them (with mosaic, BAYERPAT says so).
constexpr std::size_t series_side = 240;
constexpr double series_spacing = 20.0;
constexpr double series_sky = 0.1;
constexpr double series_noise = 0.002;

struct SeriesStar {
    double x = 0.0;
    double y = 0.0;
    double flux = 0.0;
};

struct StarSeries {
    double sigma = 0.0;
    std::vector<SeriesStar> stars;
    std::vector<double> seeing;
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
};

double gaussian_cdf(double t) { return 0.5 * std::erfc(-t / std::numbers::sqrt2); }

StarSeries star_series(double fwhm, std::size_t count, double seeing_spread, unsigned seed,
                       bool mosaic = false) {
    StarSeries series;
    series.sigma = fwhm / (2.0 * std::sqrt(2.0 * std::log(2.0)));
    std::mt19937 generator(seed);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    for (double y = 12.0; y < static_cast<double>(series_side) - 12.0; y += series_spacing) {
        for (double x = 12.0; x < static_cast<double>(series_side) - 12.0; x += series_spacing) {
            SeriesStar star;
            star.x = x + uniform(0.0, 1.0);
            star.y = y + uniform(0.0, 1.0);
            const double peak = series_noise * 5.0 * std::pow(200.0, uniform(0.0, 1.0));
            star.flux = peak * 2.0 * std::numbers::pi * series.sigma * series.sigma;
            series.stars.push_back(star);
        }
    }
    for (std::size_t k = 0; k < count; ++k) {
        const double degrees = k % 4 == 3 ? 180.0 : 0.0;
        const double dx = k == 0 ? 0.0 : uniform(-4.0, 4.0);
        const double dy = k == 0 ? 0.0 : uniform(-4.0, 4.0);
        const FrameTransform transform =
            starbench::test::similarity(series_side, series_side, degrees, dx, dy);
        const double sigma = series.sigma * (1.0 + seeing_spread * uniform(-1.0, 1.0));
        series.seeing.push_back(sigma / series.sigma);
        // The light of every pixel, from the stars near it: the footprint of a pixel on the
        // reference is a square, its edges the images of its corners.
        std::vector<double> light(series_side * series_side, series_sky);
        const auto reach = static_cast<std::int64_t>(std::ceil(6.0 * sigma)) + 2;
        for (const SeriesStar& star : series.stars) {
            const auto centre = transform.apply(star.x, star.y);
            const auto cx = static_cast<std::int64_t>(centre[0]);
            const auto cy = static_cast<std::int64_t>(centre[1]);
            for (std::int64_t j = cy - reach; j <= cy + reach; ++j) {
                for (std::int64_t i = cx - reach; i <= cx + reach; ++i) {
                    if (i < 0 || j < 0 || i >= static_cast<std::int64_t>(series_side) ||
                        j >= static_cast<std::int64_t>(series_side)) {
                        continue;
                    }
                    const auto a =
                        *transform.invert(static_cast<double>(i), static_cast<double>(j));
                    const auto b =
                        *transform.invert(static_cast<double>(i + 1), static_cast<double>(j + 1));
                    const double x0 = std::min(a[0], b[0]) - star.x;
                    const double x1 = std::max(a[0], b[0]) - star.x;
                    const double y0 = std::min(a[1], b[1]) - star.y;
                    const double y1 = std::max(a[1], b[1]) - star.y;
                    light[static_cast<std::size_t>(j) * series_side +
                          static_cast<std::size_t>(i)] +=
                        star.flux * (gaussian_cdf(x1 / sigma) - gaussian_cdf(x0 / sigma)) *
                        (gaussian_cdf(y1 / sigma) - gaussian_cdf(y0 / sigma));
                }
            }
        }
        Image image(series_side, series_side, 1);
        std::mt19937 noise(seed * 1000 + static_cast<unsigned>(k));
        for (std::size_t i = 0; i < light.size(); ++i) {
            const double sigma_noise = series_noise * std::sqrt(light[i] / series_sky);
            image.plane(0)[i] =
                static_cast<float>(light[i] + sigma_noise * starbench::test::gaussian(noise));
        }
        if (mosaic) {
            set_text(image, "BAYERPAT", "RGGB");
        }
        series.frames.push_back(std::move(image));
        series.transforms.push_back(transform);
    }
    return series;
}

/// Per star of the series: the peak of the drizzle at scale 2 above the median of a ring about
/// the star.
std::vector<double> series_peaks(const StarSeries& series, const Image& image,
                                 std::size_t channel = 0) {
    std::vector<double> peaks;
    const auto side = static_cast<std::int64_t>(image.width());
    for (const SeriesStar& star : series.stars) {
        const double x = 2.0 * star.x;
        const double y = 2.0 * star.y;
        std::vector<double> ring;
        double peak = -std::numeric_limits<double>::infinity();
        for (auto j = static_cast<std::int64_t>(y) - 9; j <= static_cast<std::int64_t>(y) + 9;
             ++j) {
            for (auto i = static_cast<std::int64_t>(x) - 9; i <= static_cast<std::int64_t>(x) + 9;
                 ++i) {
                if (i < 0 || j < 0 || i >= side || j >= side) {
                    continue;
                }
                const double value = image.plane(channel)[static_cast<std::size_t>(j * side + i)];
                const double r =
                    std::hypot(static_cast<double>(i) + 0.5 - x, static_cast<double>(j) + 0.5 - y);
                if (r <= 2.5) {
                    peak = std::max(peak, value);
                } else if (r >= 7.0 && r <= 9.0) {
                    ring.push_back(value);
                }
            }
        }
        peaks.push_back(peak - starbench::test::median_of(ring));
    }
    return peaks;
}

/// An outlier added to the frames of a series: the samples it raised (frame, pixel), and
/// whether it lies on a star (within two FWHM of a star's centre).
struct Outlier {
    enum class Kind { hot, cosmic, trail } kind = Kind::hot;
    std::vector<std::array<std::size_t, 2>> samples;
    std::size_t frame = 0;
    bool on_star = false;
};

/// Adds hot pixels (the same 60 places of the sensor in every frame, 5 to 250 times the noise),
/// cosmic-ray hits (15 per frame, 10 to 1000 times the noise, of one, two or four pixels) and
/// three satellite trails (3, 10 and 100 times the noise, a Gaussian cross-section of 0.8
/// pixels, cut into pieces of 10 pixels) to the frames; returns them.
std::vector<Outlier> add_outliers(StarSeries& series, unsigned seed) {
    std::mt19937 generator(seed);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    const auto noise_times = [&](double low, double high) {
        return series_noise * low * std::pow(high / low, uniform(0.0, 1.0));
    };
    const double fwhm = series.sigma * 2.0 * std::sqrt(2.0 * std::log(2.0));
    const auto on_star = [&](std::size_t frame, double x, double y) {
        const auto point = *series.transforms[frame].invert(x, y);
        for (const SeriesStar& star : series.stars) {
            if (std::hypot(point[0] - star.x, point[1] - star.y) < 2.0 * fwhm) {
                return true;
            }
        }
        return false;
    };
    const auto side = static_cast<std::int64_t>(series_side);
    std::vector<Outlier> outliers;
    std::vector<std::pair<std::size_t, double>> hot;
    for (int n = 0; n < 60; ++n) {
        // Draw in a fixed order, independent of function argument evaluation order.
        const double value = noise_times(5.0, 250.0);
        const auto y = generator() % series_side;
        const auto x = generator() % series_side;
        hot.emplace_back(y * series_side + x, value);
    }
    for (std::size_t k = 0; k < series.frames.size(); ++k) {
        auto plane = series.frames[k].plane(0);
        for (const auto& [at, value] : hot) {
            plane[at] += static_cast<float>(value);
            Outlier outlier;
            outlier.kind = Outlier::Kind::hot;
            outlier.frame = k;
            outlier.samples.push_back({at % series_side, at / series_side});
            outlier.on_star = on_star(k, static_cast<double>(at % series_side) + 0.5,
                                      static_cast<double>(at / series_side) + 0.5);
            outliers.push_back(outlier);
        }
        for (int n = 0; n < 15; ++n) {
            const auto x = static_cast<std::int64_t>(2 + generator() % (series_side - 4));
            const auto y = static_cast<std::int64_t>(2 + generator() % (series_side - 4));
            const double value = noise_times(10.0, 1000.0);
            const unsigned shape = generator() % 4;
            Outlier outlier;
            outlier.kind = Outlier::Kind::cosmic;
            outlier.frame = k;
            for (std::int64_t dy = 0; dy < (shape == 3 ? 2 : 1); ++dy) {
                for (std::int64_t dx = 0; dx < (shape >= 2 ? 2 : 1); ++dx) {
                    plane[static_cast<std::size_t>((y + dy) * side + x + dx)] +=
                        static_cast<float>(dx + dy == 0 ? value : 0.5 * value);
                    outlier.samples.push_back(
                        {static_cast<std::size_t>(x + dx), static_cast<std::size_t>(y + dy)});
                }
            }
            outlier.on_star =
                on_star(k, static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
            outliers.push_back(outlier);
        }
    }
    const std::array<std::pair<std::size_t, double>, 3> trails{
        {{5, 3.0 * series_noise}, {17, 10.0 * series_noise}, {25, 100.0 * series_noise}}};
    for (const auto& [k, value] : trails) {
        if (k >= series.frames.size()) {
            continue;
        }
        auto plane = series.frames[k].plane(0);
        const double angle = uniform(0.2, 1.3);
        const double y0 = uniform(20.0, 100.0);
        // Pieces of 10 pixels along x.
        for (std::int64_t piece = 0; piece < side / 10; ++piece) {
            Outlier outlier;
            outlier.kind = Outlier::Kind::trail;
            outlier.frame = k;
            for (std::int64_t x = piece * 10; x < piece * 10 + 10; ++x) {
                const double centre = y0 + std::tan(angle) * 0.5 * static_cast<double>(x);
                for (std::int64_t y = static_cast<std::int64_t>(centre) - 3;
                     y <= static_cast<std::int64_t>(centre) + 3; ++y) {
                    if (y < 0 || y >= side) {
                        continue;
                    }
                    const double d = static_cast<double>(y) + 0.5 - centre;
                    plane[static_cast<std::size_t>(y * side + x)] +=
                        static_cast<float>(value * std::exp(-d * d / (2.0 * 0.64)));
                    if (std::abs(d) < 1.5) {
                        outlier.samples.push_back(
                            {static_cast<std::size_t>(x), static_cast<std::size_t>(y)});
                    }
                }
            }
            if (outlier.samples.empty()) {
                continue;
            }
            const auto& middle = outlier.samples[outlier.samples.size() / 2];
            outlier.on_star = on_star(k, static_cast<double>(middle[0]) + 0.5,
                                      static_cast<double>(middle[1]) + 0.5);
            outliers.push_back(outlier);
        }
    }
    return outliers;
}

/// What is left of each outlier in a drizzle at scale 2: the largest excess of the result over
/// that of the frames without outliers on the output pixels within 1.5 pixels of its samples'
/// centres.
std::vector<double> outlier_excess(const StarSeries& series, const std::vector<Outlier>& outliers,
                                   const Image& result, const Image& clean,
                                   const std::vector<double>& noise) {
    std::vector<double> excess;
    const auto side = static_cast<std::int64_t>(result.width());
    const starbench::CfaPattern rggb = *starbench::parse_cfa_pattern("RGGB");
    for (const Outlier& outlier : outliers) {
        const std::size_t channel = result.channels() == 3
                                        ? rggb.colour_index(starbench::CfaPattern::place(
                                              outlier.samples[0][0], outlier.samples[0][1]))
                                        : 0;
        double most = 0.0;
        for (const auto& sample : outlier.samples) {
            const auto point = *series.transforms[outlier.frame].invert(
                static_cast<double>(sample[0]) + 0.5, static_cast<double>(sample[1]) + 0.5);
            const double x = 2.0 * point[0];
            const double y = 2.0 * point[1];
            for (auto j = static_cast<std::int64_t>(y - 2.0);
                 j <= static_cast<std::int64_t>(y + 2.0); ++j) {
                for (auto i = static_cast<std::int64_t>(x - 2.0);
                     i <= static_cast<std::int64_t>(x + 2.0); ++i) {
                    if (i < 0 || j < 0 || i >= side || j >= side ||
                        std::hypot(static_cast<double>(i) + 0.5 - x,
                                   static_cast<double>(j) + 0.5 - y) > 1.5) {
                        continue;
                    }
                    const auto at = static_cast<std::size_t>(j * side + i);
                    const double difference = static_cast<double>(result.plane(channel)[at]) -
                                              static_cast<double>(clean.plane(channel)[at]);
                    if (std::isfinite(difference)) {
                        most = std::max(most, difference);
                    }
                }
            }
        }
        excess.push_back(most / noise[channel]);
    }
    return excess;
}

/// The noise of a drizzle at scale 2 of a series: the scaled MAD of its pixels farther than four
/// FWHM and 6 pixels from every star, away from the edges.
double series_noise_of(const StarSeries& series, const Image& image, std::size_t channel = 0) {
    const double fwhm = series.sigma * 2.0 * std::sqrt(2.0 * std::log(2.0));
    std::vector<double> sky;
    for (std::size_t y = 24; y < image.height() - 24; ++y) {
        for (std::size_t x = 24; x < image.width() - 24; ++x) {
            const double px = (static_cast<double>(x) + 0.5) / 2.0;
            const double py = (static_cast<double>(y) + 0.5) / 2.0;
            bool far = true;
            for (const SeriesStar& star : series.stars) {
                if (std::hypot(px - star.x, py - star.y) < 4.0 * fwhm + 6.0) {
                    far = false;
                    break;
                }
            }
            if (far) {
                sky.push_back(image.plane(channel)[y * image.width() + x]);
            }
        }
    }
    const double middle = starbench::test::median_of(sky);
    for (double& value : sky) {
        value = std::abs(value - middle);
    }
    return 1.4826 * starbench::test::median_of(sky);
}

/// Writes the frames of a series and their record, with the FWHM of every frame's stars in it
/// as Star Alignment measures them (with_fwhm), and returns the record's path.
std::filesystem::path write_series_record(const std::string& name, const StarSeries& series,
                                          bool with_fwhm = true) {
    const auto folder = starbench::test::fresh_directory(name);
    const auto path =
        starbench::test::write_scene_record(folder, series.frames, series.transforms, 0);
    if (with_fwhm) {
        starbench::RegistrationRecord record = starbench::read_registration_record(path);
        const double fwhm = series.sigma * 2.0 * std::sqrt(2.0 * std::log(2.0));
        for (std::size_t k = 0; k < record.frames.size(); ++k) {
            record.frames[k].median_fwhm = fwhm * series.seeing[k];
        }
        starbench::write_registration_record(record, path);
    }
    return path;
}

/// The options of the series' tests: the drop shrink of 0.9 and otherwise the defaults, but for
/// additive normalisations: the stars' wings, which change with the seeing, take a share of these
/// small frames' sky that would move their scales by up to 9 % at a FWHM of 3 pixels.
DrizzleOptions series_options() {
    DrizzleOptions options;
    options.drop_shrink = 0.9;
    options.integration.output_normalisation = starbench::IntegrationNormalisation::additive;
    options.integration.rejection_normalisation = starbench::IntegrationNormalisation::additive;
    return options;
}

/// What the rejection did to the stars of a series: the stars (per channel) whose peak lost more
/// than 5 % against the drizzle without rejection, the largest loss, and the output pixels inside
/// the field with less than half their weight without rejection.
struct StarHarm {
    std::size_t stars = 0;
    std::size_t harmed = 0;
    double worst = 0.0;
    std::size_t holes = 0;
};

StarHarm star_harm(const StarSeries& series, const starbench::Drizzle& without,
                   const starbench::Drizzle& with) {
    StarHarm harm;
    for (std::size_t c = 0; c < without.image.channels(); ++c) {
        const auto a = series_peaks(series, without.image, c);
        const auto b = series_peaks(series, with.image, c);
        for (std::size_t n = 0; n < a.size(); ++n) {
            const double loss = 1.0 - b[n] / a[n];
            ++harm.stars;
            harm.harmed += loss > 0.05 ? 1U : 0U;
            harm.worst = std::max(harm.worst, loss);
        }
        const auto wa = without.weight_map->plane(c);
        const auto wb = with.weight_map->plane(c);
        const std::size_t side = without.image.width();
        for (std::size_t y = 16; y < side - 16; ++y) {
            for (std::size_t x = 16; x < side - 16; ++x) {
                harm.holes += wb[y * side + x] < 0.5F * wa[y * side + x] ? 1U : 0U;
            }
        }
    }
    return harm;
}

std::string history_text(const Image& image) {
    std::string text;
    for (const auto& k : image.metadata().keywords) {
        if (k.name == "HISTORY") {
            text += k.comment;
        }
    }
    return text;
}

} // namespace

TEST_CASE("the rejection keeps the cores of undersampled stars whose seeing changes", "[drizzle]") {
    // Stars of a FWHM of 1.2 to 3 pixels in 24 frames dithered by fractions of pixels, the FWHM
    // of each frame up to 20 % above or below the mean (the light kept, so the peaks differ by a
    // factor of 2.25 between the sharpest and the softest frame): a star loses no more than 5 %
    // of its peak against the drizzle without rejection, but for at most 0.2 % of the stars, and
    // no output pixel loses half its weight. Mono frames, and RGGB mosaics of the same light.
    const DrizzleOptions options = series_options();
    DrizzleOptions without = options;
    without.integration.rejection = starbench::IntegrationRejection::none;
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        StarHarm all;
        const std::vector<double> widths =
            mosaic ? std::vector<double>{1.5, 2.5} : std::vector<double>{1.2, 1.5, 2.0, 2.5, 3.0};
        for (const double fwhm : widths) {
            for (const unsigned seed : {1U, 2U}) {
                CAPTURE(fwhm, seed);
                const StarSeries series = star_series(fwhm, 24, 0.2, seed, mosaic);
                const auto record = write_series_record("drizzle_seeing", series);
                const starbench::Drizzle plain = starbench::drizzle_frames(record, without);
                const starbench::Drizzle rejected = starbench::drizzle_frames(record, options);
                REQUIRE(rejected.report.first_pass);
                // The median of the frames' FWHM in the record scales the curvature: of the
                // 24 frames the mean of the 12th and 13th.
                std::vector<double> recorded;
                for (const double factor : series.seeing) {
                    recorded.push_back(fwhm * factor);
                }
                REQUIRE(recorded.size() == 24);
                std::sort(recorded.begin(), recorded.end());
                CHECK(rejected.report.rejection_fwhm ==
                      Catch::Approx((recorded[11] + recorded[12]) / 2.0).epsilon(1e-15));
                const StarHarm harm = star_harm(series, plain, rejected);
                std::cout << "drizzle rejection on stars of FWHM " << fwhm << " ("
                          << (mosaic ? "mosaic" : "mono") << ", seed " << seed
                          << "): " << harm.harmed << " of " << harm.stars
                          << " lose more than 5 % of their peak, the worst " << harm.worst
                          << "; output pixels with less than half the weight " << harm.holes
                          << '\n';
                all.stars += harm.stars;
                all.harmed += harm.harmed;
                all.holes += harm.holes;
            }
        }
        CHECK(static_cast<double>(all.harmed) <= 0.002 * static_cast<double>(all.stars));
        CHECK(all.holes == 0);
    }
}

TEST_CASE("the rejection's FWHM of an even number of frames is the mean of the middle two",
          "[drizzle]") {
    // Four frames whose stars the record gives FWHM of 2, 2, 6 and 6 pixels: the median is 4.
    const auto folder = starbench::test::fresh_directory("drizzle_even_median_fwhm");
    std::vector<Image> frames;
    std::vector<FrameTransform> transforms;
    std::mt19937 generator(3);
    std::normal_distribution<double> noise(0.0, 0.001);
    for (int k = 0; k < 4; ++k) {
        Image frame(width, height, 1);
        for (float& sample : frame.plane(0)) {
            sample = static_cast<float>(0.1 + noise(generator));
        }
        frames.push_back(frame);
        transforms.push_back(FrameTransform::identity());
    }
    const auto path = starbench::test::write_scene_record(folder, frames, transforms, 0);
    starbench::RegistrationRecord record = starbench::read_registration_record(path);
    const std::array<double, 4> fwhm{6.0, 2.0, 6.0, 2.0};
    for (std::size_t k = 0; k < record.frames.size(); ++k) {
        record.frames[k].median_fwhm = fwhm[k];
    }
    starbench::write_registration_record(record, path);
    DrizzleOptions options = series_options();
    const starbench::Drizzle result = starbench::drizzle_frames(path, options);
    REQUIRE(result.report.first_pass);
    CHECK(result.report.rejection_fwhm == 4.0);
}

TEST_CASE("the rejection's curvature takes a sample's area where the record has no FWHM",
          "[drizzle]") {
    const StarSeries series = star_series(1.5, 8, 0.2, 5);
    DrizzleOptions options = series_options();
    const starbench::Drizzle with =
        starbench::drizzle_frames(write_series_record("drizzle_fwhm", series), options);
    const starbench::Drizzle without =
        starbench::drizzle_frames(write_series_record("drizzle_no_fwhm", series, false), options);
    REQUIRE(with.report.first_pass);
    REQUIRE(without.report.first_pass);
    CHECK(std::isfinite(with.report.rejection_fwhm));
    CHECK(std::isnan(without.report.rejection_fwhm));
    CHECK_THAT(history_text(with.image), ContainsSubstring("curvature scaled to stars of FWHM"));
    CHECK_THAT(history_text(without.image), !ContainsSubstring("curvature scaled"));
    // The variance of stars of 1.5 pixels is below a pixel's area: the same limits and result.
    CHECK(same_bits(with.image, without.image));
    // Without rejection there is no FWHM to report.
    options.integration.rejection = starbench::IntegrationRejection::none;
    const starbench::Drizzle plain =
        starbench::drizzle_frames(write_series_record("drizzle_fwhm_plain", series), options);
    CHECK(std::isnan(plain.report.rejection_fwhm));
}

TEST_CASE("the rejection removes hot pixels, cosmic-ray hits and trails on and off stars",
          "[drizzle]") {
    // 32 frames of stars of a FWHM of 1.5 pixels whose seeing changes by up to 20 %, with the
    // outliers of add_outliers. An outlier is left where the drizzle with rejection exceeds that
    // of the frames without outliers by more than three times the noise of the result; it is on
    // a star within two FWHM of the star's centre. The bounds are those the rejection by the
    // change across the pixel alone (tolerance 1.2) met with some room: off stars it left 0 of
    // 1580 hot pixels, 0 of 431 cosmic-ray hits and 1 of 39 pieces of trails of the mono frames,
    // 41, 6 and 2 of the mosaic's; on stars 22 of 105 hot pixels and 5 of 24 hits (56 of 112 and
    // 11 of 26), the largest left 31 and 9 times the noise (76 and 17). Those left off stars lie
    // just beyond two FWHM of bright stars, where the hot pixel's own frames still reach.
    const DrizzleOptions options = series_options();
    DrizzleOptions without = options;
    without.integration.rejection = starbench::IntegrationRejection::none;
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        const StarSeries clean = star_series(1.5, 32, 0.2, 1, mosaic);
        StarSeries dirty = clean;
        const std::vector<Outlier> outliers = add_outliers(dirty, 78);
        const auto clean_record = write_series_record("drizzle_outliers_clean", clean);
        const auto dirty_record = write_series_record("drizzle_outliers", dirty);
        const starbench::Drizzle clean_plain = starbench::drizzle_frames(clean_record, without);
        const starbench::Drizzle clean_rejected = starbench::drizzle_frames(clean_record, options);
        const starbench::Drizzle dirty_plain = starbench::drizzle_frames(dirty_record, without);
        const starbench::Drizzle dirty_rejected = starbench::drizzle_frames(dirty_record, options);
        std::vector<double> noise;
        for (std::size_t c = 0; c < clean_plain.image.channels(); ++c) {
            noise.push_back(series_noise_of(clean, clean_plain.image, c));
        }
        const auto before =
            outlier_excess(clean, outliers, dirty_plain.image, clean_plain.image, noise);
        const auto after =
            outlier_excess(clean, outliers, dirty_rejected.image, clean_rejected.image, noise);
        for (const auto kind : {Outlier::Kind::hot, Outlier::Kind::cosmic, Outlier::Kind::trail}) {
            for (const bool star : {false, true}) {
                std::size_t total = 0;
                std::size_t visible = 0;
                std::size_t left = 0;
                double largest_before = 0.0;
                double largest_after = 0.0;
                for (std::size_t n = 0; n < outliers.size(); ++n) {
                    if (outliers[n].kind != kind || outliers[n].on_star != star) {
                        continue;
                    }
                    ++total;
                    visible += before[n] > 3.0 ? 1U : 0U;
                    left += after[n] > 3.0 ? 1U : 0U;
                    largest_before = std::max(largest_before, before[n]);
                    largest_after = std::max(largest_after, after[n]);
                }
                const std::string name = kind == Outlier::Kind::hot      ? "hot pixels"
                                         : kind == Outlier::Kind::cosmic ? "cosmic-ray hits"
                                                                         : "pieces of trails";
                std::cout << "drizzle rejection (" << (mosaic ? "mosaic" : "mono") << "): " << name
                          << (star ? " on stars: " : " off stars: ") << total << ", " << visible
                          << " visible without rejection, " << left << " left with it; the largest "
                          << largest_before << " and " << largest_after << " times the noise\n";
                CAPTURE(name, star, total, visible, left, largest_before, largest_after);
                CHECK(visible > 0);
                const auto share = static_cast<double>(left) / static_cast<double>(visible);
                if (!star) {
                    CHECK(share <= (mosaic ? 0.06 : 0.03));
                    CHECK(largest_after <= 0.2 * largest_before);
                } else if (kind != Outlier::Kind::trail) {
                    // Few pieces of trails cross stars (4 here); none is bounded.
                    CHECK(share <= (mosaic ? 0.6 : 0.3));
                    CHECK(largest_after <= (mosaic ? 0.7 : 0.4) * largest_before);
                }
            }
        }
    }
}

namespace {

/// Has the device take every row of an integration for the life of the object, however fast the
/// machine finds it.
struct WholeOnDevice {
    WholeOnDevice() { starbench::detail::set_device_integration_share(1.0); }
    ~WholeOnDevice() { starbench::detail::set_device_integration_share(0.0); }
    WholeOnDevice(const WholeOnDevice&) = delete;
    WholeOnDevice& operator=(const WholeOnDevice&) = delete;
};

} // namespace

TEST_CASE("a drizzle whose first result is integrated on the GPU gives the CPU's bits",
          "[drizzle][gpu]") {
    for (const bool mosaic : {false, true}) {
        CAPTURE(mosaic);
        const StarSeries series = star_series(1.5, 6, 0.2, 9, mosaic);
        const auto record = write_series_record("drizzle_gpu", series);
        const starbench::Drizzle cpu = starbench::drizzle_frames(record, series_options());
        starbench::test::on_each_float64_way([&](starbench::GpuDevice& device) {
            const WholeOnDevice whole;
            starbench::ExecutionContext context;
            context.gpu.device = &device;
            const starbench::Drizzle gpu =
                starbench::drizzle_frames(record, series_options(), context);
            CHECK(same_bits(gpu.image, cpu.image));
            CHECK(same_bits(*gpu.weight_map, *cpu.weight_map));
            CHECK(gpu.report.rejected_high == cpu.report.rejected_high);
            CHECK(gpu.report.rejected_low == cpu.report.rejected_low);
            // The report says where the first result was combined.
            CHECK(gpu.report.device == device.info().name);
            CHECK(gpu.report.device_rows == gpu.report.reference_height);
            CHECK(gpu.report.device_note.empty());
        });
        CHECK(cpu.report.device.empty());
        CHECK(cpu.report.device_rows == 0);
    }
}

namespace {

/// Frames of a star field in two groups, as on the two sides of a meridian flip: the first
/// first_group frames as the scene shows, the others turned by 180 degrees with a smooth patch
/// added about (patch_x, patch_y): a Gaussian of a standard deviation of 6 pixels whose peak is
/// patch times the sky. Dithered as scene_frames dithers; registered if dithered is false.
SceneSet group_frames(std::size_t count, std::size_t first_group, double patch, bool dithered,
                      unsigned seed) {
    const Scene plain = star_scene(0.6);
    Scene glowing = plain;
    glowing.blobs.push_back({47.0, 52.0, patch * plain.sky, 6.0, {1.0, 1.0, 1.0}});
    SceneSet set;
    std::mt19937 generator(seed);
    const auto uniform = [&](double low, double high) {
        return low + (high - low) * (static_cast<double>(generator()) / 4294967296.0);
    };
    for (std::size_t k = 0; k < count; ++k) {
        const bool second = k >= first_group;
        double degrees = k == 0 ? 0.0 : uniform(-1.5, 1.5);
        if (second) {
            degrees += 180.0;
        }
        const double dx = uniform(-4.0, 4.0);
        const double dy = uniform(-4.0, 4.0);
        FrameTransform transform = FrameTransform::identity();
        if (dithered && k > 0) {
            transform = starbench::test::similarity(width, height, degrees, dx, dy);
        }
        SceneFrame frame;
        frame.transform = transform;
        frame.seed = seed * 1000 + static_cast<unsigned>(k);
        frame.subsamples = 4;
        set.frames.push_back(starbench::test::render_scene(second ? glowing : plain, frame));
        set.transforms.push_back(transform);
    }
    return set;
}

/// The mean of the image's first channel within radius pixels of (x, y).
double mean_about(const Image& image, double x, double y, double radius) {
    double sum = 0.0;
    std::size_t n = 0;
    for (std::size_t j = 0; j < image.height(); ++j) {
        for (std::size_t i = 0; i < image.width(); ++i) {
            if (std::hypot(static_cast<double>(i) + 0.5 - x, static_cast<double>(j) + 0.5 - y) <=
                radius) {
                sum += image.plane(0)[j * image.width() + i];
                ++n;
            }
        }
    }
    return sum / static_cast<double>(n);
}

} // namespace

TEST_CASE("the rejection keeps groups of frames that the integration keeps", "[drizzle]") {
    // 67 frames (or 66) in two groups, as on the two sides of a meridian flip: the second turned
    // by 180 degrees and with a smooth patch of 10 to 60 % of the sky (a glow that differs by
    // the side of the pier; darker for a cloud's edge in a third of the frames). Scale 2, drop
    // shrink 0.9, no weights. Where the integration of the same frames registered keeps both
    // groups, the drizzle keeps them too: the patch's light and weight are those without
    // rejection. Where the integration rejects the smaller group, the drizzle does too.
    DrizzleOptions options;
    options.drop_shrink = 0.9;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    DrizzleOptions without = options;
    without.integration.rejection = starbench::IntegrationRejection::none;
    struct Case {
        std::size_t count;
        std::size_t first;
        double patch;
        bool kept;
    };
    const std::vector<Case> cases{{67, 39, 0.1, true},   {66, 33, 0.3, true},
                                  {66, 33, 0.6, true},   {67, 60, 0.6, false},
                                  {66, 44, -0.3, false}, {66, 44, -0.1, true}};
    for (const Case& c : cases) {
        CAPTURE(c.count, c.first, c.patch);
        const SceneSet dithered = group_frames(c.count, c.first, c.patch, true, 3);
        const auto record =
            starbench::test::write_scene_record(starbench::test::fresh_directory("drizzle_groups"),
                                                dithered.frames, dithered.transforms, 0);
        const starbench::Drizzle plain = starbench::drizzle_frames(record, without);
        const starbench::Drizzle rejected = starbench::drizzle_frames(record, options);
        REQUIRE(rejected.report.first_pass);
        // The patch's light above the sky, and its weight, within 2 pixels of its centre.
        const double sky = 0.1;
        const double light = mean_about(rejected.image, 94.0, 104.0, 4.0) - sky;
        const double light_plain = mean_about(plain.image, 94.0, 104.0, 4.0) - sky;
        const double weight = mean_about(*rejected.weight_map, 94.0, 104.0, 4.0) /
                              mean_about(*plain.weight_map, 94.0, 104.0, 4.0);
        // The integration of the same frames registered.
        const SceneSet registered = group_frames(c.count, c.first, c.patch, false, 3);
        const auto folder = starbench::test::fresh_directory("drizzle_groups_integration");
        std::vector<std::filesystem::path> paths;
        for (std::size_t k = 0; k < c.count; ++k) {
            paths.push_back(folder / ("frame_" + std::to_string(k) + ".fits"));
            starbench::save_image(registered.frames[k], paths.back());
        }
        starbench::IntegrationOptions integration = options.integration;
        integration.rejection_maps = false;
        const starbench::Integration integrated = starbench::integrate_frames(paths, integration);
        integration.rejection = starbench::IntegrationRejection::none;
        const starbench::Integration summed = starbench::integrate_frames(paths, integration);
        const double share = (mean_about(integrated.image, 47.0, 52.0, 2.0) - sky) /
                             (mean_about(summed.image, 47.0, 52.0, 2.0) - sky);
        std::cout << "drizzle of groups of " << c.first << " and " << c.count - c.first
                  << " frames, a patch of " << c.patch << " of the sky: the patch's light "
                  << light / light_plain << " and weight " << weight
                  << " of the drizzle without rejection; the integration keeps " << share
                  << " of its light\n";
        if (c.kept) {
            CHECK(share > 0.95);
            CHECK(std::abs(light / light_plain - 1.0) < 0.02);
            CHECK(weight > 0.98);
        } else {
            CHECK(share < 0.05);
            CHECK(std::abs(light / light_plain) < 0.05);
        }
    }
}

namespace {

namespace detail = starbench::detail;

/// The rejection's blot and judgement of one sample in its plain form, as reject_outliers was
/// written before it decided samples well within their limits early and summed the taps of a
/// point inside the first result without a test for each: every tap tested, the curvature and
/// the spread always taken. The share of the full limits the sample's deviation is (0 where it
/// is not compared), and of the limits of its noise and the change of the first result alone.
struct PlainShare {
    bool compared = false;
    double expected = 0.0;
    double share = 0.0;
    double narrow_share = 0.0;
};

PlainShare plain_share(const detail::PreparedFrame& frame,
                       const detail::FrameToReference& to_reference, const Image& first,
                       const detail::KeptSpread& kept_spread,
                       const starbench::IntegratedFrame& statistics, const DrizzleOptions& options,
                       const detail::CurvatureScale& curvature_scale, std::size_t x, std::size_t y,
                       std::size_t c, double sample) {
    const detail::FrameLayout& layout = frame.layout;
    const starbench::IntegrationOptions& integration = options.integration;
    PlainShare result;
    const std::size_t at = c * layout.width * layout.height + y * layout.width + x;
    const detail::DropPoint point =
        to_reference(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5);
    const double fx = point[0] - 0.5;
    const double fy = point[1] - 0.5;
    if (frame.usable[at] == 0 || !(std::abs(fx) < detail::exact_whole_limit) ||
        !(std::abs(fy) < detail::exact_whole_limit)) {
        return result;
    }
    const double tx = fx - std::floor(fx);
    const double ty = fy - std::floor(fy);
    const auto ix = static_cast<std::int64_t>(std::floor(fx));
    const auto iy = static_cast<std::int64_t>(std::floor(fy));
    std::array<double, 4> kx{};
    std::array<double, 4> ky{};
    for (int d = -1; d < 3; ++d) {
        kx[static_cast<std::size_t>(d + 1)] = detail::keys(static_cast<double>(d) - tx);
        ky[static_cast<std::size_t>(d + 1)] = detail::keys(static_cast<double>(d) - ty);
    }
    const std::size_t k = layout.channel_of(c, x, y);
    const auto model = first.plane(k);
    const auto spread = kept_spread.spread.plane(k);
    const auto kept = kept_spread.kept_plane(k);
    const auto offset = kept_spread.offset.plane(k);
    const auto first_width = static_cast<std::int64_t>(first.width());
    const auto first_height = static_cast<std::int64_t>(first.height());
    double sum = 0.0;
    double weights = 0.0;
    double reach = 0.0;
    double spread_sum = 0.0;
    double offset_sum = 0.0;
    double largest = 0.0;
    std::size_t fewest = detail::most_kept_samples;
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -lowest;
    std::array<double, 16> taps{};
    std::size_t finite = 0;
    for (int dy = -1; dy < 3; ++dy) {
        for (int dx = -1; dx < 3; ++dx) {
            const std::int64_t sx = ix + dx;
            const std::int64_t sy = iy + dy;
            if (sx < 0 || sy < 0 || sx >= first_width || sy >= first_height) {
                continue;
            }
            const auto tap = static_cast<std::size_t>(sy * first_width + sx);
            const auto value = static_cast<double>(model[tap]);
            if (!std::isfinite(value)) {
                continue;
            }
            const double w =
                kx[static_cast<std::size_t>(dx + 1)] * ky[static_cast<std::size_t>(dy + 1)];
            sum += w * value;
            weights += w;
            reach += std::abs(w);
            spread_sum += w * static_cast<double>(spread[tap]);
            offset_sum += w * static_cast<double>(offset[tap]);
            if (w != 0.0) {
                fewest = std::min<std::size_t>(fewest, kept[tap]);
                largest = std::max(largest, std::abs(static_cast<double>(offset[tap])));
            }
            taps[static_cast<std::size_t>((dy + 1) * 4 + dx + 1)] = value;
            ++finite;
            if (layout.mosaic || (dx >= 0 && dx < 2 && dy >= 0 && dy < 2)) {
                lowest = std::min(lowest, value);
                highest = std::max(highest, value);
            }
        }
    }
    if (reach < detail::least_blot_weight || weights < detail::least_blot_weight ||
        !std::isfinite(lowest)) {
        return result;
    }
    result.compared = true;
    result.expected = sum / weights;
    const double own = (sample - statistics.output_reference[k]) / statistics.output_scale[k] +
                       statistics.output_offset[k];
    const double value = (own - statistics.rejection_offset[k]) * statistics.rejection_scale[k] +
                         statistics.rejection_reference[k];
    const double sigma = statistics.noise[k] * statistics.rejection_scale[k];
    const double deviation = value - result.expected;
    const double tolerance =
        (layout.mosaic ? detail::mosaic_slack : 1.0) * options.rejection_tolerance;
    // The samples the first result is made of there: the fewest kept.
    const auto samples = static_cast<double>(std::max<std::size_t>(fewest, 1));
    double curvature = 0.0;
    if (finite == taps.size()) {
        std::array<double, 4> rows{};
        std::array<double, 4> columns{};
        for (std::size_t j = 0; j < 4; ++j) {
            for (std::size_t i = 0; i < 4; ++i) {
                rows[i] += ky[j] * taps[j * 4 + i];
                columns[j] += kx[i] * taps[j * 4 + i];
            }
        }
        const double along_x = (1.0 - tx) * (rows[0] - 2.0 * rows[1] + rows[2]) +
                               tx * (rows[1] - 2.0 * rows[2] + rows[3]);
        const double along_y = (1.0 - ty) * (columns[0] - 2.0 * columns[1] + columns[2]) +
                               ty * (columns[1] - 2.0 * columns[2] + columns[3]);
        const double area =
            std::max(layout.mosaic ? detail::mosaic_sample_area : detail::mono_sample_area,
                     curvature_scale.star_variance);
        const double noise = detail::laplacian_noise *
                             (layout.mosaic ? detail::mosaic_noise_share : 1.0) /
                             std::sqrt(samples);
        const double own_curvature =
            (layout.mosaic ? detail::mosaic_own_curvature[k] : detail::mono_own_curvature) /
            static_cast<double>(std::max<std::size_t>(fewest, 2) - 1);
        curvature = area * std::max(0.0, std::abs(along_x + along_y) - noise * sigma -
                                             own_curvature * std::abs(deviation));
    }
    const double slack = tolerance * (highest - lowest + curvature);
    // The deviation from the mean the spread is about, that of the first result plus the
    // offset.
    const double rounding = detail::float_rounding * largest * reach / weights;
    const double others = detail::spread_without(
        std::max(0.0, spread_sum / weights), deviation - offset_sum / weights, fewest, rounding);
    const bool high_side = deviation > 0.0;
    const double limit_sigma = high_side ? integration.sigma_high : integration.sigma_low;
    const bool clipped = high_side ? integration.clip_high : integration.clip_low;
    const double limit = std::max(limit_sigma * sigma + slack, limit_sigma * others);
    const double narrow = limit_sigma * sigma + tolerance * (highest - lowest);
    result.share = clipped && limit > 0.0 ? deviation / limit : 0.0;
    result.narrow_share = clipped && narrow > 0.0 ? deviation / narrow : 0.0;
    return result;
}

/// reject_outliers in its plain form: plain_share for every sample, then the verdicts as
/// reject_outliers gives them.
void plain_reject_outliers(detail::PreparedFrame& frame, std::vector<float>& excess,
                           const detail::FrameToReference& to_reference, const Image& first,
                           const detail::KeptSpread& kept_spread,
                           const starbench::IntegratedFrame& statistics,
                           const DrizzleOptions& options,
                           const detail::CurvatureScale& curvature_scale,
                           std::vector<std::uint64_t>& low, std::vector<std::uint64_t>& high) {
    const detail::FrameLayout& layout = frame.layout;
    const std::size_t plane = layout.width * layout.height;
    excess.assign(plane * layout.channels, 0.0F);
    for (std::size_t c = 0; c < layout.channels; ++c) {
        for (std::size_t y = 0; y < layout.height; ++y) {
            for (std::size_t x = 0; x < layout.width; ++x) {
                const std::size_t at = c * plane + y * layout.width + x;
                excess[at] = static_cast<float>(
                    plain_share(frame, to_reference, first, kept_spread, statistics, options,
                                curvature_scale, x, y, c, static_cast<double>(frame.values[at]))
                        .share);
            }
        }
    }
    const auto columns = static_cast<std::int64_t>(layout.width);
    const auto rows = static_cast<std::int64_t>(layout.height);
    for (std::size_t c = 0; c < layout.channels; ++c) {
        const float* e = excess.data() + c * plane;
        for (std::int64_t y = 0; y < rows; ++y) {
            for (std::int64_t x = 0; x < columns; ++x) {
                const float own = e[y * columns + x];
                int verdict = own > 1.0F ? 2 : (own < -1.0F ? 1 : 0);
                if (verdict == 0 && options.grow_rejection &&
                    std::abs(own) > static_cast<float>(detail::grow_share)) {
                    for (std::int64_t ny = std::max<std::int64_t>(y - 1, 0);
                         ny <= std::min(y + 1, rows - 1); ++ny) {
                        for (std::int64_t nx = std::max<std::int64_t>(x - 1, 0);
                             nx <= std::min(x + 1, columns - 1); ++nx) {
                            const float other = e[ny * columns + nx];
                            if (verdict == 0 && own > 0.0F && other > 1.0F) {
                                verdict = 2;
                            }
                            if (verdict == 0 && own < 0.0F && other < -1.0F) {
                                verdict = 1;
                            }
                        }
                    }
                }
                if (verdict == 0) {
                    continue;
                }
                frame.usable[c * plane + static_cast<std::size_t>(y * columns + x)] = 0;
                const std::size_t k =
                    layout.channel_of(c, static_cast<std::size_t>(x), static_cast<std::size_t>(y));
                ++(verdict == 2 ? high : low)[k];
            }
        }
    }
}

/// A frame of 48 x 40 samples (or a mosaic) judged against a first result of 44 x 36 pixels:
/// sky with a slope, stars and noise, holes of one and of 3 x 3 pixels, some near its border;
/// the frame turned by 3 degrees and shifted, so that its points fall between the pixels of the
/// first result and some beyond its border (unturned, shifted by whole pixels: every point on a
/// pixel of the first result). The spread and the kept counts vary from pixel to
/// pixel (a few with fewer than three kept); a few samples do not count. The samples are the
/// first result read at their points plus deviations of every kind: within the noise, large,
/// and just below, at and just above half and all of their limits, on either side.
struct BlotCase {
    detail::PreparedFrame frame;
    Image first;
    detail::KeptSpread kept_spread;
    FrameTransform transform;
    starbench::IntegratedFrame statistics;
    detail::CurvatureScale curvature_scale;
};

BlotCase blot_case(bool mosaic, const DrizzleOptions& options, unsigned seed, bool turned = true) {
    BlotCase blot;
    constexpr std::size_t frame_width = 48;
    constexpr std::size_t frame_height = 40;
    constexpr std::size_t first_width = 44;
    constexpr std::size_t first_height = 36;
    const std::size_t channels = mosaic ? 3 : 1;
    std::mt19937 generator(seed);
    std::normal_distribution<double> noise(0.0, 0.002);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    blot.first = Image(first_width, first_height, channels);
    blot.kept_spread.spread = Image(first_width, first_height, channels);
    blot.kept_spread.kept.assign(first_width * first_height * channels, 20);
    // The offsets of the kept samples' means from the first result: as a weighted mean or a
    // median would leave them, and 0 at a fifth of the pixels.
    blot.kept_spread.offset = Image(first_width, first_height, channels);
    {
        std::mt19937 offsets(seed + 1000);
        std::uniform_real_distribution<double> draw(-0.002, 0.002);
        for (std::size_t c = 0; c < channels; ++c) {
            for (float& offset : blot.kept_spread.offset.plane(c)) {
                const double value = draw(offsets);
                offset = std::abs(value) < 0.0004 ? 0.0F : static_cast<float>(value);
            }
        }
    }
    for (std::size_t c = 0; c < channels; ++c) {
        auto model = blot.first.plane(c);
        auto spread = blot.kept_spread.spread.plane(c);
        for (std::size_t y = 0; y < first_height; ++y) {
            for (std::size_t x = 0; x < first_width; ++x) {
                double value = 0.1 + 0.001 * static_cast<double>(x) +
                               0.0005 * static_cast<double>(y) + noise(generator);
                for (const auto& [sx, sy] : {std::pair{12.3, 10.6}, std::pair{30.8, 24.2}}) {
                    const double r2 =
                        (static_cast<double>(x) - sx) * (static_cast<double>(x) - sx) +
                        (static_cast<double>(y) - sy) * (static_cast<double>(y) - sy);
                    value += 0.5 * std::exp(-r2 / (2.0 * 0.8 * 0.8));
                }
                const std::size_t i = y * first_width + x;
                model[i] = static_cast<float>(value);
                spread[i] =
                    static_cast<float>(uniform(generator) < 0.2 ? 0.0 : 0.01 * uniform(generator));
                const double draw = uniform(generator);
                blot.kept_spread.kept[c * first_width * first_height + i] =
                    static_cast<std::uint16_t>(draw < 0.1    ? 2
                                               : draw < 0.15 ? 1
                                               : draw < 0.3  ? 5
                                                             : 20);
            }
        }
        // Holes: single pixels, one at the border, and a block of 3 x 3.
        const float nan = std::numeric_limits<float>::quiet_NaN();
        for (const std::size_t i : {std::size_t{5 * first_width + 7}, std::size_t{20},
                                    std::size_t{17 * first_width + 43}}) {
            model[i] = nan;
        }
        for (std::size_t y = 26; y < 29; ++y) {
            for (std::size_t x = 8; x < 11; ++x) {
                model[y * first_width + x] = nan;
            }
        }
    }
    blot.transform = turned
                         ? starbench::test::similarity(first_width, first_height, 3.0, 1.3, -0.7)
                         : starbench::test::similarity(first_width, first_height, 0.0, 2.0, -1.0);
    blot.statistics.noise.assign(channels, 0.002 / 1.1);
    blot.statistics.output_reference.assign(channels, 0.02);
    blot.statistics.output_scale.assign(channels, 1.1);
    blot.statistics.output_offset.assign(channels, -0.01);
    blot.statistics.rejection_offset.assign(channels, 0.005);
    blot.statistics.rejection_scale.assign(channels, 1.1);
    blot.statistics.rejection_reference.assign(channels, 0.0);
    blot.curvature_scale.star_variance = 0.7;

    detail::PreparedFrame& frame = blot.frame;
    frame.layout.width = frame_width;
    frame.layout.height = frame_height;
    frame.layout.channels = 1;
    frame.layout.mosaic = mosaic;
    frame.values.assign(frame_width * frame_height, 0.0F);
    frame.usable.assign(frame_width * frame_height, 1);
    const detail::FrameToReference to_reference(blot.transform, frame_width, frame_height, {});
    // The shares to aim at: about half and all of the limits, either side.
    const std::array<double, 9> near{0.4999, 0.49999, 0.5,     0.50001, 0.5001,
                                     0.9999, 1.0,     1.00001, 1.0001};
    for (std::size_t y = 0; y < frame_height; ++y) {
        for (std::size_t x = 0; x < frame_width; ++x) {
            const std::size_t at = y * frame_width + x;
            if (uniform(generator) < 0.03) {
                frame.usable[at] = 0;
            }
            // The sample in frame units for a deviation d from the first result there.
            const std::size_t k = frame.layout.channel_of(0, x, y);
            const auto sample_of = [&](double expected, double d) {
                const double own = (expected + d - blot.statistics.rejection_reference[k]) /
                                       blot.statistics.rejection_scale[k] +
                                   blot.statistics.rejection_offset[k];
                return (own - blot.statistics.output_offset[k]) * blot.statistics.output_scale[k] +
                       blot.statistics.output_reference[k];
            };
            const PlainShare at_zero =
                plain_share(frame, to_reference, blot.first, blot.kept_spread, blot.statistics,
                            options, blot.curvature_scale, x, y, 0, 0.0);
            if (!at_zero.compared) {
                frame.values[at] = static_cast<float>(0.1 + noise(generator));
                continue;
            }
            const double expected = at_zero.expected;
            const double draw = uniform(generator);
            const double side = uniform(generator) < 0.5 ? -1.0 : 1.0;
            double d = 0.0;
            if (draw < 0.3) {
                d = noise(generator);
            } else if (draw < 0.4) {
                d = side * (0.05 + 0.5 * uniform(generator));
            } else {
                // A share of the narrow (draw < 0.7) or the full limits: the deviation found by
                // iteration, as the full limits change with it.
                const double aim = side * near[static_cast<std::size_t>(uniform(generator) * 9.0)];
                const bool narrow = draw < 0.7;
                d = side * 0.002;
                for (int i = 0; i < 40; ++i) {
                    const PlainShare now = plain_share(
                        frame, to_reference, blot.first, blot.kept_spread, blot.statistics, options,
                        blot.curvature_scale, x, y, 0, sample_of(expected, d));
                    const double share = narrow ? now.narrow_share : now.share;
                    if (share == 0.0) {
                        break;
                    }
                    d = aim * d / share;
                }
            }
            frame.values[at] = static_cast<float>(sample_of(expected, d));
        }
    }
    return blot;
}

} // namespace

TEST_CASE("the rejection's early decisions and fast blot give the plain form's verdicts",
          "[drizzle]") {
    // reject_outliers against its plain form (plain_reject_outliers), on mono and mosaic frames
    // with finite interiors, missing taps, borders and samples about half and all of their
    // limits, with several settings: the same rejection mask and counts, the same excess bits
    // wherever the plain form's share is beyond half (where both take the full limits), and
    // within half both within half. The drop pass reads only the mask, so the output keeps its
    // bits too.
    // Every path of the samples judged side by side (detail::BlotLanes) gives the bits of the
    // one after the other.
    std::size_t near_half = 0;
    std::size_t near_full = 0;
    std::size_t rejected = 0;
    std::size_t paths = 0;
    for (const bool mosaic : {false, true}) {
        for (int setting = 0; setting < 5; ++setting) {
            CAPTURE(mosaic, setting);
            DrizzleOptions options;
            options.integration.sigma_low = setting == 1 ? 2.0 : 4.0;
            options.integration.sigma_high = setting == 1 ? 2.5 : 3.0;
            options.integration.clip_low = setting != 2;
            options.integration.clip_high = setting != 4;
            options.grow_rejection = setting != 3;
            options.rejection_tolerance = setting == 2 ? 0.0 : 0.8;
            const BlotCase blot =
                blot_case(mosaic, options, 31U + static_cast<unsigned>(setting), setting != 4);
            const std::size_t channels = mosaic ? 3 : 1;
            const detail::FrameToReference to_reference(blot.transform, blot.frame.layout.width,
                                                        blot.frame.layout.height, {});
            std::optional<detail::DrizzlePlane> scalar_excess;
            for (const auto path : {detail::BlotLanes::scalar, detail::BlotLanes::lanes2}) {
                if (!detail::blot_lanes_available(path)) {
                    continue;
                }
                CAPTURE(static_cast<int>(path));
                detail::use_blot_lanes(path);
                detail::PreparedFrame fast = blot.frame;
                detail::DrizzlePlane fast_excess;
                std::vector<std::uint64_t> fast_low(channels, 0);
                std::vector<std::uint64_t> fast_high(channels, 0);
                detail::reject_outliers(fast, fast_excess, to_reference, blot.first,
                                        blot.kept_spread, blot.statistics, options,
                                        blot.curvature_scale, fast_low, fast_high, {});
                detail::use_blot_lanes(path, true);
                ++paths;
                if (!scalar_excess) {
                    scalar_excess = fast_excess;
                }
                REQUIRE(fast_excess.size() == scalar_excess->size());
                CHECK(std::memcmp(fast_excess.data(), scalar_excess->data(),
                                  fast_excess.size() * sizeof(float)) == 0);
                detail::PreparedFrame plain = blot.frame;
                std::vector<float> plain_excess;
                std::vector<std::uint64_t> plain_low(channels, 0);
                std::vector<std::uint64_t> plain_high(channels, 0);
                plain_reject_outliers(plain, plain_excess, to_reference, blot.first,
                                      blot.kept_spread, blot.statistics, options,
                                      blot.curvature_scale, plain_low, plain_high);
                CHECK(fast.usable == plain.usable);
                CHECK(fast_low == plain_low);
                CHECK(fast_high == plain_high);
                REQUIRE(fast_excess.size() == plain_excess.size());
                std::size_t differing = 0;
                for (std::size_t i = 0; i < plain_excess.size(); ++i) {
                    const float p = plain_excess[i];
                    const float f = fast_excess[i];
                    const float half = static_cast<float>(detail::grow_share);
                    if (std::abs(p) > half) {
                        differing +=
                            std::bit_cast<std::uint32_t>(p) == std::bit_cast<std::uint32_t>(f) ? 0U
                                                                                               : 1U;
                    } else {
                        differing += std::abs(f) <= half ? 0U : 1U;
                    }
                    near_half += std::abs(std::abs(p) - 0.5F) < 1e-3F ? 1U : 0U;
                    near_full += std::abs(std::abs(p) - 1.0F) < 1e-3F ? 1U : 0U;
                }
                CHECK(differing == 0);
                for (std::size_t c = 0; c < channels; ++c) {
                    rejected += plain_low[c] + plain_high[c];
                }
            }
        }
    }
    std::cout << "drizzle rejection's plain form: " << near_half << " shares within 0.001 of half, "
              << near_full << " of all of the limits, " << rejected << " samples rejected, "
              << paths << " runs of the paths\n";
    CHECK(near_half > 100);
    CHECK(near_full > 100);
    CHECK(rejected > 100);
}

TEST_CASE("a mosaic's sample takes out the curvature its own colour's filling leaves it",
          "[drizzle]") {
    // A sample of a mosaic on the axis of a paraboloid 0.5 q r^2 in the first result, on a pixel
    // of it, without noise or spread: among the 16 pixels read the first result changes by 4 q,
    // and its Laplacian is 2 q. The sample stands 7 q above it, among 10 samples kept: its own
    // curvature is 7 q / 9 times 2 for red and blue (their nearest neighbours filled with half of
    // it), times 3 for green (a quarter). With the tolerance of 1.6 for mosaics and the 4 pixels
    // of a colour's sample, the limit is 1.6 (4 q + 4 (2 q - 14 q / 9)) = 9.2 q for red and blue,
    // which keeps the sample, and 1.6 x 4 q = 6.4 q for green, which rejects it.
    constexpr std::size_t size = 16;
    constexpr double q = 0.001;
    DrizzleOptions options;
    options.grow_rejection = false;
    REQUIRE(options.rejection_tolerance == 0.8);
    for (std::size_t place = 0; place < 4; ++place) {
        const std::size_t x = 6 + place % 2;
        const std::size_t y = 6 + place / 2;
        CAPTURE(place);
        detail::PreparedFrame frame;
        frame.layout.width = size;
        frame.layout.height = size;
        frame.layout.channels = 1;
        frame.layout.mosaic = true;
        frame.usable.assign(size * size, 1);
        const std::size_t channel = frame.layout.channel_of(0, x, y);
        Image first(size, size, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t row = 0; row < size; ++row) {
                for (std::size_t column = 0; column < size; ++column) {
                    const double dx = static_cast<double>(column) - static_cast<double>(x);
                    const double dy = static_cast<double>(row) - static_cast<double>(y);
                    first.at(column, row, c) =
                        static_cast<float>(0.1 + 0.5 * q * (dx * dx + dy * dy));
                }
            }
        }
        frame.values.assign(first.plane(0).begin(), first.plane(0).end());
        frame.values[y * size + x] = static_cast<float>(0.1 + 7.0 * q);
        detail::KeptSpread kept_spread;
        kept_spread.spread = Image(size, size, 3);
        kept_spread.offset = Image(size, size, 3);
        kept_spread.kept.assign(size * size * 3, 10);
        starbench::IntegratedFrame statistics;
        statistics.noise.assign(3, 1e-6);
        statistics.output_reference.assign(3, 0.0);
        statistics.output_scale.assign(3, 1.0);
        statistics.output_offset.assign(3, 0.0);
        statistics.rejection_offset.assign(3, 0.0);
        statistics.rejection_scale.assign(3, 1.0);
        statistics.rejection_reference.assign(3, 0.0);
        const detail::FrameToReference to_reference(FrameTransform::identity(), size, size, {});
        detail::DrizzlePlane excess;
        std::vector<std::uint64_t> low(3, 0);
        std::vector<std::uint64_t> high(3, 0);
        detail::reject_outliers(frame, excess, to_reference, first, kept_spread, statistics,
                                options, {}, low, high, {});
        const bool green = channel == 1;
        CHECK(low == std::vector<std::uint64_t>(3, 0));
        CHECK(high == std::vector<std::uint64_t>{0, green ? 1U : 0U, 0});
        CHECK((frame.usable[y * size + x] == 0) == green);
        CHECK(excess[y * size + x] == Catch::Approx(green ? 7.0 / 6.4 : 7.0 / 9.244).epsilon(0.01));
    }
}

TEST_CASE("drizzle: a reference that takes the place of one left out weighs above zero in every "
          "channel, or there is none",
          "[drizzle]") {
    const Scene scene = star_scene(0.9);
    // The PSF signal weight of each frame in each channel, proportional to these.
    const auto drizzled = [&](const char* name, const std::vector<std::array<double, 3>>& weights) {
        SceneSet set = scene_frames(scene, weights.size(), 131, std::nullopt, 3);
        for (std::size_t k = 0; k < weights.size(); ++k) {
            Image& frame = set.frames[k];
            for (std::size_t c = 0; c < 3; ++c) {
                const std::string nn = "0" + std::to_string(c);
                starbench::test::set_keyword(frame, "NOISE" + nn, 0.002);
                starbench::test::set_keyword(frame, "PSFFLX" + nn, weights[k][c]);
                starbench::test::set_keyword(frame, "PSFMFL" + nn, 1.0);
                starbench::test::set_keyword(frame, "PSFMST" + nn, 1.0);
                starbench::test::set_keyword(frame, "PSFSGN" + nn, 40.0);
            }
            frame.metadata().keywords.push_back(
                {"PSFSGTYP", std::string(starbench::psf_signal_profile), ""});
        }
        const auto folder = starbench::test::fresh_directory(name);
        const auto record =
            starbench::test::write_scene_record(folder, set.frames, set.transforms, 0);
        DrizzleOptions options = plain_options();
        options.scale = 1.0;
        options.integration.weighting = starbench::IntegrationWeighting::psf_signal;
        options.integration.weight_overshoot = starbench::WeightOvershoot::leave_out;
        options.integration.weight_overshoot_limit = 10.0;
        options.integration.minimum_weight = 0.0;
        return starbench::drizzle_frames(record, options);
    };
    // The first overshoots in red; the second weighs most of those left, but nothing in blue.
    const starbench::Drizzle result = drizzled(
        "drizzle_reference_channels",
        {{1000.0, 1.0, 1.0}, {1.0, 1.0, 0.0}, {0.1, 0.1, 1.0}, {0.1, 0.1, 1.0}, {0.1, 0.1, 1.0}});
    CHECK_FALSE(result.report.frames[0].included);
    CHECK(result.report.reference >= 2);
    for (const auto& frame : result.report.frames) {
        for (const double weight : frame.weight) {
            CHECK(std::isfinite(weight));
        }
    }
    // Every channel is covered, and wherever a channel is covered its samples are finite.
    REQUIRE(result.weight_map.has_value());
    for (std::size_t c = 0; c < 3; ++c) {
        INFO("channel " << c);
        const auto samples = result.image.plane(c);
        const auto weights = result.weight_map->plane(c);
        REQUIRE(samples.size() == weights.size());
        std::size_t covered = 0;
        std::size_t not_finite = 0;
        std::size_t infinite = 0;
        for (std::size_t k = 0; k < samples.size(); ++k) {
            if (weights[k] > 0.0F) {
                ++covered;
                not_finite += std::isfinite(samples[k]) ? 0U : 1U;
            }
            infinite += std::isinf(samples[k]) ? 1U : 0U;
        }
        CHECK(covered > samples.size() / 2);
        CHECK(not_finite == 0);
        CHECK(infinite == 0);
    }
    CHECK_THROWS_WITH(drizzled("drizzle_reference_channels_none", {{1000.0, 1.0, 1.0},
                                                                   {1.0, 1.0, 0.0},
                                                                   {0.1, 0.0, 1.0},
                                                                   {0.1, 0.0, 1.0},
                                                                   {0.1, 0.0, 1.0}}),
                      ContainsSubstring("weighs above zero in every channel"));
}
