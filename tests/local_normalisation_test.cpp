// SPDX-License-Identifier: GPL-3.0-or-later

// Local normalisation (starbench/local_normalisation.h) on synthetic frames with known truth: the
// steps of frames/normalisation_model.h alone on constructed cases; the brightness scale and the
// offsets recovered for skies of several shapes (constant, plane, polynomial, blobs of several
// sizes, steps) under stars and noise; the response to structures smaller than the scale; a
// trail in one frame left out; registration borders; the data files; the reference; the
// independence of threads and memory budget; cancellation.

#include "frame_test_support.h"
#include "star_field_support.h"
#include "test_support.h"

#include "document/history_store.h"
#include "frames/acquisition.h"
#include "frames/integration_pixel.h"
#include "frames/normalisation_model.h"

#include "external/sha256.h"
#include <starbench/calibration.h>
#include <starbench/history.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>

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
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <string>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::LocalNormalisationData;
using starbench::LocalNormalisationOptions;
using starbench::LocalNormalisationReport;
using starbench::NormalisationReference;
using starbench::NormalisationStatus;
using starbench::test::FieldStar;

namespace {

using Paths = std::vector<std::filesystem::path>;
using Sky = std::function<double(double x, double y)>;

// --- Synthetic frames -----------------------------------------------------------------------

/// Gaussian noise of a fixed seed by the Box-Muller transform of std::mt19937, which the C++
/// standard fixes.
class Noise {
  public:
    explicit Noise(unsigned seed) : random_(seed) {}
    double next() {
        if (spare_) {
            spare_ = false;
            return second_;
        }
        const double u1 = (static_cast<double>(random_()) + 1.0) / 4294967296.0;
        const double u2 = static_cast<double>(random_()) / 4294967296.0;
        const double r = std::sqrt(-2.0 * std::log(u1));
        second_ = r * std::sin(2.0 * std::numbers::pi * u2);
        spare_ = true;
        return r * std::cos(2.0 * std::numbers::pi * u2);
    }

  private:
    std::mt19937 random_;
    bool spare_ = false;
    double second_ = 0.0;
};

/// The stars of the tests: count stars with fluxes from 0.4 to 4 (peaks of 0.04 to 0.4 at a
/// FWHM of 3 pixels), most of them above a signal-to-noise ratio of 40 at the noise of the
/// frames.
std::vector<FieldStar> field(std::size_t width, std::size_t height, std::size_t count,
                             unsigned seed = 5) {
    return starbench::test::star_field(width, height, count, seed, 0.0, 0.4, 4.0);
}

struct FrameTruth {
    std::size_t width = 512;
    std::size_t height = 512;
    std::size_t channels = 1;
    /// The stars appear with flux / brightness: the true scale k of the frame is brightness
    /// (times 1 + 0.1 c in channel c), at the middle of the frame where tilt is not 0.
    double brightness = 1.0;
    /// A gradient of transparency: k changes by these shares of itself per pixel along x and y
    /// from the middle of the frame.
    std::array<double, 2> tilt{0.0, 0.0};
    Sky sky = [](double, double) { return 0.1; };
    double noise = 0.002;
    unsigned seed = 1;
    double fwhm = 3.0;
    /// The stars' profile: a Gaussian for 0, a Moffat profile of this beta otherwise; with
    /// integrated, the profile integrated over each pixel (7 x 7 points within 2.5 FWHMs of the
    /// centre, 1 beyond, out to 12 FWHMs for a Moffat profile) and normalised to the star's flux
    /// over the pixels it reaches, rather than sampled at the centre of each pixel.
    double beta = 0.0;
    bool integrated = false;
    /// Pixels with x below this are 0 (an empty border of registration).
    std::size_t empty_left = 0;
    /// Added after the stars: a trail or anything else the reference does not show.
    Sky extra;
};

double channel_brightness(const FrameTruth& truth, std::size_t c) {
    return truth.brightness * (1.0 + 0.1 * static_cast<double>(c));
}

/// The true k of channel c at the point (x, y) in pixel coordinates.
double channel_brightness_at(const FrameTruth& truth, std::size_t c, double x, double y) {
    return channel_brightness(truth, c) *
           (1.0 + truth.tilt[0] * (x - 0.5 * static_cast<double>(truth.width)) +
            truth.tilt[1] * (y - 0.5 * static_cast<double>(truth.height)));
}

/// Adds the stars of channel c with the pixel-integrated profile of FrameTruth::integrated.
void add_integrated_stars(std::vector<double>& values, const std::vector<FieldStar>& stars,
                          const FrameTruth& truth, std::size_t c) {
    const double fwhm = truth.fwhm;
    const auto profile = [&](double r2) {
        if (truth.beta <= 0.0) {
            const double sigma = fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
            return std::exp(-0.5 * r2 / (sigma * sigma));
        }
        const double alpha = fwhm / (2.0 * std::sqrt(std::pow(2.0, 1.0 / truth.beta) - 1.0));
        return std::pow(1.0 + r2 / (alpha * alpha), -truth.beta);
    };
    const double reach = (truth.beta > 0.0 ? 12.0 : 3.0) * fwhm;
    const double core = 2.5 * fwhm;
    const auto width = static_cast<std::ptrdiff_t>(truth.width);
    const auto height = static_cast<std::ptrdiff_t>(truth.height);
    std::vector<std::pair<std::size_t, double>> light;
    for (const FieldStar& star : stars) {
        light.clear();
        double total = 0.0;
        const auto x0 = std::max<std::ptrdiff_t>(0, static_cast<std::ptrdiff_t>(star.x - reach));
        const auto x1 = std::min(width - 1, static_cast<std::ptrdiff_t>(star.x + reach));
        const auto y0 = std::max<std::ptrdiff_t>(0, static_cast<std::ptrdiff_t>(star.y - reach));
        const auto y1 = std::min(height - 1, static_cast<std::ptrdiff_t>(star.y + reach));
        for (std::ptrdiff_t y = y0; y <= y1; ++y) {
            for (std::ptrdiff_t x = x0; x <= x1; ++x) {
                const double dx = static_cast<double>(x) + 0.5 - star.x;
                const double dy = static_cast<double>(y) + 0.5 - star.y;
                if (dx * dx + dy * dy > reach * reach) {
                    continue;
                }
                const int points = dx * dx + dy * dy < core * core ? 7 : 1;
                double sum = 0.0;
                for (int j = 0; j < points; ++j) {
                    for (int i = 0; i < points; ++i) {
                        const double u = static_cast<double>(x) + (i + 0.5) / points - star.x;
                        const double v = static_cast<double>(y) + (j + 0.5) / points - star.y;
                        sum += profile(u * u + v * v);
                    }
                }
                sum /= points * points;
                light.emplace_back(
                    static_cast<std::size_t>(y) * truth.width + static_cast<std::size_t>(x), sum);
                total += sum;
            }
        }
        const double scale = star.flux / channel_brightness_at(truth, c, star.x, star.y) / total;
        for (const auto& [index, value] : light) {
            values[index] += value * scale;
        }
    }
}

Image render(const std::vector<FieldStar>& stars, const FrameTruth& truth) {
    Image image(truth.width, truth.height, truth.channels);
    const double sigma = truth.fwhm / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
    const auto reach = static_cast<std::ptrdiff_t>(std::ceil(5.0 * sigma));
    Noise noise(truth.seed);
    for (std::size_t c = 0; c < truth.channels; ++c) {
        const std::span<float> plane = image.plane(c);
        std::vector<double> values(plane.size());
        for (std::size_t y = 0; y < truth.height; ++y) {
            for (std::size_t x = 0; x < truth.width; ++x) {
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                values[y * truth.width + x] =
                    truth.sky(px, py) + (truth.extra ? truth.extra(px, py) : 0.0);
            }
        }
        if (truth.integrated) {
            add_integrated_stars(values, stars, truth, c);
        }
        const std::vector<FieldStar> none;
        for (const FieldStar& star : truth.integrated ? none : stars) {
            const double k = channel_brightness_at(truth, c, star.x, star.y);
            const double peak = star.flux / k / (2.0 * std::numbers::pi * sigma * sigma);
            const auto cx = static_cast<std::ptrdiff_t>(std::floor(star.x));
            const auto cy = static_cast<std::ptrdiff_t>(std::floor(star.y));
            for (std::ptrdiff_t y = cy - reach; y <= cy + reach; ++y) {
                for (std::ptrdiff_t x = cx - reach; x <= cx + reach; ++x) {
                    if (x < 0 || y < 0 || x >= static_cast<std::ptrdiff_t>(truth.width) ||
                        y >= static_cast<std::ptrdiff_t>(truth.height)) {
                        continue;
                    }
                    const double dx = static_cast<double>(x) + 0.5 - star.x;
                    const double dy = static_cast<double>(y) + 0.5 - star.y;
                    values[static_cast<std::size_t>(y) * truth.width +
                           static_cast<std::size_t>(x)] +=
                        peak * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
                }
            }
        }
        for (std::size_t i = 0; i < values.size(); ++i) {
            const bool empty = i % truth.width < truth.empty_left;
            plane[i] = empty ? 0.0F : static_cast<float>(values[i] + truth.noise * noise.next());
        }
    }
    return image;
}

/// The offsets the data should hold: reference sky - k x frame sky, per channel.
double true_offset(const FrameTruth& reference, const FrameTruth& frame, std::size_t c, double x,
                   double y) {
    return reference.sky(x, y) - channel_brightness_at(frame, c, x, y) * frame.sky(x, y);
}

struct OffsetError {
    double largest = 0.0;
    double rms = 0.0;
    /// The largest further than half the scale from the edges.
    double largest_inside = 0.0;
};

/// The error of the data's offsets against the truth at every 4th pixel each way, over the
/// pixels with x at or after first_x.
OffsetError offset_error(const LocalNormalisationData& data, const FrameTruth& reference,
                         const FrameTruth& frame, std::size_t c, std::size_t first_x = 0) {
    const starbench::detail::CellGrid grid{data.width, data.height, data.columns, data.rows};
    const starbench::detail::BSplineSurface surface(data.offsets[c], grid);
    OffsetError error;
    double squares = 0.0;
    std::size_t count = 0;
    const std::size_t margin = data.scale / 2;
    for (std::size_t y = 0; y < data.height; y += 4) {
        for (std::size_t x = first_x; x < data.width; x += 4) {
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            const double difference =
                std::abs(surface.at(px, py) - true_offset(reference, frame, c, px, py));
            error.largest = std::max(error.largest, difference);
            if (x >= first_x + margin && y >= margin && x + margin < data.width &&
                y + margin < data.height) {
                error.largest_inside = std::max(error.largest_inside, difference);
            }
            squares += difference * difference;
            ++count;
        }
    }
    error.rms = std::sqrt(squares / static_cast<double>(count));
    return error;
}

LocalNormalisationOptions small_options(const std::filesystem::path& reference) {
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::file;
    options.reference_file = reference;
    return options;
}

/// One frame normalised against a reference file, both from truths over the same stars.
struct Normalised {
    LocalNormalisationReport report;
    std::shared_ptr<const LocalNormalisationData> data;
};

Normalised normalise_one(const std::filesystem::path& directory, const FrameTruth& reference,
                         const FrameTruth& frame, LocalNormalisationOptions options,
                         std::size_t stars = 300) {
    std::filesystem::create_directories(directory);
    const std::vector<FieldStar> s = field(reference.width, reference.height, stars);
    const auto reference_path =
        starbench::test::save_frame(render(s, reference), directory / "reference.fits");
    const auto frame_path = starbench::test::save_frame(render(s, frame), directory / "frame.fits");
    options.reference = NormalisationReference::file;
    options.reference_file = reference_path;
    const Paths paths{frame_path};
    Normalised result;
    result.report = starbench::compute_local_normalisation(paths, options);
    result.data = result.report.frames.front().data;
    return result;
}

FrameTruth quiet_reference() {
    FrameTruth reference;
    reference.noise = 0.0005;
    reference.seed = 99;
    return reference;
}

} // namespace

// --- The steps alone --------------------------------------------------------------------------

TEST_CASE("The memory budget of local normalisation follows the machine", "[local_normalisation]") {
    // As calibration's: a quarter of the physical memory, from 2 GiB to 32 GiB.
    const starbench::LocalNormalisationOptions options;
    CHECK(options.memory_budget == starbench::default_local_normalisation_memory_budget());
    CHECK(options.memory_budget ==
          starbench::calibration_memory_budget(starbench::physical_memory()));
    CHECK(options.memory_budget >= starbench::least_frame_memory_budget);
}

TEST_CASE("Normalisation scales snap to the offered steps", "[local_normalisation]") {
    using starbench::detail::snap_normalisation_scale;
    CHECK(snap_normalisation_scale(1024.0) == 1024);
    CHECK(snap_normalisation_scale(1000.0) == 1024);
    CHECK(snap_normalisation_scale(1280.0) == 1024); // between 1024 and 1536: the smaller
    CHECK(snap_normalisation_scale(1281.0) == 1536);
    CHECK(snap_normalisation_scale(40.0) == 32);
    CHECK(snap_normalisation_scale(41.0) == 48);
    CHECK(snap_normalisation_scale(5.0) == 32);
    CHECK(snap_normalisation_scale(1e6) == 8192);
    const std::vector<std::size_t> scales = starbench::local_normalisation_scales();
    REQUIRE(scales.size() == 17);
    CHECK(scales.front() == 32);
    CHECK(scales[1] == 48);
    CHECK(scales.back() == 8192);
    CHECK(starbench::detail::median_layers(1) == 0);
    CHECK(starbench::detail::median_layers(2) == 1);
    CHECK(starbench::detail::median_layers(4) == 2);
    CHECK(starbench::detail::median_layers(8) == 3);
    CHECK(starbench::detail::median_layers(16) == 4);
}

TEST_CASE("Cell grids cover the plane in equal cells", "[local_normalisation]") {
    const auto grid = starbench::detail::CellGrid::with_spacing(100, 50, 32.0);
    CHECK(grid.columns == 4);
    CHECK(grid.rows == 2);
    CHECK(grid.column_of(0) == 0);
    CHECK(grid.column_of(24) == 0);
    CHECK(grid.column_of(25) == 1);
    CHECK(grid.column_of(99) == 3);
    CHECK(grid.first_x(1) == 25);
    CHECK(grid.first_x(4) == 100);
    CHECK(grid.row_of(25) == 1);
    for (std::size_t x = 0; x < 100; ++x) {
        const std::size_t column = grid.column_of(x);
        CHECK(grid.first_x(column) <= x);
        CHECK(x < grid.first_x(column + 1));
    }
}

TEST_CASE("Cell medians leave out unusable and excluded samples", "[local_normalisation]") {
    const starbench::detail::CellGrid grid{8, 4, 2, 1};
    std::vector<float> plane(32, 0.5F);
    // Cell 0: three quarters of its samples 0 (empty border): a hole.
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 0; x < 3; ++x) {
            plane[y * 8 + x] = 0.0F;
        }
    }
    // Cell 1: one sample saturated, one excluded, one NaN; median of the rest.
    plane[0 * 8 + 4] = 0.9F;
    plane[1 * 8 + 5] = std::numeric_limits<float>::quiet_NaN();
    plane[2 * 8 + 6] = 0.1F;
    plane[3 * 8 + 7] = 0.3F;
    std::vector<std::uint8_t> excluded(32, 0);
    excluded[2 * 8 + 6] = 1;
    const starbench::detail::CellValues cells =
        starbench::detail::cell_medians(plane, grid, {}, excluded, 0.5, {});
    CHECK(cells.valid[0] == 0);
    CHECK(cells.valid[1] == 1);
    CHECK(cells.values[1] == 0.5);
}

TEST_CASE("Holes are filled from their neighbours in rounds", "[local_normalisation]") {
    starbench::detail::CellValues cells;
    cells.grid = {4, 3, 4, 3};
    cells.values.assign(12, 0.0);
    cells.valid.assign(12, 0);
    cells.values[0] = 1.0;
    cells.valid[0] = 1;
    cells.values[2] = 3.0;
    cells.valid[2] = 1;
    REQUIRE(starbench::detail::fill_cells(cells));
    // Round 1: (1,0) between both, (0,1) and (1,1) from the first, (2,1), (3,0), (3,1) from the
    // second.
    CHECK(cells.values[1] == 2.0);
    CHECK(cells.values[4] == 1.0);
    CHECK(cells.values[5] == 2.0); // neighbours (0,0) and (2,0)
    CHECK(cells.values[3] == 3.0);
    CHECK(std::all_of(cells.valid.begin(), cells.valid.end(), [](auto v) { return v == 1; }));
    starbench::detail::CellValues empty;
    empty.grid = {2, 2, 2, 2};
    empty.values.assign(4, 0.0);
    empty.valid.assign(4, 0);
    CHECK_FALSE(starbench::detail::fill_cells(empty));
}

TEST_CASE("The outlier test keeps hot pixels and shared structures", "[local_normalisation]") {
    const starbench::detail::PlaneSize size{.width = 64, .height = 64};
    std::vector<float> frame(size.count(), 0.1F);
    std::vector<float> reference(size.count(), 0.1F);
    // A hot pixel, a blob of 7 x 7 pixels in the frame alone, one in both.
    frame[10 * 64 + 10] = 0.8F;
    for (std::size_t y = 30; y < 37; ++y) {
        for (std::size_t x = 20; x < 27; ++x) {
            frame[y * 64 + x] = 0.2F;
            frame[y * 64 + x + 20] = 0.2F;
            reference[y * 64 + x + 20] = 0.2F;
        }
    }
    const starbench::detail::CellGrid cells{64, 64, 2, 2};
    const std::vector<double> background(4, 0.1);
    const starbench::detail::OutlierPlanes planes{.frame = frame,
                                                  .reference = reference,
                                                  .size = size,
                                                  .cells = cells,
                                                  .frame_background = background,
                                                  .reference_background = background,
                                                  .frame_noise = 0.01,
                                                  .reference_noise = 0.01};
    std::size_t outliers = 0;
    const std::vector<std::uint8_t> mask =
        starbench::detail::outlier_mask(planes, {}, {}, outliers, {});
    CHECK(mask[10 * 64 + 10] == 0);
    CHECK(mask[33 * 64 + 23] == 1);
    CHECK(mask[33 * 64 + 43] == 0);
    // The blob's corners: their 5 x 5 medians lie on the sky.
    CHECK(mask[30 * 64 + 20] == 0);
    CHECK(outliers == 49 - 4 * 3);
    // Without the median filter the hot pixel counts too.
    starbench::detail::OutlierTest test;
    test.hot_pixel_radius = 0;
    const std::vector<std::uint8_t> plain =
        starbench::detail::outlier_mask(planes, test, {}, outliers, {});
    CHECK(plain[10 * 64 + 10] == 1);
    CHECK(outliers == 50);
}

TEST_CASE("Node values are medians of the fine cells", "[local_normalisation]") {
    starbench::detail::CellValues fine;
    fine.grid = {8, 4, 4, 2};
    fine.values = {1, 2, 10, 20, 3, 100, 30, 40};
    fine.valid.assign(8, 1);
    const starbench::detail::CellValues nodes = starbench::detail::gather_nodes(fine, {8, 4, 2, 1});
    CHECK(nodes.values[0] == 2.5);
    CHECK(nodes.values[1] == 25.0);
}

TEST_CASE("The robust plane ignores outliers", "[local_normalisation]") {
    std::vector<double> values;
    for (std::size_t v = 0; v < 6; ++v) {
        for (std::size_t u = 0; u < 7; ++u) {
            values.push_back(0.2 + 0.01 * static_cast<double>(u) - 0.003 * static_cast<double>(v) +
                             1e-4 * std::sin(static_cast<double>(u * 7 + v)));
        }
    }
    values[9] += 1.0;
    values[30] -= 0.5;
    const starbench::detail::GridPlane plane = starbench::detail::robust_plane(values, 7, 6);
    CHECK_THAT(plane.a, WithinAbs(0.2, 2e-4));
    CHECK_THAT(plane.b, WithinAbs(0.01, 5e-5));
    CHECK_THAT(plane.c, WithinAbs(-0.003, 5e-5));
    const starbench::detail::GridPlane line =
        starbench::detail::robust_plane(std::vector<double>{1.0, 2.0, 3.0}, 3, 1);
    CHECK_THAT(line.b, WithinAbs(1.0, 1e-12));
    CHECK(line.c == 0.0);
}

TEST_CASE("The multiscale median keeps planes and removes small structures",
          "[local_normalisation]") {
    const std::size_t columns = 12;
    const std::size_t rows = 10;
    std::vector<double> values;
    for (std::size_t v = 0; v < rows; ++v) {
        for (std::size_t u = 0; u < columns; ++u) {
            values.push_back(0.1 + 0.02 * static_cast<double>(u) + 0.01 * static_cast<double>(v));
        }
    }
    const std::vector<double> plane = values;
    // A peak of one node and one of 2 x 2 nodes.
    values[3 * columns + 3] += 0.5;
    values[6 * columns + 8] += 0.3;
    values[6 * columns + 9] += 0.3;
    values[7 * columns + 8] += 0.3;
    values[7 * columns + 9] += 0.3;
    const std::vector<double> background =
        starbench::detail::multiscale_median_background(values, columns, rows, 3);
    for (std::size_t i = 0; i < values.size(); ++i) {
        CHECK_THAT(background[i], WithinAbs(plane[i], 1e-12));
    }
}

TEST_CASE("The B-spline surface interpolates and reproduces planes", "[local_normalisation]") {
    const starbench::detail::CellGrid grid{300, 200, 6, 4};
    std::vector<double> plane;
    std::vector<double> bumpy;
    for (std::size_t v = 0; v < grid.rows; ++v) {
        for (std::size_t u = 0; u < grid.columns; ++u) {
            const double x = (static_cast<double>(u) + 0.5) * grid.spacing_x();
            const double y = (static_cast<double>(v) + 0.5) * grid.spacing_y();
            plane.push_back(0.3 + 0.001 * x - 0.002 * y);
            bumpy.push_back(std::sin(static_cast<double>(u * 3 + v * 5)));
        }
    }
    const starbench::detail::BSplineSurface flat(plane, grid);
    for (const double x : {0.0, 0.5, 13.0, 25.0, 150.0, 299.5, 300.0}) {
        for (const double y : {0.0, 0.5, 25.0, 99.0, 199.5}) {
            CHECK_THAT(flat.at(x, y), WithinAbs(0.3 + 0.001 * x - 0.002 * y, 1e-12));
        }
    }
    const starbench::detail::BSplineSurface surface(bumpy, grid);
    for (std::size_t v = 0; v < grid.rows; ++v) {
        for (std::size_t u = 0; u < grid.columns; ++u) {
            CHECK_THAT(surface.at((static_cast<double>(u) + 0.5) * grid.spacing_x(),
                                  (static_cast<double>(v) + 0.5) * grid.spacing_y()),
                       WithinAbs(bumpy[v * grid.columns + u], 1e-12));
        }
    }
    // Rows of coefficients and column taps give the same as at().
    std::vector<double> row(surface.row_length());
    for (const std::size_t y : {0U, 37U, 199U}) {
        surface.row_coefficients(surface.row_taps(y), row);
        for (const std::size_t x : {0U, 1U, 120U, 299U}) {
            CHECK_THAT(
                starbench::detail::BSplineSurface::evaluate(row, surface.column_taps(x)),
                WithinAbs(surface.at(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5),
                          1e-12));
        }
    }
    // A single node: a constant.
    const starbench::detail::BSplineSurface one(std::vector<double>{0.25},
                                                starbench::detail::CellGrid{40, 30, 1, 1});
    CHECK_THAT(one.at(0.0, 29.0), WithinAbs(0.25, 1e-15));
}

TEST_CASE("Robust Chauvenet rejection removes outlying ratios", "[local_normalisation]") {
    Noise noise(3);
    std::vector<double> values;
    for (int i = 0; i < 200; ++i) {
        values.push_back(1.5 + 0.01 * noise.next());
    }
    values.push_back(3.0);
    values.push_back(0.2);
    values.push_back(1.7);
    const starbench::detail::ChauvenetMean mean =
        starbench::detail::robust_chauvenet_mean(values, 0.3);
    CHECK(mean.keep[200] == 0);
    CHECK(mean.keep[201] == 0);
    CHECK(mean.keep[202] == 0);
    CHECK(mean.kept >= 195);
    CHECK_THAT(mean.mean, WithinAbs(1.5, 0.002));
    const starbench::detail::ChauvenetMean two =
        starbench::detail::robust_chauvenet_mean(std::vector<double>{1.0, 9.0}, 0.3);
    CHECK(two.kept == 2);
    CHECK(two.mean == 5.0);
}

namespace {

/// Ratios of count stars spread evenly over [x0, x1) x [y0, y1) of a frame of 1000 x 800 pixels,
/// following k(x, y) = 1.2 + sx (x - 500) + sy (y - 400) with a scatter of 1 %.
std::vector<starbench::detail::StarRatio>
tilted_ratios(std::size_t count, double sx, double sy, unsigned seed,
              std::array<double, 4> area = {0.0, 1000.0, 0.0, 800.0}) {
    // Uniform numbers straight from std::mt19937, which the C++ standard fixes.
    std::mt19937 random(seed);
    const auto uniform = [&random](double from, double to) {
        return from + (to - from) * (static_cast<double>(random()) / 4294967296.0);
    };
    Noise noise(seed + 1000);
    std::vector<starbench::detail::StarRatio> ratios;
    for (std::size_t i = 0; i < count; ++i) {
        const double x = uniform(area[0], area[1]);
        const double y = uniform(area[2], area[3]);
        const double k = 1.2 + sx * (x - 500.0) + sy * (y - 400.0);
        ratios.push_back({x, y, k * (1.0 + 0.01 * noise.next())});
    }
    return ratios;
}

constexpr std::array<double, 2> scale_limits{0.05, 20.0};

} // namespace

TEST_CASE("The robust plane of the star ratios recovers a gradient of transparency",
          "[local_normalisation]") {
    using starbench::detail::robust_chauvenet_plane;
    using starbench::detail::scale_plane_applies;
    // 4.5 % across the frame, corner to corner: 4e-5 x 1000 + 1.75e-5 x 800 = 0.054 of 1.2.
    std::vector<starbench::detail::StarRatio> ratios = tilted_ratios(2000, 4e-5, 1.75e-5, 7);
    ratios.push_back({100.0, 100.0, 3.0});
    ratios.push_back({900.0, 700.0, 0.3});
    const starbench::detail::ScalePlane plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
    REQUIRE(plane.fitted);
    // The two outliers go; the scatter of 1 % leaves the slopes within 3.5 standard errors.
    CHECK(plane.kept >= 1990);
    CHECK(plane.kept <= 2000);
    CHECK_THAT(plane.centre, WithinRel(1.2, 0.001));
    CHECK_THAT(plane.slope_x, WithinAbs(4e-5, 3.5e-6));
    CHECK_THAT(plane.slope_y, WithinAbs(1.75e-5, 3.5e-6));
    CHECK(plane.spread_x > 0.25);
    CHECK(plane.spread_y > 0.25);
    CHECK(plane.significance > 1000.0);
    CHECK(scale_plane_applies(plane, 10, 1000, 800, scale_limits));

    // The limit: twice the F critical value, -2 ln p (13.8) for many stars.
    CHECK_THAT(starbench::detail::plane_significance_limit(13), WithinRel(29.81, 0.001));
    CHECK_THAT(starbench::detail::plane_significance_limit(100000),
               WithinRel(-2.0 * std::log(starbench::detail::plane_false_alarm), 0.001));
    CHECK(std::isinf(starbench::detail::plane_significance_limit(3)));
}

TEST_CASE("The plane of the star ratios applies only where the stars carry it",
          "[local_normalisation]") {
    using starbench::detail::robust_chauvenet_plane;
    using starbench::detail::scale_plane_applies;
    SECTION("no gradient: the mean stays, for every seed") {
        std::size_t applied = 0;
        for (unsigned seed = 1; seed <= 40; ++seed) {
            for (const std::size_t count : {std::size_t{12}, std::size_t{40}, std::size_t{300}}) {
                const auto plane =
                    robust_chauvenet_plane(tilted_ratios(count, 0.0, 0.0, seed), 1000, 800, 0.3);
                applied += scale_plane_applies(plane, 10, 1000, 800, scale_limits) ? 1U : 0U;
            }
        }
        CHECK(applied == 0);
    }
    SECTION("a frame that is the reference: ratios of 1 but for rounding") {
        std::vector<starbench::detail::StarRatio> ratios = tilted_ratios(300, 0.0, 0.0, 6);
        for (std::size_t i = 0; i < ratios.size(); ++i) {
            ratios[i].value = i % 3 == 0 ? std::nextafter(1.0, 2.0) : 1.0;
        }
        const auto plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 800, scale_limits));
    }
    SECTION("too few stars") {
        const auto ratios = tilted_ratios(9, 4e-5, 1.75e-5, 3);
        const auto plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
        CHECK_FALSE(scale_plane_applies(plane, 3, 1000, 800, scale_limits));
        CHECK(robust_chauvenet_plane(std::span(ratios).first(3), 1000, 800, 0.3).fitted == false);
    }
    SECTION("stars in one corner") {
        const auto plane = robust_chauvenet_plane(
            tilted_ratios(300, 4e-5, 1.75e-5, 4, {0.0, 250.0, 0.0, 200.0}), 1000, 800, 0.3);
        CHECK(plane.significance > starbench::detail::plane_significance_limit(plane.kept));
        CHECK(plane.spread_x < starbench::detail::least_plane_spread);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 800, scale_limits));
    }
    SECTION("stars in four groups at the corners of a third of the frame") {
        // Each way a standard deviation of about 0.16 of the frame, above least_plane_spread,
        // but k at the far corner is extrapolated: docs/developer/recorded-figures.md has
        // the errors ("Normalisation, weights and integration").
        std::vector<starbench::detail::StarRatio> ratios;
        Noise noise(31);
        for (std::size_t i = 0; i < 400; ++i) {
            const double x = (i % 2 == 0 ? 0.01 : 0.33) * 1000.0 + 5.0 * noise.next();
            const double y = (i % 4 < 2 ? 0.01 : 0.33) * 800.0 + 5.0 * noise.next();
            const double k = 1.2 + 8e-5 * (x - 500.0) + 6e-5 * (y - 400.0);
            ratios.push_back({x, y, k * (1.0 + 0.01 * noise.next())});
        }
        const auto plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
        REQUIRE(plane.fitted);
        CHECK(plane.spread_x > starbench::detail::least_plane_spread);
        CHECK(plane.spread_y > starbench::detail::least_plane_spread);
        CHECK(plane.significance > starbench::detail::plane_significance_limit(plane.kept));
        CHECK(plane.corner_leverage > 50.0);
        CHECK(plane.corner_leverage > starbench::detail::most_corner_leverage);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 800, scale_limits));
        // Stars spread evenly over the frame fix the corners far better.
        const auto even =
            robust_chauvenet_plane(tilted_ratios(400, 8e-5, 6e-5, 31), 1000, 800, 0.3);
        CHECK(even.corner_leverage < 7.0);
        CHECK(scale_plane_applies(even, 10, 1000, 800, scale_limits));
    }
    SECTION("stars along one line") {
        std::vector<starbench::detail::StarRatio> ratios;
        for (std::size_t i = 0; i < 50; ++i) {
            ratios.push_back(
                {20.0 * static_cast<double>(i), 400.0, 1.0 + 1e-4 * static_cast<double>(i)});
        }
        const auto plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
        CHECK_FALSE(plane.fitted);
    }
    SECTION("stars along a diagonal: no plane, and no infinite significance") {
        // y = 0.8 x + 20 over most of both sides: each way the positions spread widely, but
        // across the line they fix nothing.
        std::vector<starbench::detail::StarRatio> ratios;
        for (std::size_t i = 0; i < 60; ++i) {
            const double x = 15.0 + 16.0 * static_cast<double>(i);
            ratios.push_back({x, 0.8 * x + 20.0, 1.0 + 2e-4 * x});
        }
        const auto plane = robust_chauvenet_plane(ratios, 1000, 1000, 0.3);
        CHECK_FALSE(plane.fitted);
        CHECK(plane.significance == 0.0);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 1000, scale_limits));
    }
    SECTION("stars near a diagonal: a plane that does not fix the corners") {
        // The same line with a scatter of 3 pixels across it and of 1 % in the ratios: a plane
        // is fitted, its slope across the line is noise, and k at the corners off the line is
        // as uncertain as the leverage says.
        std::vector<starbench::detail::StarRatio> ratios;
        Noise noise(17);
        for (std::size_t i = 0; i < 300; ++i) {
            const double x = 15.0 + 3.2 * static_cast<double>(i);
            const double y = 0.8 * x + 20.0 + 3.0 * noise.next();
            ratios.push_back({x, y, (1.0 + 2e-4 * x) * (1.0 + 0.01 * noise.next())});
        }
        const auto plane = robust_chauvenet_plane(ratios, 1000, 1000, 0.3);
        REQUIRE(plane.fitted);
        CHECK(plane.spread_x > starbench::detail::least_plane_spread);
        CHECK(plane.spread_y > starbench::detail::least_plane_spread);
        CHECK(std::isfinite(plane.significance));
        CHECK(plane.corner_leverage > 1000.0);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 1000, scale_limits));
    }
    SECTION("a slope that takes k below its limits at a corner") {
        const auto plane =
            robust_chauvenet_plane(tilted_ratios(300, 2.5e-3, 0.0, 5), 1000, 800, 0.3);
        REQUIRE(plane.fitted);
        CHECK(plane.centre + plane.slope_x * -500.0 + plane.slope_y * -400.0 < 0.05);
        CHECK_FALSE(scale_plane_applies(plane, 10, 1000, 800, scale_limits));
    }
}

TEST_CASE("The plane of the star ratios leaves out what is not finite", "[local_normalisation]") {
    using starbench::detail::robust_chauvenet_plane;
    const std::vector<starbench::detail::StarRatio> clean = tilted_ratios(40, 4e-5, 2e-5, 12);
    const auto expected = robust_chauvenet_plane(clean, 1000, 800, 0.3);
    REQUIRE(expected.fitted);
    std::vector<starbench::detail::StarRatio> ratios = clean;
    constexpr double infinity = std::numeric_limits<double>::infinity();
    ratios.insert(ratios.begin() + 3, {400.0, 300.0, std::numeric_limits<double>::quiet_NaN()});
    ratios.insert(ratios.begin() + 9, {500.0, 200.0, infinity});
    ratios.push_back({infinity, 300.0, 1.2});
    ratios.push_back({300.0, std::numeric_limits<double>::quiet_NaN(), 1.2});
    const auto plane = robust_chauvenet_plane(ratios, 1000, 800, 0.3);
    REQUIRE(plane.fitted);
    // The plane of the finite ratios, bit for bit.
    CHECK(plane.centre == expected.centre);
    CHECK(plane.slope_x == expected.slope_x);
    CHECK(plane.slope_y == expected.slope_y);
    CHECK(plane.significance == expected.significance);
    CHECK(plane.kept == expected.kept);
    CHECK(std::isfinite(plane.significance));
}

TEST_CASE("The brightness scale takes the plane where the mean's rejection would fail",
          "[local_normalisation]") {
    using starbench::detail::measure_brightness_scale;
    // 16 stars about the middle of a frame of 1000 x 1000 pixels: 12 at 0.03125 of the width
    // left and right of it, 4 at 0.375, spread from top to bottom; their ratios follow
    // 1 + 0.25 u with a scatter of 0.2 %, u the position across the frame from its middle in
    // widths. The mean's rejection takes the 4 outer stars for outliers and keeps 12 of the 16
    // needed.
    std::vector<starbench::detail::StarRatio> ratios;
    Noise noise(8);
    for (std::size_t i = 0; i < 16; ++i) {
        const double u = i < 12 ? (i % 2 == 0 ? -0.03125 : 0.03125) : (i % 2 == 0 ? -0.375 : 0.375);
        const double y = 40.0 + 61.0 * static_cast<double>(i);
        ratios.push_back({500.0 + 1000.0 * u, y, (1.0 + 0.25 * u) * (1.0 + 0.002 * noise.next())});
    }
    std::vector<double> values;
    for (const auto& ratio : ratios) {
        values.push_back(ratio.value);
    }
    REQUIRE(starbench::detail::robust_chauvenet_mean(values, 0.3).kept < 16);
    const starbench::detail::MeasuredScale scale =
        measure_brightness_scale(ratios, 16, 0.3, 1000, 1000);
    CHECK(scale.problem.empty());
    CHECK(scale.stars == 16);
    CHECK_THAT(scale.value, WithinRel(1.0, 0.002));
    CHECK_THAT(scale.slope_x, WithinRel(0.25 / 1000.0, 0.03));
    CHECK_THAT(scale.slope_y, WithinAbs(0.0, 1e-5));

    // Without a change across the frame the mean, bit for bit, and its failure where it fails.
    const std::vector<starbench::detail::StarRatio> flat = tilted_ratios(60, 0.0, 0.0, 21);
    values.clear();
    for (const auto& ratio : flat) {
        values.push_back(ratio.value);
    }
    const starbench::detail::ChauvenetMean mean =
        starbench::detail::robust_chauvenet_mean(values, 0.3);
    const starbench::detail::MeasuredScale constant =
        measure_brightness_scale(flat, 10, 0.3, 1000, 800);
    CHECK(constant.value == mean.mean);
    CHECK(constant.stars == mean.kept);
    CHECK(constant.slope_x == 0.0);
    CHECK(constant.slope_y == 0.0);
    // One outlier more, and as many ratios needed as there are: the mean's rejection leaves
    // too few.
    std::vector<starbench::detail::StarRatio> outlying = flat;
    outlying.push_back({500.0, 400.0, 3.0});
    const starbench::detail::MeasuredScale too_few =
        measure_brightness_scale(outlying, 61, 0.3, 1000, 800);
    CHECK(std::isnan(too_few.value));
    CHECK_THAT(too_few.problem, ContainsSubstring("remain after the rejection"));
}

// --- Recovering the truth -----------------------------------------------------------------------

TEST_CASE("Local normalisation recovers scales and offsets of smooth skies",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_skies");
    const FrameTruth reference = quiet_reference();
    struct Case {
        const char* name;
        Sky sky;
        double brightness;
    };
    const std::vector<Case> cases{
        {"constant", [](double, double) { return 0.05; }, 1.0},
        {"plane", [](double x, double y) { return 0.03 + 1e-4 * x + 5e-5 * y; }, 1.3},
        {"polynomial",
         [](double x, double y) {
             const double u = x / 512.0 - 0.5;
             const double v = y / 512.0 - 0.5;
             return 0.08 + 0.02 * u - 0.03 * v + 0.04 * u * u - 0.02 * u * v + 0.03 * v * v;
         },
         0.8},
        {"large blob",
         [](double x, double y) {
             const double dx = x - 300.0;
             const double dy = y - 200.0;
             return 0.05 + 0.03 * std::exp(-(dx * dx + dy * dy) / (2.0 * 250.0 * 250.0));
         },
         1.1},
    };
    for (const Case& c : cases) {
        INFO(c.name);
        FrameTruth frame;
        frame.sky = c.sky;
        frame.brightness = c.brightness;
        const Normalised result =
            normalise_one(directory / c.name, reference, frame, small_options({}));
        REQUIRE(result.report.frames.front().status == NormalisationStatus::normalised);
        REQUIRE(result.data);
        // The scale within 0.3 %, the offsets within 0.375 and 1 noise width of one pixel of
        // the frame (rms and largest; the noise is 0.002).
        CHECK_THAT(result.data->brightness[0], WithinRel(c.brightness, 0.003));
        CHECK(result.data->stars[0] >= 100);
        // Gradients of the sky alone leave k the same everywhere, as before the plane.
        CHECK(result.data->slope_x(0) == 0.0);
        CHECK(result.data->slope_y(0) == 0.0);
        CHECK(result.report.frames.front().brightness_change == std::vector<double>{0.0});
        const OffsetError error = offset_error(*result.data, reference, frame, 0);
        CHECK(error.rms < 7.5e-4);
        CHECK(error.largest < 2e-3);
    }
}

TEST_CASE("Local normalisation measures each channel of a colour frame", "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_colour");
    FrameTruth reference = quiet_reference();
    reference.channels = 3;
    FrameTruth frame;
    frame.channels = 3;
    frame.brightness = 0.9;
    frame.sky = [](double x, double y) { return 0.04 + 6e-5 * x - 2e-5 * y; };
    const Normalised result = normalise_one(directory, reference, frame, small_options({}));
    REQUIRE(result.data);
    for (std::size_t c = 0; c < 3; ++c) {
        INFO("channel " << c);
        // The reference's channels are 1, 1.1 and 1.2 times as bright too.
        const double k = channel_brightness(frame, c) / channel_brightness(reference, c);
        CHECK_THAT(result.data->brightness[c], WithinRel(k, 0.003));
        // The truth with the reference's channel scale.
        FrameTruth scaled = frame;
        scaled.brightness = k / (1.0 + 0.1 * static_cast<double>(c));
        CHECK(offset_error(*result.data, reference, scaled, c).largest < 2e-3);
    }
}

TEST_CASE("The brightness scale stays right when the frame's seeing differs from the reference's",
          "[local_normalisation]") {
    // The same stars, a frame 1.25 times fainter, and the frame's FWHM from 0.6 to 1.6 times the
    // reference's (3 pixels), for stars with a Gaussian profile and a Moffat profile of beta 4,
    // both integrated over the pixels. An aperture of a fixed number of each image's FWHMs holds
    // another share of the light in each (up to 1.9 % more in the reference than in the sharpest
    // frame for Gaussian stars): the scale is corrected for it (see
    // docs/methods/normalisation-model.md).
    const auto directory = starbench::test::fresh_directory("local_normalisation_seeing");
    // A star per 2000 pixels: a sparse field, most of whose stars stand single within the wide
    // annulus of the correction.
    const std::size_t stars = 300;
    for (const double beta : {0.0, 4.0}) {
        for (const double ratio : {0.6, 0.8, 1.25, 1.6}) {
            INFO("beta " << beta << ", FWHM ratio " << ratio);
            FrameTruth reference = quiet_reference();
            reference.width = 768;
            reference.height = 768;
            reference.beta = beta;
            reference.integrated = true;
            FrameTruth frame = reference;
            frame.noise = 0.00025;
            frame.seed = 7;
            frame.brightness = 1.25;
            frame.fwhm = reference.fwhm * ratio;
            const Normalised result =
                normalise_one(directory / ("beta" + std::to_string(static_cast<int>(beta)) + "_" +
                                           std::to_string(static_cast<int>(100 * ratio))),
                              reference, frame, small_options({}), stars);
            REQUIRE(result.report.frames.front().status == NormalisationStatus::normalised);
            REQUIRE(result.data);
            CHECK(result.report.frames.front().warnings.empty());
            CHECK_THAT(result.data->brightness[0], WithinRel(1.25, 0.003));
        }
    }
}

TEST_CASE("Local normalisation follows a gradient of transparency with a plane",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_transparency");
    const FrameTruth reference = quiet_reference();
    FrameTruth frame;
    frame.brightness = 1.1;
    // k changes by 9.2 % of itself across the frame, corner to corner.
    frame.tilt = {1.2e-4, -0.6e-4};
    SECTION("with a flat sky") {}
    SECTION("with a gradient of the sky as well") {
        frame.sky = [](double x, double y) { return 0.03 + 1e-4 * x + 5e-5 * y; };
    }
    const Normalised result = normalise_one(directory, reference, frame, small_options({}), 600);
    REQUIRE(result.report.frames.front().status == NormalisationStatus::normalised);
    REQUIRE(result.data);
    const LocalNormalisationData& data = *result.data;
    CHECK_THAT(data.brightness[0], WithinRel(1.1, 0.003));
    CHECK_THAT(data.slope_x(0), WithinAbs(1.1 * 1.2e-4, 1.5e-5));
    CHECK_THAT(data.slope_y(0), WithinAbs(1.1 * -0.6e-4, 1.5e-5));
    CHECK_THAT(result.report.frames.front().brightness_change[0], WithinAbs(0.092, 0.012));
    // At the corners k is within 0.6 % of the truth; the one k at the middle, the model
    // without the plane, is more than 4 % off at two of them.
    double constant_error = 0.0;
    for (const std::size_t y : {std::size_t{0}, std::size_t{511}}) {
        for (const std::size_t x : {std::size_t{0}, std::size_t{511}}) {
            const double truth = channel_brightness_at(frame, 0, static_cast<double>(x) + 0.5,
                                                       static_cast<double>(y) + 0.5);
            INFO("corner " << x << ", " << y);
            CHECK_THAT(data.brightness_at(0, x, y), WithinRel(truth, 0.006));
            constant_error = std::max(constant_error, std::abs(data.brightness[0] / truth - 1.0));
        }
    }
    CHECK(constant_error > 0.04);
    // The offsets follow with k at every node.
    const OffsetError error = offset_error(data, reference, frame, 0);
    CHECK(error.rms < 7.5e-4);
    CHECK(error.largest < 2.5e-3);
    // The frame normalised: k (v - C) + B with k at every pixel.
    const Image normalised = starbench::apply_local_normalisation(
        starbench::load_image(directory / "frame.fits"), data, false);
    const float sample = starbench::load_image(directory / "frame.fits").plane(0)[300 * 512 + 40];
    CHECK(normalised.plane(0)[300 * 512 + 40] ==
          static_cast<float>(data.normalise(0, 40, 300, static_cast<double>(sample))));
    CHECK(data.normalise(0, 40, 300, 0.2) ==
          data.brightness_at(0, 40, 300) * 0.2 + data.offset_at(0, 40, 300));
}

TEST_CASE("Local normalisation does not follow structures smaller than the scale",
          "[local_normalisation]") {
    // A Gaussian blob of the frame alone, of a tenth of the sky's level, with the outlier
    // rejection off: the share of the blob between its centre and a corner of the frame that
    // the offsets follow (they take it off, so the offset at the centre falls by that share).
    const auto directory = starbench::test::fresh_directory("local_normalisation_response");
    const FrameTruth reference = quiet_reference();
    struct Case {
        double sigma_in_scales;
        double least;
        double most;
    };
    // Measured: 0.02, 0.11, 0.52, 0.86, 0.97 for sigma = 1/8, 1/4, 1/2, 1, 2 scales (a FWHM
    // of 0.29 to 4.7 scales).
    const std::vector<Case> cases{{0.125, -0.05, 0.08},
                                  {0.25, 0.03, 0.2},
                                  {0.5, 0.4, 0.65},
                                  {1.0, 0.75, 0.95},
                                  {2.0, 0.9, 1.03}};
    const double scale = 128.0;
    const double amplitude = 0.01;
    for (const Case& c : cases) {
        FrameTruth frame;
        const double sigma = c.sigma_in_scales * scale;
        frame.sky = [sigma, amplitude](double x, double y) {
            const double dx = x - 256.0;
            const double dy = y - 256.0;
            return 0.1 + amplitude * std::exp(-(dx * dx + dy * dy) / (2.0 * sigma * sigma));
        };
        LocalNormalisationOptions options = small_options({});
        options.outlier_rejection = false;
        const Normalised result = normalise_one(directory / std::to_string(static_cast<int>(sigma)),
                                                reference, frame, options);
        REQUIRE(result.data);
        const double centre = result.data->offset_at(0, 256, 256);
        const double far = result.data->offset_at(0, 0, 511);
        const double truth = frame.sky(256.5, 256.5) - frame.sky(0.5, 511.5);
        const double response = (far - centre) / (truth * result.data->brightness[0]);
        UNSCOPED_INFO("sigma " << c.sigma_in_scales << " scales: response " << response);
        CHECK(response >= c.least);
        CHECK(response <= c.most);
    }
}

TEST_CASE("Local normalisation follows a step away from it", "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_step");
    const FrameTruth reference = quiet_reference();
    FrameTruth frame;
    frame.sky = [](double x, double) { return x < 256.0 ? 0.05 : 0.07; };
    const Normalised result = normalise_one(directory, reference, frame, small_options({}));
    REQUIRE(result.data);
    // A scale from the step on either side, the offsets are those of the two levels.
    for (const std::size_t y : {10U, 256U, 500U}) {
        for (const std::size_t x : {0U, 60U, 120U, 392U, 450U, 511U}) {
            const double px = static_cast<double>(x) + 0.5;
            const double py = static_cast<double>(y) + 0.5;
            CHECK_THAT(result.data->offset_at(0, x, y),
                       WithinAbs(true_offset(reference, frame, 0, px, py), 1.5e-3));
        }
    }
    // At the step, halfway.
    CHECK_THAT(result.data->offset_at(0, 256, 256), WithinAbs(0.1 - 0.06, 3e-3));
}

TEST_CASE("Local normalisation leaves out what the frame alone shows", "[local_normalisation]") {
    // A band of cloud 40 pixels wide across the frame, which the reference does not show.
    const auto directory = starbench::test::fresh_directory("local_normalisation_outliers");
    const FrameTruth reference = quiet_reference();
    FrameTruth frame;
    frame.sky = [](double x, double y) { return 0.05 + 4e-5 * x + 2e-5 * y; };
    frame.extra = [](double x, double y) {
        const double distance = std::abs(x - 0.8 * y - 100.0) / std::sqrt(1.64);
        return distance < 20.0 ? 0.03 : 0.0;
    };
    LocalNormalisationOptions options = small_options({});
    const Normalised rejected = normalise_one(directory / "on", reference, frame, options);
    options.outlier_rejection = false;
    const Normalised kept = normalise_one(directory / "off", reference, frame, options);
    REQUIRE(rejected.data);
    REQUIRE(kept.data);
    const OffsetError with = offset_error(*rejected.data, reference, frame, 0);
    const OffsetError without = offset_error(*kept.data, reference, frame, 0);
    UNSCOPED_INFO("with rejection " << with.largest << ", without " << without.largest);
    CHECK(with.largest < 2e-3);
    CHECK(without.largest > 5e-3);
    CHECK(rejected.report.frames.front().outliers[0] > 0.05);
    CHECK(kept.report.frames.front().outliers[0] == 0.0);
}

TEST_CASE("Local normalisation leaves out empty borders", "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_border");
    const FrameTruth reference = quiet_reference();
    FrameTruth frame;
    frame.sky = [](double x, double y) { return 0.03 + 5e-5 * x + 3e-5 * y; };
    frame.empty_left = 70;
    LocalNormalisationOptions options = small_options({});
    options.write_normalised_frames = true;
    const Normalised result = normalise_one(directory, reference, frame, options);
    REQUIRE(result.data);
    CHECK(offset_error(*result.data, reference, frame, 0, 70).largest < 2e-3);
    // The normalised frame keeps the border empty and matches the reference's sky elsewhere.
    const std::filesystem::path written = result.report.frames.front().normalised_file;
    CHECK(written.filename() == "frame_n.fits");
    REQUIRE(std::filesystem::exists(written));
    const Image normalised = starbench::load_image(written);
    CHECK(normalised.plane(0)[100 * 512 + 10] == 0.0F);
    std::vector<double> differences;
    for (std::size_t y = 0; y < 512; y += 8) {
        for (std::size_t x = 80; x < 512; x += 8) {
            differences.push_back(static_cast<double>(normalised.plane(0)[y * 512 + x]) - 0.1);
        }
    }
    CHECK_THAT(starbench::test::median_of(differences), WithinAbs(0.0, 5e-4));
}

TEST_CASE("The aperture correction counts the stars that enter it", "[local_normalisation]") {
    // 100 stars bright enough for the wide aperture, 85 of them with a fainter neighbour within
    // its annulus, and 156 single stars that are usable but too faint for it. Of the stars that
    // could enter the correction 15 are single: 15 %, a crowded field for the correction, which
    // is not applied, though most of the usable stars stand single. The warning gives the count
    // and the share of the same stars.
    const auto directory = starbench::test::fresh_directory("local_normalisation_single_share");
    // On a grid 43 pixels apart, each star at another place within its pixel and of another
    // brightness, and one much brighter, so that the others lie well below the level taken for
    // saturation.
    std::vector<FieldStar> stars{{20.4, 740.7, 40.0}};
    for (std::size_t cell = 0; cell < 256; ++cell) {
        const double shift = std::fmod(0.618 * static_cast<double>(cell), 1.0);
        const double x = 60.0 + 43.0 * static_cast<double>(cell % 16) + shift;
        const double y = 60.0 + 43.0 * static_cast<double>(cell / 16) + std::fmod(3.0 * shift, 1.0);
        if (cell < 100) {
            stars.push_back({x, y, 4.0 + 2.0 * shift});
            // Beyond the reach of the photometry's test of neighbours, within the annulus.
            if (cell >= 15) {
                stars.push_back({x + 14.0, y + 1.0, 0.3 + 0.1 * shift});
            }
        } else {
            stars.push_back({x, y, 0.8 + 0.3 * shift});
        }
    }
    // A reference noisier than the quiet one, so that only the bright stars and not their
    // neighbours reach the signal to noise ratio of the correction.
    FrameTruth reference = quiet_reference();
    reference.noise = 0.002;
    reference.width = 768;
    reference.height = 768;
    FrameTruth frame = reference;
    frame.noise = 0.00025;
    frame.seed = 7;
    frame.fwhm = 0.6 * reference.fwhm;
    const auto reference_path =
        starbench::test::save_frame(render(stars, reference), directory / "reference.fits");
    const auto frame_path =
        starbench::test::save_frame(render(stars, frame), directory / "frame.fits");
    const LocalNormalisationReport report =
        starbench::compute_local_normalisation(Paths{frame_path}, small_options(reference_path));
    const starbench::NormalisedFrame& out = report.frames.front();
    CAPTURE(report.reference_stars, out.message, report.warnings, out.warnings,
            out.aperture_correction);
    REQUIRE(out.status == NormalisationStatus::normalised);
    REQUIRE(out.warnings.size() == 1);
    const std::string& warning = out.warnings.front();
    CHECK_THAT(warning, ContainsSubstring("the share of the stars' light outside the aperture "
                                          "cannot be measured ("));
    const std::size_t open = warning.find(" (") + 2;
    const std::size_t single = std::stoul(warning.substr(open));
    const std::size_t at = warning.find(" single star(s), ") + 17;
    const long share = std::stol(warning.substr(at));
    const std::size_t of = warning.find(" % of the ", at) + 10;
    const std::size_t candidates = std::stoul(warning.substr(of));
    CHECK(single >= 10);
    CHECK(share < 20);
    CHECK(share ==
          std::lround(100.0 * static_cast<double>(single) / static_cast<double>(candidates)));
    CHECK(report.reference_stars > 2 * candidates);
    CHECK_FALSE(out.aperture_corrected[0]);

    // Three such frames are most of a run: the run says it once and the frames no longer do.
    // Copies under names of their own: the first run's data file stands beside frame.fits.
    Paths several;
    for (const char* name : {"frame_2.fits", "frame_3.fits", "frame_4.fits"}) {
        several.push_back(directory / name);
        std::filesystem::copy_file(frame_path, several.back());
    }
    const LocalNormalisationReport run =
        starbench::compute_local_normalisation(several, small_options(reference_path));
    CAPTURE(run.warnings);
    REQUIRE(run.normalised == 3);
    std::size_t summaries = 0;
    for (const std::string& text : run.warnings) {
        if (text.find("3 of 3 frame(s) are not corrected for the share of the stars' light "
                      "outside the aperture") != std::string::npos) {
            ++summaries;
        }
    }
    CHECK(summaries == 1);
    for (const starbench::NormalisedFrame& one : run.frames) {
        CHECK(one.warnings.empty());
        CHECK(std::isnan(one.aperture_correction[0]));
    }
}

TEST_CASE("A frame that keeps a scale of 1 holds no aperture correction", "[local_normalisation]") {
    // A colour frame of sharper seeing than the reference, whose red and green channels measure
    // a scale with an aperture correction and whose blue one shows no star: with offsets only,
    // every channel keeps the scale 1, and none holds the correction any more, though what was
    // measured stays.
    const auto directory = starbench::test::fresh_directory("local_normalisation_offsets_only");
    FrameTruth reference = quiet_reference();
    reference.width = 768;
    reference.height = 768;
    reference.channels = 3;
    reference.integrated = true;
    FrameTruth frame = reference;
    frame.noise = 0.00025;
    frame.seed = 7;
    frame.brightness = 1.25;
    frame.fwhm = 0.6 * reference.fwhm;
    const std::vector<FieldStar> stars = field(reference.width, reference.height, 300);
    const auto reference_path =
        starbench::test::save_frame(render(stars, reference), directory / "reference.fits");
    Image image = render(stars, frame);
    const Image starless = render({}, frame);
    std::copy(starless.plane(2).begin(), starless.plane(2).end(), image.plane(2).begin());
    const auto frame_path = starbench::test::save_frame(image, directory / "frame.fits");
    LocalNormalisationOptions options = small_options(reference_path);
    for (const auto unmeasured :
         {starbench::UnmeasuredScale::mark_invalid, starbench::UnmeasuredScale::offsets_only}) {
        options.unmeasured_scale = unmeasured;
        options.overwrite = true;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(Paths{frame_path}, options);
        const starbench::NormalisedFrame& out = report.frames.front();
        CAPTURE(out.brightness, out.aperture_correction, out.warnings);
        REQUIRE(out.aperture_corrected.size() == 3);
        REQUIRE(std::isfinite(out.aperture_correction[0]));
        if (unmeasured == starbench::UnmeasuredScale::mark_invalid) {
            // Marked invalid, the frame keeps the scales measured, with the correction.
            CHECK(out.status == NormalisationStatus::invalid);
            CHECK(out.aperture_corrected[0]);
            CHECK_THAT(out.brightness[0], WithinRel(1.25, 0.003));
        } else {
            CHECK(out.status == NormalisationStatus::normalised);
            CHECK(out.brightness == std::vector<double>(3, 1.0));
            CHECK(out.aperture_corrected == std::vector<bool>(3, false));
        }
    }
}

TEST_CASE("Frames whose scale cannot be measured fail, are marked or keep a scale of 1",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_unmeasured");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    const auto reference_path =
        starbench::test::save_frame(render(stars, quiet_reference()), directory / "reference.fits");
    FrameTruth truth;
    truth.sky = [](double x, double) { return 0.06 + 2e-5 * x; };
    const auto starless = starbench::test::save_frame(render({}, truth), directory / "empty.fits");
    const auto good = starbench::test::save_frame(render(stars, truth), directory / "good.fits");
    const Paths paths{starless, good};
    LocalNormalisationOptions options = small_options(reference_path);

    SECTION("skip") {
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.frames[0].status == NormalisationStatus::failed);
        CHECK_THAT(report.frames[0].message,
                   ContainsSubstring("brightness scale cannot be measured"));
        CHECK_FALSE(std::filesystem::exists(directory / "empty.sbnorm"));
        CHECK(report.frames[1].status == NormalisationStatus::normalised);
        CHECK(report.normalised == 1);
        CHECK(report.failed == 1);
    }
    SECTION("mark invalid") {
        options.unmeasured_scale = starbench::UnmeasuredScale::mark_invalid;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.frames[0].status == NormalisationStatus::invalid);
        CHECK(report.invalid == 1);
        const LocalNormalisationData data =
            starbench::load_local_normalisation(directory / "empty.sbnorm");
        CHECK_FALSE(data.valid);
        CHECK_THAT(data.invalid_reason, ContainsSubstring("fewer than 10"));
    }
    SECTION("offsets only") {
        options.unmeasured_scale = starbench::UnmeasuredScale::offsets_only;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.frames[0].status == NormalisationStatus::normalised);
        CHECK(report.frames[0].brightness[0] == 1.0);
        CHECK(report.frames[0].stars[0] == 0);
        CHECK_FALSE(report.frames[0].warnings.empty());
    }
    SECTION("no brightness matched") {
        options.match_brightness = false;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.frames[0].status == NormalisationStatus::normalised);
        CHECK(report.frames[1].brightness[0] == 1.0);
        CHECK(report.reference_stars == 0);
    }
}

TEST_CASE("The star signal ranks frames by noise, background and stars", "[local_normalisation]") {
    const std::vector<FieldStar> stars = field(320, 256, 120);
    FrameTruth truth;
    truth.width = 320;
    truth.height = 256;
    truth.sky = [](double, double) { return 0.1; };
    // A fixed saturation level, so that a brighter sky does not change which stars count.
    starbench::StarSignalOptions options;
    options.saturation_level = 0.95;
    options.saturation_relative = false;
    const auto weight = [&](double noise, double sky, double brightness) {
        FrameTruth t = truth;
        t.noise = noise;
        t.sky = [sky](double, double) { return sky; };
        t.brightness = brightness;
        const starbench::StarSignal signal =
            starbench::measure_star_signal(render(stars, t), options);
        REQUIRE(signal.weight.size() == 1);
        CHECK(signal.stars > 50);
        CHECK_THAT(signal.noise[0], WithinRel(noise, 0.1));
        // The mean of the samples at or below the background: about 0.8 noise widths below it.
        CHECK_THAT(signal.background[0], WithinAbs(sky - 0.8 * noise, 0.3 * noise));
        CHECK_THAT(signal.weight[0], WithinRel(signal.flux_sum[0] * signal.mean_flux_sum[0] /
                                                   (signal.noise[0] * signal.background[0]),
                                               1e-12));
        return signal.weight[0];
    };
    const double base = weight(0.002, 0.1, 1.0);
    // W = (sum F)(sum F / A) / (noise x M): half the noise doubles it, twice the background
    // halves it, stars half as bright quarter it, less the faintest stars that are lost.
    CHECK_THAT(weight(0.001, 0.1, 1.0) / base, WithinRel(2.0, 0.1));
    CHECK_THAT(weight(0.002, 0.2, 1.0) / base, WithinRel(0.5, 0.03));
    const double fainter = weight(0.002, 0.1, 2.0) / base;
    CHECK(fainter > 0.18);
    CHECK(fainter < 0.28);
    CHECK_THROWS_AS(starbench::measure_star_signal(render(stars, truth), {.growth = 3.0}),
                    starbench::ParameterError);
}

TEST_CASE("The reference integrates the frames of the highest star signal",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_reference");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    // Seven frames whose noise falls with the index but for frame 0, the quietest.
    const std::vector<double> noises{0.001, 0.005, 0.0035, 0.003, 0.0025, 0.002, 0.0015};
    Paths paths;
    for (std::size_t i = 0; i < noises.size(); ++i) {
        FrameTruth truth;
        truth.noise = noises[i];
        truth.seed = static_cast<unsigned>(i + 10);
        truth.sky = [i](double x, double y) {
            const double slope = i % 2 == 0 ? 2e-5 : -2e-5;
            return 0.05 + 0.005 * static_cast<double>(i) + slope * (x - 256.0) + 1e-5 * y;
        };
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.output_directory = directory / "data";
    const bool xisf = starbench::format_available(starbench::FileFormat::xisf);
    const auto reference_path = directory / (xisf ? "reference.xisf" : "reference.fits");
    options.reference_output = reference_path;

    SECTION("best frames") {
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        // A third of seven, at least three: frames 0, 6 and 5.
        CHECK(report.reference_frames == std::vector<std::size_t>{0, 6, 5});
        CHECK_THAT(report.reference, ContainsSubstring("integration of the 3 frames"));
        CHECK(report.frames[0].weight == 1.0);
        CHECK(report.frames[1].weight < report.frames[2].weight);
        CHECK(report.normalised == 7);
        REQUIRE(std::filesystem::exists(reference_path));
        CHECK(report.reference_file == reference_path);
        // Every frame's data name the same reference. The frames are equally bright, so their
        // scales agree (the reference's own brightness follows the global normalisation of
        // its integration).
        const double k = report.frames[0].brightness[0];
        for (std::size_t i = 0; i < paths.size(); ++i) {
            const LocalNormalisationData data = starbench::load_local_normalisation(
                directory / "data" / ("frame_" + std::to_string(i) + ".sbnorm"));
            CHECK(data.reference_identity == report.reference_identity);
            CHECK(data.frame == "frame_" + std::to_string(i) + ".fits");
            CHECK_THAT(data.brightness[0], WithinRel(k, 0.005));
        }
        CHECK_THAT(k, WithinRel(1.0, 0.03));
        // The reference written is the one the identity names.
        const Image written = starbench::load_image(reference_path);
        options.reference = NormalisationReference::file;
        options.reference_file = reference_path;
        options.reference_output.clear();
        options.overwrite = true;
        const LocalNormalisationReport again =
            starbench::compute_local_normalisation(Paths{paths[3]}, options);
        CHECK(again.reference_identity == report.reference_identity);
        CHECK(written.width() == 512);
    }
    SECTION("best frame") {
        options.reference = NormalisationReference::best_frame;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.reference_frames == std::vector<std::size_t>{0});
        CHECK_THAT(report.reference, ContainsSubstring("frame_0.fits"));
        // The reference's own data: a scale of 1 and offsets of 0.
        const LocalNormalisationData data =
            starbench::load_local_normalisation(directory / "data" / "frame_0.sbnorm");
        CHECK_THAT(data.brightness[0], WithinAbs(1.0, 1e-12));
        for (const double offset : data.offsets[0]) {
            CHECK_THAT(offset, WithinAbs(0.0, 1e-12));
        }
    }
    SECTION("a reference of another size") {
        options.reference = NormalisationReference::file;
        FrameTruth small;
        small.width = 300;
        options.reference_file =
            starbench::test::save_frame(render({}, small), directory / "small.fits");
        CHECK_THROWS_WITH(starbench::compute_local_normalisation(paths, options),
                          ContainsSubstring("the reference has 300 x 512 pixels"));
    }
}

TEST_CASE("The best frames by the number of stars or by the PSF signal weight",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_criterion");
    const std::vector<FieldStar> all = field(512, 512, 300);
    // Frame 0 is the quietest with the fewest stars, frame 1 the noisiest with them all.
    const std::vector<std::size_t> counts{120, 300, 200, 250};
    const std::vector<double> noises{0.0003, 0.003, 0.002, 0.0025};
    Paths paths;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        FrameTruth truth;
        truth.noise = noises[i];
        truth.seed = static_cast<unsigned>(i + 30);
        const std::vector<FieldStar> stars(all.begin(),
                                           all.begin() + static_cast<std::ptrdiff_t>(counts[i]));
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.output_directory = directory / "data";
    options.reference = NormalisationReference::best_frame;
    options.overwrite = true;

    const LocalNormalisationReport by_signal =
        starbench::compute_local_normalisation(paths, options);
    CHECK(by_signal.reference_frames == std::vector<std::size_t>{0});
    CHECK_THAT(by_signal.reference, ContainsSubstring("(the highest star signal)"));

    options.reference_criterion = starbench::ReferenceCriterion::stars;
    const LocalNormalisationReport by_stars =
        starbench::compute_local_normalisation(paths, options);
    CHECK(by_stars.reference_frames == std::vector<std::size_t>{1});
    CHECK_THAT(by_stars.reference, ContainsSubstring("frame_1.fits (the most stars)"));
    // The weights are the numbers of stars measured, over the most.
    std::vector<double> stars;
    for (const auto& path : paths) {
        stars.push_back(
            static_cast<double>(starbench::measure_star_signal(starbench::load_image(path)).stars));
    }
    const double most = *std::max_element(stars.begin(), stars.end());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        CHECK_THAT(by_stars.frames[i].weight, WithinRel(stars[i] / most, 1e-12));
    }

    options.reference_criterion = starbench::ReferenceCriterion::psf_signal_weight;
    options.reference = NormalisationReference::best_frames;
    const LocalNormalisationReport by_psf = starbench::compute_local_normalisation(paths, options);
    CHECK_THAT(by_psf.reference,
               ContainsSubstring("integration of the 3 frames of the highest PSF signal weight"));
    // The weights are those of integrate_frames' PSF signal weights, over the highest.
    std::vector<double> psf;
    for (const auto& path : paths) {
        const Image frame = starbench::load_image(path);
        const starbench::PsfSignal measured = starbench::measure_psf_signal(frame);
        psf.push_back(starbench::psf_signal_weight(measured.channels[0],
                                                   starbench::measure_star_signal(frame).noise[0]));
    }
    const double highest = *std::max_element(psf.begin(), psf.end());
    std::vector<std::size_t> order(paths.size());
    for (std::size_t i = 0; i < paths.size(); ++i) {
        order[i] = i;
        CHECK_THAT(by_psf.frames[i].weight, WithinRel(psf[i] / highest, 1e-9));
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return psf[a] > psf[b]; });
    order.resize(3);
    CHECK(by_psf.reference_frames == order);

    CHECK(starbench::reference_criterion_from("stars") == starbench::ReferenceCriterion::stars);
    CHECK(starbench::identifier(starbench::ReferenceCriterion::psf_signal_weight) ==
          "psf_signal_weight");
    CHECK_FALSE(starbench::reference_criterion_from("fwhm"));
}

TEST_CASE("Local normalisation is the same with any threads and memory budget",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_threads");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 4; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 1);
        truth.brightness = 1.0 + 0.05 * static_cast<double>(i);
        truth.sky = [i](double x, double y) {
            return 0.04 + 1e-5 * static_cast<double>(i) * x + 3e-5 * y;
        };
        // A frame with a gradient of transparency, so that the plane of k is compared too.
        if (i == 2) {
            truth.tilt = {1.5e-4, 1e-4};
        }
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    const auto run = [&](const char* folder, unsigned threads, std::size_t budget) {
        options.output_directory = directory / folder;
        options.memory_budget = budget;
        ExecutionContext context;
        context.thread_limit = threads;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options, context);
        CHECK(report.normalised == 4);
        CHECK(report.frames[2].brightness_change[0] > 0.05);
        std::vector<std::string> files;
        for (std::size_t i = 0; i < 4; ++i) {
            files.push_back(starbench::test::read_file(directory / folder /
                                                       ("frame_" + std::to_string(i) + ".sbnorm")));
        }
        return files;
    };
    const std::vector<std::string> one = run("one", 1, std::size_t{1} << 32U);
    const std::vector<std::string> many = run("many", 7, 1);
    CHECK(one == many);
}

TEST_CASE("Local normalisation data files keep what they hold", "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_files");
    LocalNormalisationData data;
    data.frame = "light \"1\".fits";
    data.width = 300;
    data.height = 200;
    data.channels = 2;
    data.reference = "the file reference.xisf";
    data.reference_identity = "0123456789abcdef";
    data.scale = 96;
    data.samples_per_scale = 8;
    data.columns = 3;
    data.rows = 2;
    data.brightness = {1.0 / 3.0, 2.5e-7 + 1.0};
    data.brightness_slope_x = {1.0 / 7.0 * 1e-4, 0.0};
    data.brightness_slope_y = {-2.5e-5, 0.0};
    data.bias = {0.0, 0.0};
    data.stars = {12, 0};
    data.offsets = {{0.1, -0.2, 1e-9, 0.3, 0.4, -0.5}, {1, 2, 3, 4, 5, 6.000000000000001}};
    data.program_version = "1.2.3";
    const auto path = directory / "light.sbnorm";
    starbench::save_local_normalisation(data, path);
    const LocalNormalisationData read = starbench::load_local_normalisation(path);
    CHECK(read.frame == data.frame);
    CHECK(read.width == 300);
    CHECK(read.height == 200);
    CHECK(read.reference == data.reference);
    CHECK(read.reference_identity == data.reference_identity);
    CHECK(read.scale == 96);
    CHECK(read.columns == 3);
    CHECK(read.rows == 2);
    CHECK(read.valid);
    CHECK(read.brightness == data.brightness);
    CHECK(read.brightness_slope_x == data.brightness_slope_x);
    CHECK(read.brightness_slope_y == data.brightness_slope_y);
    CHECK(read.stars == data.stars);
    CHECK(read.offsets == data.offsets);
    CHECK(read.program_version == "1.2.3");
    CHECK(starbench::local_normalisation_path("/a/b/light.fits") ==
          std::filesystem::path("/a/b/light.sbnorm"));
    CHECK(starbench::local_normalisation_path("/a/b/light.fits", "/c") ==
          std::filesystem::path("/c/light.sbnorm"));

    const std::string text = starbench::test::read_file(path);
    const auto broken = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        const std::size_t at = changed.find(from);
        REQUIRE(at != std::string::npos);
        changed.replace(at, from.size(), to);
        const auto bad = directory / "bad.sbnorm";
        starbench::test::write_file(bad, changed);
        return bad;
    };
    CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("\"2.1\"", "\"3.0\"")),
                      ContainsSubstring("does not read"));
    CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("\"2.1\"", "\"0.9\"")),
                      ContainsSubstring("does not read"));
    // The slopes of channel 1, [0, 0]: one number, and so steep that k falls to 0 at an edge.
    CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("[0, 0]", "[0]")),
                      ContainsSubstring("\"brightness_slope\" that is not two numbers"));
    CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("[0, 0]", "[0.01, 0]")),
                      ContainsSubstring("not above 0 everywhere in the frame"));
    CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("starbench-local", "other")),
                      ContainsSubstring("is not of the format"));
    CHECK_THROWS_WITH(
        starbench::load_local_normalisation(broken("\"columns\": 3", "\"columns\": 4")),
        ContainsSubstring("one offset per node"));
    CHECK_THROWS_WITH(
        starbench::load_local_normalisation(broken("\"channels\": 2", "\"channels\": 3")),
        ContainsSubstring("one entry in \"channels\""));
    CHECK_THROWS_WITH(starbench::load_local_normalisation(directory / "missing.sbnorm"),
                      ContainsSubstring("cannot be opened"));
    // A later minor version is read; a version that is not two whole numbers is not.
    CHECK_NOTHROW(starbench::load_local_normalisation(broken("\"2.1\"", "\"2.7\"")));
    CHECK_NOTHROW(starbench::load_local_normalisation(broken("\"2.1\"", "\"2.12\"")));
    for (const char* version : {"\"2.\"", "\"2.x\"", "\"2.0.1\"", "\"+2.0\"", "\" 2.0\"", "\".0\"",
                                "\"2\"", "\"2.-1\""}) {
        INFO(version);
        CHECK_THROWS_WITH(starbench::load_local_normalisation(broken("\"2.1\"", version)),
                          ContainsSubstring("which is not <major>.<minor>"));
    }

    // The fingerprint of the frame is written only where it is known, and a file may lack it.
    CHECK(read.frame_fingerprint.empty());
    CHECK(text.find("fingerprint") == std::string::npos);
    LocalNormalisationData known = data;
    known.frame_fingerprint = "00112233445566778899aabbccddeeff";
    const auto known_path = directory / "known.sbnorm";
    starbench::save_local_normalisation(known, known_path);
    CHECK(starbench::load_local_normalisation(known_path).frame_fingerprint ==
          known.frame_fingerprint);
    CHECK_THROWS_WITH(starbench::load_local_normalisation(
                          broken("\"channels\": 2", "\"channels\": 2, \"fingerprint\": 3")),
                      ContainsSubstring("\"fingerprint\" that is no text"));

    // Data that the reader would refuse are not written, and the file at the place stays.
    const auto kept_path = directory / "kept.sbnorm";
    starbench::save_local_normalisation(data, kept_path);
    const std::string kept_text = starbench::test::read_file(kept_path);
    const auto refused = [&](const std::function<void(LocalNormalisationData&)>& change,
                             const char* why) {
        INFO(why);
        LocalNormalisationData bad = data;
        change(bad);
        CHECK_THROWS_WITH(starbench::save_local_normalisation(bad, kept_path),
                          ContainsSubstring(why));
        CHECK(starbench::test::read_file(kept_path) == kept_text);
    };
    // k at the middle 1, falling by 0.01 per pixel: -0.5 at the left edge of 300 pixels.
    refused([](LocalNormalisationData& d) { d.brightness_slope_x = {0.01, 0.0}; },
            "not above 0 everywhere in the frame");
    refused([](LocalNormalisationData& d) { d.brightness[1] = 0.0; },
            "not above 0 everywhere in the frame");
    refused(
        [](LocalNormalisationData& d) {
            d.brightness_slope_y[0] = std::numeric_limits<double>::quiet_NaN();
        },
        "not a finite number");
    refused(
        [](LocalNormalisationData& d) {
            d.offsets[1][2] = std::numeric_limits<double>::infinity();
        },
        "not a finite number");
    refused([](LocalNormalisationData& d) { d.bias[0] = std::numeric_limits<double>::quiet_NaN(); },
            "not a finite number");
    refused([](LocalNormalisationData& d) { d.brightness_slope_x = {0.0}; },
            "one slope of the brightness scale per channel");
    refused([](LocalNormalisationData& d) { d.brightness_slope_y = {0.0, 0.0, 0.0}; },
            "one slope of the brightness scale per channel");
    refused([](LocalNormalisationData& d) { d.stars = {12}; }, "one count of stars");
    refused([](LocalNormalisationData& d) { d.offsets[0].pop_back(); }, "one offset per node");
    refused([](LocalNormalisationData& d) { d.columns = 0; }, "one offset per node");
    refused([](LocalNormalisationData& d) { d.scale = 9000; }, "which no file holds");
    refused([](LocalNormalisationData& d) { d.width = 0; }, "which no file holds");
    refused([](LocalNormalisationData& d) { d.samples_per_scale = 33; }, "which no file holds");
    refused([](LocalNormalisationData& d) { d.channels = 65; }, "one value per channel");
    for (const std::string& name : starbench::test::directory_entries(directory)) {
        CHECK(name.find(".tmp") == std::string::npos);
    }

    // A file of format 1, without slopes, holds a constant k; the slopes read as 0, and the
    // rest as it was.
    std::string old_text = text;
    old_text.replace(old_text.find("\"2.1\""), 5, "\"1.0\"");
    for (std::size_t at = old_text.find("\"brightness_slope\""); at != std::string::npos;
         at = old_text.find("\"brightness_slope\"")) {
        const std::size_t line = old_text.rfind('\n', at);
        old_text.erase(line, old_text.find('\n', at) - line);
    }
    const auto old_path = directory / "old.sbnorm";
    starbench::test::write_file(old_path, old_text);
    const LocalNormalisationData old = starbench::load_local_normalisation(old_path);
    CHECK(old.brightness == data.brightness);
    CHECK(old.brightness_slope_x == std::vector<double>{0.0, 0.0});
    CHECK(old.brightness_slope_y == std::vector<double>{0.0, 0.0});
    CHECK(old.offsets == data.offsets);
    CHECK(old.brightness_at(0, 0, 0) == data.brightness[0]);
    CHECK(old.brightness_change(0) == 0.0);
    // Written again, it is a file of format 2 with slopes of 0.
    starbench::save_local_normalisation(old, directory / "again.sbnorm");
    CHECK_THAT(starbench::test::read_file(directory / "again.sbnorm"),
               ContainsSubstring("\"brightness_slope\": [0, 0]"));
    // k at the middle and its change across the frame.
    CHECK_THAT(read.brightness_at(0, 0, 0),
               WithinRel(1.0 / 3.0 + (1.0 / 7.0 * 1e-4) * -149.5 - 2.5e-5 * -99.5, 1e-14));
    CHECK_THAT(read.brightness_change(0),
               WithinRel((1.0 / 7.0 * 1e-4 * 300.0 + 2.5e-5 * 200.0) * 3.0, 1e-14));

    // A frame of another size than its data.
    CHECK_THROWS_WITH(starbench::apply_local_normalisation(Image(10, 10, 2), data, true),
                      ContainsSubstring("are for 300 x 200 pixels"));
}

TEST_CASE("Local normalisation refuses frames too small and colliding outputs",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_refusals");
    FrameTruth truth;
    truth.width = 400;
    truth.height = 300;
    const auto a = starbench::test::save_frame(render({}, truth), directory / "a.fits");
    std::filesystem::create_directories(directory / "other");
    const auto b = starbench::test::save_frame(render({}, truth), directory / "other" / "a.fits");
    LocalNormalisationOptions options;
    CHECK_THROWS_WITH(starbench::compute_local_normalisation(Paths{a}, options),
                      ContainsSubstring("choose a scale of at most 128"));
    options.scale = 128.0;
    options.output_directory = directory / "out";
    CHECK_THROWS_WITH(starbench::compute_local_normalisation(Paths{a, b}, options),
                      ContainsSubstring("would both write"));
    options.scale = 20000.0;
    CHECK_THROWS_AS(starbench::compute_local_normalisation(Paths{a}, options),
                    starbench::ParameterError);
    CHECK_THROWS_AS(starbench::compute_local_normalisation(Paths{}, LocalNormalisationOptions{}),
                    starbench::ProcessError);
}

TEST_CASE("A cancelled local normalisation leaves no partial files", "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_cancel");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 6; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 1);
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.output_directory = directory / "data";
    options.write_normalised_frames = true;
    std::atomic<bool> cancel{false};
    ExecutionContext context;
    context.cancel = &cancel;
    context.thread_limit = 2;
    context.progress = [&](double fraction) {
        if (fraction > 0.6) {
            cancel = true;
        }
    };
    CHECK_THROWS_AS(starbench::compute_local_normalisation(paths, options, context),
                    starbench::ProcessCancelled);
    // What was written is whole.
    for (const std::string& name : starbench::test::directory_entries(directory / "data")) {
        INFO(name);
        CHECK(name.find(".tmp") == std::string::npos);
        if (name.ends_with(".sbnorm")) {
            CHECK_NOTHROW(starbench::load_local_normalisation(directory / "data" / name));
        } else {
            CHECK_NOTHROW(starbench::load_image(directory / "data" / name));
        }
    }
}

TEST_CASE("A frame whose normalised frame cannot be written keeps its earlier data file",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_pair");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 4; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 61);
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.output_directory = directory / "data";
    options.write_normalised_frames = true;
    options.overwrite = true;
    // The data file of an earlier run, and a folder where the normalised frame would go.
    std::filesystem::create_directories(directory / "data" / "frame_2_n.fits");
    starbench::test::write_file(directory / "data" / "frame_2.sbnorm", "an earlier file");
    const LocalNormalisationReport report = starbench::compute_local_normalisation(paths, options);
    CHECK(report.normalised == 3);
    CHECK(report.failed == 1);
    const starbench::NormalisedFrame& failed = report.frames[2];
    CHECK(failed.status == NormalisationStatus::failed);
    CHECK(failed.data_file.empty());
    CHECK(failed.normalised_file.empty());
    CHECK(starbench::test::read_file(directory / "data" / "frame_2.sbnorm") == "an earlier file");
    for (const std::string& name : starbench::test::directory_entries(directory / "data")) {
        CHECK(name.find(".tmp") == std::string::npos);
    }
    for (const std::size_t i : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
        CHECK(report.frames[i].status == NormalisationStatus::normalised);
        CHECK(std::filesystem::is_regular_file(report.frames[i].data_file));
        CHECK(std::filesystem::is_regular_file(report.frames[i].normalised_file));
    }
}

TEST_CASE("A frame whose data file cannot be put in place leaves no normalised frame",
          "[local_normalisation]") {
    // The normalised frame is written, then the data file cannot replace a folder of its name:
    // the frame fails, and the normalised frame written for it is removed again, so that the
    // report and the folder agree.
    const auto directory = starbench::test::fresh_directory("local_normalisation_no_data");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 3; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 71);
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.output_directory = directory / "data";
    options.write_normalised_frames = true;
    options.overwrite = true;
    std::filesystem::create_directories(directory / "data" / "frame_1.sbnorm");
    const LocalNormalisationReport report = starbench::compute_local_normalisation(paths, options);
    CHECK(report.failed == 1);
    const starbench::NormalisedFrame& failed = report.frames[1];
    CHECK(failed.status == NormalisationStatus::failed);
    CHECK(failed.data_file.empty());
    CHECK(failed.normalised_file.empty());
    CHECK(std::none_of(failed.aperture_corrected.begin(), failed.aperture_corrected.end(),
                       [](bool corrected) { return corrected; }));
    CHECK_FALSE(std::filesystem::exists(directory / "data" / "frame_1_n.fits"));
    CHECK(std::filesystem::is_directory(directory / "data" / "frame_1.sbnorm"));
    for (const std::string& name : starbench::test::directory_entries(directory / "data")) {
        CHECK(name.find(".tmp") == std::string::npos);
    }
}

TEST_CASE("A normalised frame of an earlier run stays when its data file cannot be replaced",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_earlier");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 3; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 81);
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.output_directory = directory / "data";
    options.write_normalised_frames = true;
    options.overwrite = true;
    const auto image = directory / "data" / "frame_1_n.fits";
    const auto data = directory / "data" / "frame_1.sbnorm";
    REQUIRE(starbench::compute_local_normalisation(paths, options).normalised == 3);
    const std::string earlier_image = starbench::test::read_file(image);
    const std::string earlier_data = starbench::test::read_file(data);

    // The later run would write other files.
    options.scale = 64.0;
    SECTION("a folder stands in the place of the data file") {
        std::filesystem::remove(data);
        std::filesystem::create_directories(data);
    }
    SECTION("the publication of the data file is refused") {
        options.before_publish = [&](const auto&, const auto& file) {
            if (file == data) {
                throw starbench::ProcessError("refused");
            }
        };
    }
    const LocalNormalisationReport report = starbench::compute_local_normalisation(paths, options);
    CHECK(report.normalised == 2);
    CHECK(report.failed == 1);
    CHECK(report.frames[1].status == NormalisationStatus::failed);
    CHECK(report.frames[1].normalised_file.empty());
    // Compared without printing the files.
    REQUIRE(std::filesystem::is_regular_file(image));
    CHECK((starbench::test::read_file(image) == earlier_image));
    if (std::filesystem::is_regular_file(data)) {
        CHECK((starbench::test::read_file(data) == earlier_data));
    }
    // The others were replaced, and nothing is left beside them.
    CHECK(starbench::load_local_normalisation(report.frames[0].data_file).scale == 64);
    CHECK(starbench::test::directory_entries(directory / "data").size() == 6);
}

TEST_CASE("The reference of a local normalisation never replaces one of its frames",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_reference_frame");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 3; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 91);
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.output_directory = directory / "data";
    options.overwrite = GENERATE(true, false);
    options.reference_output = paths[1];
    SECTION("named as the frame is") {}
    SECTION("named in another way") {
        options.reference_output = directory / "data" / ".." / "frame_1.fits";
    }
    SECTION("through a link to the folder") {
        std::error_code failed;
        std::filesystem::create_directory_symlink(directory, directory / "link", failed);
        if (failed) {
            SKIP("links cannot be made here");
        }
        options.reference_output = directory / "link" / "frame_1.fits";
    }
    const std::string before = starbench::test::read_file(paths[1]);
    CHECK_THROWS_WITH(starbench::compute_local_normalisation(paths, options),
                      ContainsSubstring("would replace a frame"));
    CHECK((starbench::test::read_file(paths[1]) == before));
    CHECK_FALSE(std::filesystem::exists(directory / "data"));
}

TEST_CASE("Local normalisation never writes over the file its reference is read from",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_reference_input");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    FrameTruth truth;
    truth.seed = 97;
    const Paths paths{starbench::test::save_frame(render(stars, truth), directory / "frame.fits")};
    truth.seed = 98;
    std::filesystem::create_directory(directory / "data");
    // Named as the normalised frame of a run with a folder of its own.
    const auto file = directory / "data" / "frame_n.fits";
    starbench::test::save_frame(render(stars, truth), file);
    const std::string before = starbench::test::read_file(file);
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::file;
    options.reference_file = file;
    options.output_directory = directory / "data";
    options.overwrite = true;
    SECTION("as the file of the reference") { options.reference_output = file; }
    SECTION("as the file of the reference, named in another way") {
        options.reference_output = directory / "data" / ".." / "data" / "frame_n.fits";
    }
    SECTION("as the file of the reference, through a hard link") {
        std::error_code failed;
        std::filesystem::create_hard_link(file, directory / "linked.fits", failed);
        if (failed) {
            SKIP("links cannot be made here");
        }
        options.reference_output = directory / "linked.fits";
    }
    SECTION("as a normalised frame") { options.write_normalised_frames = true; }
    CHECK_THROWS_WITH(starbench::compute_local_normalisation(paths, options),
                      ContainsSubstring("would replace the file the reference is read from"));
    CHECK((starbench::test::read_file(file) == before));
}

TEST_CASE("A normalised frame never replaces a frame reached through a linked folder",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_linked");
    const auto folder = directory / "frames";
    std::filesystem::create_directory(folder);
    std::error_code failed;
    std::filesystem::create_directory_symlink(folder, directory / "link", failed);
    if (failed) {
        SKIP("links cannot be made here");
    }
    const std::vector<FieldStar> stars = field(512, 512, 300);
    FrameTruth truth;
    truth.seed = 95;
    starbench::test::save_frame(render(stars, truth), folder / "frame.fits");
    truth.seed = 96;
    starbench::test::save_frame(render(stars, truth), folder / "frame_n.fits");
    const std::string before = starbench::test::read_file(folder / "frame_n.fits");
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::best_frame;
    options.overwrite = true;
    const bool linked_output = GENERATE(true, false);
    CAPTURE(linked_output);
    const auto read = linked_output ? folder : directory / "link";
    options.output_directory = linked_output ? directory / "link" : folder;
    const Paths paths{read / "frame.fits", read / "frame_n.fits"};

    options.write_normalised_frames = true;
    CHECK_THROWS_WITH(starbench::compute_local_normalisation(paths, options),
                      ContainsSubstring("would replace a frame"));
    CHECK((starbench::test::read_file(folder / "frame_n.fits") == before));

    // Without normalised frames it runs, and the frame is none of an earlier run.
    options.write_normalised_frames = false;
    const LocalNormalisationReport report = starbench::compute_local_normalisation(paths, options);
    CHECK(report.normalised == 2);
    for (const std::string& warning : report.warnings) {
        CHECK_THAT(warning, !ContainsSubstring("was not written by this run"));
    }
}

TEST_CASE("A normalised frame of an earlier run beside newer data is named",
          "[local_normalisation]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_outdated");
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    for (std::size_t i = 0; i < 3; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 71);
        // The last frame shows no stars, so its scale cannot be measured.
        paths.push_back(
            starbench::test::save_frame(i == 2 ? render({}, truth) : render(stars, truth),
                                        directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.reference = NormalisationReference::file;
    options.reference_file = paths[0];
    options.output_directory = directory / "data";
    options.write_normalised_frames = true;
    options.unmeasured_scale = starbench::UnmeasuredScale::offsets_only;
    options.overwrite = true;
    const auto named = [](const LocalNormalisationReport& report) {
        std::vector<std::string> warnings;
        for (const std::string& warning : report.warnings) {
            if (warning.find("was not written by this run") != std::string::npos) {
                warnings.push_back(warning);
            }
        }
        return warnings;
    };
    const auto image = [&](int i) {
        return directory / "data" / ("frame_" + std::to_string(i) + "_n.fits");
    };
    const LocalNormalisationReport first = starbench::compute_local_normalisation(paths, options);
    REQUIRE(first.normalised == 3);
    CHECK(named(first).empty());
    const std::string earlier = starbench::test::read_file(image(2));

    SECTION("a run that writes only data files") {
        options.write_normalised_frames = false;
        const auto warnings = named(starbench::compute_local_normalisation(paths, options));
        REQUIRE(warnings.size() == 3);
        CHECK_THAT(warnings[0], ContainsSubstring("frame_0_n.fits"));
        CHECK_THAT(warnings[2], ContainsSubstring("frame_2_n.fits"));
        // A frame of this run with such a name is none of an earlier one.
        std::filesystem::remove(image(1));
        std::filesystem::rename(image(2), directory / "frame_1_n.fits");
        options.output_directory.clear();
        CHECK(named(starbench::compute_local_normalisation(
                        Paths{paths[1], directory / "frame_1_n.fits"}, options))
                  .empty());
    }
    SECTION("the reference saved under such a name") {
        options.reference_output = image(1);
        CHECK_THROWS_WITH(starbench::compute_local_normalisation(paths, options),
                          ContainsSubstring("would both write"));
        // Without normalised frames the name is free, and the file is of this run.
        options.write_normalised_frames = false;
        CHECK(named(starbench::compute_local_normalisation(paths, options)).size() == 2);
    }
    SECTION("a frame that is marked invalid") {
        options.unmeasured_scale = starbench::UnmeasuredScale::mark_invalid;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.invalid == 1);
        const auto warnings = named(report);
        REQUIRE(warnings.size() == 1);
        CHECK_THAT(warnings[0], ContainsSubstring("frame_2_n.fits"));
        // Nothing is removed.
        CHECK((starbench::test::read_file(image(2)) == earlier));
    }
    SECTION("a frame that fails keeps the pair of the earlier run") {
        options.unmeasured_scale = starbench::UnmeasuredScale::skip;
        const LocalNormalisationReport report =
            starbench::compute_local_normalisation(paths, options);
        CHECK(report.failed == 1);
        CHECK(named(report).empty());
    }
}

// --- Integration with local normalisation
// ---------------------------------------------------------

namespace {

/// Eight frames of one field: frame 0 quiet with a flat sky, the others with gradients of
/// several shapes and levels; frame 3 crossed by a satellite trail of trail_level.
struct GradientStack {
    Paths paths;
    /// The pixels of the trail.
    std::vector<std::size_t> trail;
    /// The flat sky of frame 0.
    double sky = 0.04;
};

GradientStack gradient_stack(const std::filesystem::path& directory, double trail_level) {
    GradientStack stack;
    const std::vector<FieldStar> stars = field(512, 512, 300);
    const auto on_trail = [](double x, double y) { return std::abs(y - 0.6 * x - 80.0) < 1.6; };
    for (std::size_t i = 0; i < 8; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 20);
        truth.noise = i == 0 ? 0.0008 : 0.002;
        truth.brightness = 1.0 + 0.04 * static_cast<double>(i % 3);
        const double tilt = (static_cast<double>(i % 4) - 1.5) * 3e-5;
        const double bow = (static_cast<double>(i % 3) - 1.0) * 0.12;
        truth.sky = [i, tilt, bow, &stack](double x, double y) {
            if (i == 0) {
                return stack.sky;
            }
            const double u = x / 512.0 - 0.5;
            const double v = y / 512.0 - 0.5;
            return 0.08 + 0.004 * static_cast<double>(i) + tilt * (x - y) + bow * (u * u + v * v);
        };
        if (i == 3) {
            truth.extra = [on_trail, trail_level](double x, double y) {
                return on_trail(x, y) ? trail_level : 0.0;
            };
        }
        stack.paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    for (std::size_t y = 0; y < 512; ++y) {
        for (std::size_t x = 0; x < 512; ++x) {
            if (on_trail(static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5)) {
                stack.trail.push_back(y * 512 + x);
            }
        }
    }
    return stack;
}

/// The median of the samples of an image at the given pixels, less the median of those beside
/// them (8 pixels lower).
double trail_excess(const Image& image, const std::vector<std::size_t>& trail) {
    std::vector<double> on;
    std::vector<double> beside;
    for (const std::size_t index : trail) {
        if (index >= 8 * 512 + 0 && index + 8 * 512 < image.plane(0).size()) {
            on.push_back(static_cast<double>(image.plane(0)[index]));
            beside.push_back(static_cast<double>(image.plane(0)[index + 8 * 512]));
        }
    }
    return starbench::test::median_of(on) - starbench::test::median_of(beside);
}

/// The range of the medians of the cells of 64 x 64 pixels of an image: how far its background
/// departs from flat.
double background_range(const Image& image) {
    double lowest = std::numeric_limits<double>::infinity();
    double highest = -lowest;
    for (std::size_t cy = 0; cy < 8; ++cy) {
        for (std::size_t cx = 0; cx < 8; ++cx) {
            std::vector<double> cell;
            for (std::size_t y = cy * 64; y < cy * 64 + 64; ++y) {
                for (std::size_t x = cx * 64; x < cx * 64 + 64; ++x) {
                    cell.push_back(static_cast<double>(image.plane(0)[y * 512 + x]));
                }
            }
            const double median = starbench::test::median_of(cell);
            lowest = std::min(lowest, median);
            highest = std::max(highest, median);
        }
    }
    return highest - lowest;
}

} // namespace

TEST_CASE("Integration with local normalisation rejects a trail and flattens gradients",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_integration");
    const double trail_level = 0.012;
    const GradientStack stack = gradient_stack(directory, trail_level);
    LocalNormalisationOptions normalisation;
    normalisation.scale = 128.0;
    normalisation.samples_per_scale = 4;
    normalisation.reference = NormalisationReference::best_frame;
    const LocalNormalisationReport normalised =
        starbench::compute_local_normalisation(stack.paths, normalisation);
    REQUIRE(normalised.normalised == 8);
    REQUIRE(normalised.reference_frames == std::vector<std::size_t>{0});

    starbench::IntegrationOptions global;
    global.rejection_maps = false;
    global.rejection = starbench::IntegrationRejection::winsorised_sigma_clipping;
    // Offsets only, and equal weights: the scale of a frame, measured over all of it, would
    // follow its gradient.
    global.output_normalisation = starbench::IntegrationNormalisation::additive;
    global.rejection_normalisation = starbench::IntegrationNormalisation::additive;
    global.weighting = starbench::IntegrationWeighting::none;
    const starbench::Integration plain = starbench::integrate_frames(stack.paths, global);
    starbench::IntegrationOptions options = global;
    options.local_normalisation = starbench::find_local_normalisation(stack.paths);
    const starbench::Integration local = starbench::integrate_frames(stack.paths, options);
    CHECK(local.report.local_rejection);
    CHECK(local.report.local_output);
    CHECK_THAT(local.report.local_reference, ContainsSubstring("frame_0.fits"));

    // The trail: an eighth of it remains with the global normalisation, nothing with the local.
    const double plain_trail = trail_excess(plain.image, stack.trail);
    const double local_trail = trail_excess(local.image, stack.trail);
    UNSCOPED_INFO("trail left: global " << plain_trail << ", local " << local_trail);
    CHECK(plain_trail > 0.5 * trail_level / 8.0);
    CHECK(std::abs(local_trail) < 0.1 * trail_level / 8.0);
    CHECK(local.report.frames[3].rejected_high[0] > plain.report.frames[3].rejected_high[0] + 500);

    // The background: the flat sky of the reference with the local normalisation.
    const double plain_range = background_range(plain.image);
    const double local_range = background_range(local.image);
    UNSCOPED_INFO("background range: global " << plain_range << ", local " << local_range);
    CHECK(local_range < 1e-3);
    CHECK(plain_range > 5.0 * local_range);

    // The HISTORY says how.
    bool said = false;
    for (const starbench::HeaderKeyword& keyword : local.image.metadata().keywords) {
        if (keyword.name == "HISTORY" && std::holds_alternative<std::monostate>(keyword.value) &&
            keyword.comment.find("local normalisation for the rejection and the result") !=
                std::string::npos) {
            said = true;
        }
    }
    CHECK(said);

    SECTION("for the rejection alone") {
        options.local_output = false;
        const starbench::Integration rejection = starbench::integrate_frames(stack.paths, options);
        CHECK(rejection.report.local_rejection);
        CHECK_FALSE(rejection.report.local_output);
        CHECK(std::abs(trail_excess(rejection.image, stack.trail)) < 0.1 * trail_level / 8.0);
        CHECK_THAT(background_range(rejection.image), WithinRel(plain_range, 0.2));
    }
    SECTION("the same with any threads and memory budget") {
        ExecutionContext one;
        one.thread_limit = 1;
        options.memory_budget = 1;
        const starbench::Integration small = starbench::integrate_frames(stack.paths, options, one);
        CHECK(small.report.strip_count == 512);
        CHECK(starbench::detail::sample_hash(small.image) ==
              starbench::detail::sample_hash(local.image));
        options.region = starbench::IntegrationRegion{100, 50, 200, 300};
        const starbench::Integration part = starbench::integrate_frames(stack.paths, options);
        bool same = true;
        for (std::size_t y = 0; y < 300; ++y) {
            for (std::size_t x = 0; x < 200; ++x) {
                same = same && part.image.plane(0)[y * 200 + x] ==
                                   local.image.plane(0)[(y + 50) * 512 + x + 100];
            }
        }
        CHECK(same);
    }
}

TEST_CASE("A trail in one frame does not stay in a reference of 6 to 9 frames",
          "[local_normalisation][integration]") {
    const std::size_t in_reference = GENERATE(std::size_t{6}, std::size_t{9});
    CAPTURE(in_reference);
    const auto directory = starbench::test::fresh_directory("local_normalisation_reference_trail");
    const std::vector<FieldStar> stars = field(512, 512, 60);
    const auto on_trail = [](double x, double y) { return std::abs(y - 0.6 * x - 80.0) < 1.6; };
    const double level = 0.1;
    // The first frames are the quiet ones the reference takes; the third is crossed by the trail.
    Paths paths;
    for (std::size_t i = 0; i < 3 * in_reference - 2; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 40);
        truth.noise = i < in_reference ? 0.002 : 0.01;
        if (i == 2) {
            truth.extra = [&](double x, double y) { return on_trail(x, y) ? level : 0.0; };
        }
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
    }
    LocalNormalisationOptions options;
    options.scale = 128.0;
    options.samples_per_scale = 4;
    options.match_brightness = false;
    options.output_directory = directory / "data";
    options.reference_output = directory / "reference.fits";
    const LocalNormalisationReport report = starbench::compute_local_normalisation(paths, options);
    REQUIRE(report.reference_frames.size() == in_reference);
    REQUIRE(std::count(report.reference_frames.begin(), report.reference_frames.end(), 2U) == 1);
    std::vector<std::size_t> trail;
    for (std::size_t i = 0; i < std::size_t{512} * 512; ++i) {
        if (on_trail(static_cast<double>(i % 512) + 0.5, static_cast<double>(i / 512) + 0.5)) {
            trail.push_back(i);
        }
    }
    // A plain mean would keep level / in_reference of it.
    CHECK(std::abs(trail_excess(starbench::load_image(options.reference_output), trail)) <
          0.02 * level / static_cast<double>(in_reference));
}

TEST_CASE("Integration with identity local normalisation equals no normalisation",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_identity");
    const GradientStack stack = gradient_stack(directory, 0.05);
    starbench::IntegrationOptions none;
    none.output_normalisation = starbench::IntegrationNormalisation::none;
    none.rejection_normalisation = starbench::IntegrationNormalisation::none;
    none.weighting = starbench::IntegrationWeighting::none;
    starbench::IntegrationOptions options = none;
    options.output_normalisation = starbench::IntegrationNormalisation::additive_with_scaling;
    options.rejection_normalisation = starbench::IntegrationNormalisation::additive_with_scaling;
    for (const auto& path : stack.paths) {
        auto data = std::make_shared<LocalNormalisationData>();
        data->frame = path.filename().string();
        data->width = 512;
        data->height = 512;
        data->channels = 1;
        data->reference_identity = "same";
        data->columns = 5;
        data->rows = 3;
        data->brightness = {1.0};
        data->bias = {0.0};
        data->stars = {0};
        data->offsets = {std::vector<double>(15, 0.0)};
        options.local_normalisation.push_back(data);
    }
    const starbench::Integration expected = starbench::integrate_frames(stack.paths, none);
    const starbench::Integration local = starbench::integrate_frames(stack.paths, options);
    CHECK(starbench::detail::sample_hash(local.image) ==
          starbench::detail::sample_hash(expected.image));
    CHECK(starbench::detail::sample_hash(*local.low_rejection_map) ==
          starbench::detail::sample_hash(*expected.low_rejection_map));
}

TEST_CASE("Integration applies the plane of the brightness scale",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_plane");
    // Frames of one field under gradients of transparency, and data that hold the truth: k at each
    // pixel and offsets of reference sky - k x frame sky at the nodes.
    const std::vector<FieldStar> stars = field(512, 512, 300);
    Paths paths;
    std::vector<std::shared_ptr<const LocalNormalisationData>> exact;
    for (std::size_t i = 0; i < 8; ++i) {
        FrameTruth truth;
        truth.seed = static_cast<unsigned>(i + 40);
        truth.sky = [](double, double) { return 0.05; };
        truth.brightness = 1.0 + 0.02 * static_cast<double>(i % 3);
        // Frame 5 by 10 % across, corner to corner (512 x (1.25e-4 + 0.75e-4) = 0.1024), the
        // others by up to 2.7 %.
        truth.tilt = i == 5 ? std::array<double, 2>{1.25e-4, 0.75e-4}
                            : std::array<double, 2>{(static_cast<double>(i) - 3.5) * 1.2e-5,
                                                    (static_cast<double>(i % 2) - 0.5) * 2e-5};
        paths.push_back(starbench::test::save_frame(
            render(stars, truth), directory / ("frame_" + std::to_string(i) + ".fits")));
        auto data = std::make_shared<LocalNormalisationData>();
        data->frame = paths.back().filename().string();
        data->width = 512;
        data->height = 512;
        data->channels = 1;
        data->reference_identity = "truth";
        data->columns = 4;
        data->rows = 4;
        data->brightness = {truth.brightness};
        data->brightness_slope_x = {truth.brightness * truth.tilt[0]};
        data->brightness_slope_y = {truth.brightness * truth.tilt[1]};
        data->bias = {0.0};
        data->stars = {300};
        std::vector<double> offsets;
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t column = 0; column < 4; ++column) {
                const double x = (static_cast<double>(column) + 0.5) * 128.0;
                const double y = (static_cast<double>(row) + 0.5) * 128.0;
                offsets.push_back(0.05 - channel_brightness_at(truth, 0, x, y) * 0.05);
            }
        }
        data->offsets = {offsets};
        exact.push_back(data);
    }
    // The model before the plane: k at the middle alone, and the offsets that go with it,
    // reference sky - k x frame sky at every node.
    std::vector<std::shared_ptr<const LocalNormalisationData>> constant;
    for (const auto& data : exact) {
        auto flat = std::make_shared<LocalNormalisationData>(*data);
        flat->brightness_slope_x.clear();
        flat->brightness_slope_y.clear();
        flat->offsets = {std::vector<double>(16, 0.05 - flat->brightness[0] * 0.05)};
        constant.push_back(flat);
    }

    SECTION("the result is the mean of the frames normalised") {
        starbench::IntegrationOptions options;
        options.rejection = starbench::IntegrationRejection::none;
        options.weighting = starbench::IntegrationWeighting::none;
        options.local_normalisation = exact;
        const starbench::Integration result = starbench::integrate_frames(paths, options);
        REQUIRE(result.report.local_output);
        std::vector<double> sum(512 * 512, 0.0);
        for (std::size_t i = 0; i < 8; ++i) {
            const Image frame = starbench::load_image(paths[i]);
            for (std::size_t y = 0; y < 512; ++y) {
                for (std::size_t x = 0; x < 512; ++x) {
                    sum[y * 512 + x] += exact[i]->normalise(
                        0, x, y, static_cast<double>(frame.plane(0)[y * 512 + x]));
                }
            }
        }
        // The same in single precision, or the float next to it: the integration takes B from
        // the spline's coefficients of each row, normalise() from the surface at the pixel, which
        // differ in the last bits of a double and may round to neighbouring floats.
        std::size_t equal = 0;
        std::size_t beyond = 0;
        for (std::size_t i = 0; i < sum.size(); ++i) {
            const auto expected = static_cast<float>(sum[i] / 8.0);
            const float value = result.image.plane(0)[i];
            equal += value == expected ? 1U : 0U;
            beyond += value == expected || value == std::nextafter(expected, 1.0F) ||
                              value == std::nextafter(expected, 0.0F)
                          ? 0U
                          : 1U;
        }
        CHECK(beyond == 0);
        CHECK(equal > sum.size() * 9 / 10);
    }
    SECTION("the rejection judges the stars with k at their place") {
        starbench::IntegrationOptions options;
        options.rejection = starbench::IntegrationRejection::robust_sigma_clipping;
        options.weighting = starbench::IntegrationWeighting::none;
        options.local_normalisation = exact;
        const starbench::Integration plane = starbench::integrate_frames(paths, options);
        options.local_normalisation = constant;
        const starbench::Integration flat = starbench::integrate_frames(paths, options);
        // The frames rejected per pixel in the cores (3 x 3 pixels) of the stars of a peak of at
        // least 0.1 where frame 5's k differs from k at its middle by 3.5 % or more: there the
        // constant k leaves its star cores too faint or too bright.
        const double sigma = 3.0 / (2.0 * std::sqrt(2.0 * std::numbers::ln2));
        const LocalNormalisationData& tilted = *exact[5];
        const auto in_cores = [&](const starbench::Integration& result) {
            double rejected = 0.0;
            std::size_t pixels = 0;
            for (const FieldStar& star : stars) {
                const double peak = star.flux / (2.0 * std::numbers::pi * sigma * sigma);
                const double off = std::abs(tilted.slope_x(0) * (star.x - 256.0) +
                                            tilted.slope_y(0) * (star.y - 256.0)) /
                                   tilted.brightness[0];
                if (peak < 0.1 || off < 0.035) {
                    continue;
                }
                const auto cx = static_cast<std::ptrdiff_t>(std::floor(star.x));
                const auto cy = static_cast<std::ptrdiff_t>(std::floor(star.y));
                for (std::ptrdiff_t y = cy - 1; y <= cy + 1; ++y) {
                    for (std::ptrdiff_t x = cx - 1; x <= cx + 1; ++x) {
                        if (x < 0 || y < 0 || x >= 512 || y >= 512) {
                            continue;
                        }
                        const auto i =
                            static_cast<std::size_t>(y) * 512 + static_cast<std::size_t>(x);
                        rejected += static_cast<double>(result.low_rejection_map->plane(0)[i]) +
                                    static_cast<double>(result.high_rejection_map->plane(0)[i]);
                        ++pixels;
                    }
                }
            }
            REQUIRE(pixels > 50);
            return 8.0 * rejected / static_cast<double>(pixels);
        };
        // The samples of frame 5 rejected over the whole frame, as a share of the mean of the
        // others: the sky, which the offsets match either way, is rejected alike.
        const auto excess = [](const starbench::Integration& result) {
            double others = 0.0;
            for (std::size_t i = 0; i < 8; ++i) {
                const auto& frame = result.report.frames[i];
                if (i != 5) {
                    others += static_cast<double>(frame.rejected_low[0] + frame.rejected_high[0]);
                }
            }
            const auto& frame = result.report.frames[5];
            return static_cast<double>(frame.rejected_low[0] + frame.rejected_high[0]) /
                   (others / 7.0);
        };
        UNSCOPED_INFO("in the cores: plane " << in_cores(plane) << ", constant " << in_cores(flat)
                                             << " frames rejected per pixel; frame 5 rejected "
                                             << excess(plane) << " and " << excess(flat)
                                             << " times as often as the others");
        CHECK(in_cores(flat) > 1.8 * in_cores(plane));
        CHECK(excess(plane) < 1.1);
        CHECK(excess(flat) < 1.1);
    }
}

TEST_CASE("Integration checks the local normalisation data", "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_checks");
    const GradientStack stack = gradient_stack(directory, 0.05);
    LocalNormalisationOptions normalisation;
    normalisation.scale = 128.0;
    normalisation.samples_per_scale = 4;
    normalisation.reference = NormalisationReference::best_frame;
    normalisation.output_directory = directory / "data";
    REQUIRE(starbench::compute_local_normalisation(stack.paths, normalisation).normalised == 8);
    starbench::IntegrationOptions options;
    options.weighting = starbench::IntegrationWeighting::none;
    options.local_normalisation =
        starbench::find_local_normalisation(stack.paths, directory / "data");
    REQUIRE(options.local_normalisation.size() == 8);

    SECTION("a frame without data") {
        options.local_normalisation[5] = nullptr;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("no local normalisation data for"));
        options.local_fallback = true;
        const starbench::Integration result = starbench::integrate_frames(stack.paths, options);
        CHECK_FALSE(result.report.local_output);
        REQUIRE_FALSE(result.report.warnings.empty());
        CHECK_THAT(result.report.warnings.front(), ContainsSubstring("normalised globally"));
    }
    SECTION("a frame without data beside one marked invalid") {
        options.local_normalisation[5] = nullptr;
        auto invalid = std::make_shared<LocalNormalisationData>(*options.local_normalisation[6]);
        invalid->valid = false;
        invalid->invalid_reason = "too few stars";
        options.local_normalisation[6] = invalid;
        options.local_fallback = true;
        // The others are normalised globally; the mark still leaves its frame out.
        const starbench::Integration result = starbench::integrate_frames(stack.paths, options);
        CHECK_FALSE(result.report.local_rejection);
        CHECK_FALSE(result.report.local_output);
        CHECK(result.report.included == 7);
        CHECK(result.report.frames[5].included);
        CHECK(result.report.frames[6].invalid_local_normalisation);
        CHECK_FALSE(result.report.frames[6].included);
        bool warned = false;
        for (const std::string& warning : result.report.warnings) {
            warned = warned || warning.find("too few stars") != std::string::npos;
        }
        CHECK(warned);
        // As if it had never been in the list.
        std::vector<std::filesystem::path> rest = stack.paths;
        rest.erase(rest.begin() + 6);
        starbench::IntegrationOptions global = options;
        global.local_normalisation.clear();
        CHECK(starbench::detail::sample_hash(result.image) ==
              starbench::detail::sample_hash(starbench::integrate_frames(rest, global).image));
        // As the reference it is an error, as with every frame's data there.
        options.reference_frame = 6;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("too few stars"));
    }
    SECTION("another frame's data") {
        std::swap(options.local_normalisation[1], options.local_normalisation[2]);
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("are those of frame_2.fits"));
    }
    SECTION("another reference") {
        auto other = std::make_shared<LocalNormalisationData>(*options.local_normalisation[4]);
        other->reference_identity = "another";
        options.local_normalisation[4] = other;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("different references"));
    }
    SECTION("another size") {
        auto other = std::make_shared<LocalNormalisationData>(*options.local_normalisation[4]);
        other->width = 500;
        options.local_normalisation[4] = other;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("are for 500 x 512 pixels"));
    }
    SECTION("invalid frames are left out") {
        auto invalid = std::make_shared<LocalNormalisationData>(*options.local_normalisation[6]);
        invalid->valid = false;
        invalid->invalid_reason = "too few stars";
        options.local_normalisation[6] = invalid;
        const starbench::Integration result = starbench::integrate_frames(stack.paths, options);
        CHECK(result.report.included == 7);
        CHECK(result.report.frames[6].invalid_local_normalisation);
        CHECK_FALSE(result.report.frames[6].included);
        bool warned = false;
        for (const std::string& warning : result.report.warnings) {
            warned = warned || warning.find("too few stars") != std::string::npos;
        }
        CHECK(warned);
        options.local_normalisation[0] = invalid;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("are those of frame_6.fits"));
        auto first = std::make_shared<LocalNormalisationData>(*invalid);
        first->frame = "frame_0.fits";
        options.local_normalisation[0] = first;
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, options),
                          ContainsSubstring("the reference frame"));
        options.reference_highest_weight = true;
        CHECK(starbench::integrate_frames(stack.paths, options).report.included == 6);
    }
    SECTION("a frame registered again under its name") {
        const auto about_samples = [](const starbench::Integration& result) {
            std::vector<std::string> found;
            for (const std::string& warning : result.report.warnings) {
                if (warning.find("other samples") != std::string::npos) {
                    found.push_back(warning);
                }
            }
            return found;
        };
        const starbench::Integration before = starbench::integrate_frames(stack.paths, options);
        CHECK(about_samples(before).empty());
        // Moved by one pixel, as by another registration.
        const Image frame = starbench::load_image(stack.paths[3]);
        Image moved = frame;
        std::copy(frame.samples().begin(), frame.samples().end() - 1, moved.samples().begin() + 1);
        starbench::test::save_frame(moved, stack.paths[3]);
        const starbench::Integration after = starbench::integrate_frames(stack.paths, options);
        const std::vector<std::string> warnings = about_samples(after);
        REQUIRE(warnings.size() == 1);
        CHECK_THAT(warnings[0], ContainsSubstring("frame_3.fits"));
        // A warning only: the data are applied to the frame all the same.
        CHECK(after.report.included == 8);
        CHECK(after.report.local_output);
        // A second one is counted.
        starbench::test::save_frame(moved, stack.paths[5]);
        const std::vector<std::string> two =
            about_samples(starbench::integrate_frames(stack.paths, options));
        REQUIRE(two.size() == 1);
        CHECK_THAT(two[0], ContainsSubstring("frame_3.fits and 1 more"));
        // Data without a fingerprint, of an earlier version, are used without a word.
        for (auto& data : options.local_normalisation) {
            auto earlier = std::make_shared<LocalNormalisationData>(*data);
            earlier->frame_fingerprint.clear();
            data = earlier;
        }
        const starbench::Integration plain = starbench::integrate_frames(stack.paths, options);
        CHECK(about_samples(plain).empty());
    }
    SECTION("the mark of a frame registered again, where the run falls back") {
        // Only the marks of the data count then, and only their frames are named.
        options.local_normalisation[5] = nullptr;
        auto invalid = std::make_shared<LocalNormalisationData>(*options.local_normalisation[6]);
        invalid->valid = false;
        invalid->frame_fingerprint = "another";
        options.local_normalisation[6] = invalid;
        auto unused = std::make_shared<LocalNormalisationData>(*options.local_normalisation[2]);
        unused->frame_fingerprint = "another";
        options.local_normalisation[2] = unused;
        options.local_fallback = true;
        const starbench::Integration result = starbench::integrate_frames(stack.paths, options);
        CHECK(std::count_if(result.report.warnings.begin(), result.report.warnings.end(),
                            [](const std::string& warning) {
                                return warning.find("frame_6.fits were made from other samples") !=
                                       std::string::npos;
                            }) == 1);
        CHECK(std::none_of(result.report.warnings.begin(), result.report.warnings.end(),
                           [](const std::string& warning) {
                               return warning.find("frame_2.fits") != std::string::npos;
                           }));
    }
    SECTION("the wrong number") {
        options.local_normalisation.pop_back();
        CHECK_THROWS_AS(starbench::integrate_frames(stack.paths, options),
                        starbench::ParameterError);
    }
    SECTION("slopes and numbers handed over directly that a file could not hold") {
        const auto refused = [&](const std::function<void(LocalNormalisationData&)>& change,
                                 const char* why) {
            INFO(why);
            auto other = std::make_shared<LocalNormalisationData>(*options.local_normalisation[3]);
            change(*other);
            starbench::IntegrationOptions run = options;
            run.local_normalisation[3] = other;
            CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, run),
                              ContainsSubstring("local normalisation data of") &&
                                  ContainsSubstring("frame_3.fits") && ContainsSubstring(why));
        };
        refused([](LocalNormalisationData& d) { d.brightness_slope_x = {1e-5, 2e-5}; },
                "one slope of the brightness scale per channel");
        refused(
            [](LocalNormalisationData& d) {
                d.brightness_slope_y = {std::numeric_limits<double>::quiet_NaN()};
            },
            "not a finite number");
        // k falls by 0.01 per pixel: below 0 within 100 pixels of the middle of 512.
        refused([](LocalNormalisationData& d) { d.brightness_slope_x = {-0.01}; },
                "not above 0 everywhere in the frame");
        refused(
            [](LocalNormalisationData& d) {
                d.offsets[0][1] = std::numeric_limits<double>::infinity();
            },
            "not a finite number");
        refused([](LocalNormalisationData& d) { d.bias.clear(); }, "one value per channel");
        refused([](LocalNormalisationData& d) { d.offsets[0].push_back(0.0); },
                "one offset per node");
    }
}

TEST_CASE("The fingerprint of a frame is the same read by Local Normalisation and Integration",
          "[local_normalisation][integration]") {
    // Wide enough that the statistics take 1024 of the 1300 rows.
    const std::size_t width = 2048;
    const std::size_t height = 1300;
    const auto directory = starbench::test::fresh_directory("local_normalisation_fingerprint");
    LocalNormalisationOptions normalisation = small_options({});
    normalisation.scale = 512.0;
    normalisation.match_brightness = false;
    normalisation.output_directory = directory / "data";
    starbench::IntegrationOptions integration;
    integration.weighting = starbench::IntegrationWeighting::none;
    integration.rejection = starbench::IntegrationRejection::none;

    Paths paths;
    std::size_t channels = 1;
    SECTION("files of one channel in several sample formats") {
        const std::vector<FieldStar> none;
        FrameTruth truth;
        truth.width = width;
        truth.height = height;
        const auto save = [&](const char* name, starbench::SampleFormat format) {
            starbench::SaveOptions options;
            options.sample_format = format;
            truth.seed = static_cast<unsigned>(paths.size() + 60);
            paths.push_back(directory / name);
            starbench::save_image(render(none, truth), paths.back(), options);
        };
        save("float.fits", starbench::SampleFormat::float32);
        save("integer.fits", starbench::SampleFormat::uint16);
        save("integer32.fits", starbench::SampleFormat::uint32);
        save("tiff.tif", starbench::SampleFormat::uint16);
        save("bottom_up.fits", starbench::SampleFormat::float32);
        std::string file = starbench::test::read_file(paths.back());
        const std::string top_down = "'TOP-DOWN' ";
        const std::size_t at = file.find(top_down);
        REQUIRE(at != std::string::npos);
        file.replace(at, top_down.size(), "'BOTTOM-UP'");
        starbench::test::write_file(paths.back(), file);
        if (starbench::format_available(starbench::FileFormat::xisf)) {
            save("xisf.xisf", starbench::SampleFormat::uint16);
        }
    }
    SECTION("files of three channels, with samples that are not finite") {
        channels = 3;
        FrameTruth truth;
        truth.width = width;
        truth.height = height;
        truth.channels = channels;
        for (const char* name : {"one.fits", "two.tif", "three.fits"}) {
            truth.seed = static_cast<unsigned>(paths.size() + 70);
            Image frame = render({}, truth);
            for (std::size_t x = 0; x < width; ++x) {
                frame.samples()[x] = x % 2 == 0 ? std::numeric_limits<float>::quiet_NaN() : -0.0F;
            }
            paths.push_back(starbench::test::save_frame(frame, directory / name));
        }
    }
    normalisation.reference_file = paths.front();
    const LocalNormalisationReport report =
        starbench::compute_local_normalisation(paths, normalisation);
    REQUIRE(report.normalised == paths.size());

    // The rule of docs/formats/local-normalisation.md, written out.
    const Image first = starbench::load_image(paths.front());
    std::string bytes =
        std::to_string(width) + "x" + std::to_string(height) + "x" + std::to_string(channels) + ":";
    const std::size_t rows = std::clamp<std::size_t>(2097152 / width, 1, height);
    REQUIRE(rows == 1024);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t k = 0; k < rows; ++k) {
            const std::size_t y = (2 * k + 1) * height / (2 * rows);
            const auto row = first.plane(c).subspan(y * width, width);
            bytes.append(reinterpret_cast<const char*>(row.data()), row.size_bytes());
        }
    }
    CHECK(report.frames.front().data->frame_fingerprint ==
          starbench::detail::sha256_hex(bytes).substr(0, 32));

    const auto other_samples = [&](const starbench::Integration& result) {
        return std::count_if(result.report.warnings.begin(), result.report.warnings.end(),
                             [](const std::string& warning) {
                                 return warning.find("other samples") != std::string::npos;
                             });
    };
    integration.local_normalisation =
        starbench::find_local_normalisation(paths, normalisation.output_directory);
    for (const auto& data : integration.local_normalisation) {
        REQUIRE(data);
        CHECK(data->frame_fingerprint.size() == 32);
    }
    const starbench::Integration from_files = starbench::integrate_frames(paths, integration);
    CHECK(from_files.report.local_output);
    CHECK(other_samples(from_files) == 0);
    // The same frames open in the program.
    for (const std::filesystem::path& path : paths) {
        integration.io.images[path].pixels =
            std::make_shared<const Image>(starbench::load_image(path));
    }
    CHECK(other_samples(starbench::integrate_frames(paths, integration)) == 0);
    Image changed = starbench::load_image(paths[1]);
    changed.samples()[5 * width + 7] += 0.25F;
    integration.io.images[paths[1]].pixels = std::make_shared<const Image>(std::move(changed));
    CHECK(other_samples(starbench::integrate_frames(paths, integration)) == 1);
}

namespace {

/// Samples of about 0.05 to 0.6 in steps of 2^-10, and slopes of k in steps of 2^-10 and 2^-11 per
/// pixel on frames of an even size: k(x, y) v then has at most 24 significant bits, so that the
/// frames normalised by the plain formula are exact in single precision and the integration,
/// which normalises in double precision, takes the same values.
double dyadic(double value) { return std::clamp(std::round(value * 1024.0), 52.0, 614.0) / 1024.0; }

} // namespace

TEST_CASE("Integration of a region with sloped scales equals that of the frames normalised",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_exact");
    constexpr std::size_t width = 96;
    constexpr std::size_t height = 64;
    constexpr std::size_t frames = 8;
    // Frames of a field of soft stars under scales that change across them both ways, with
    // outliers in frame 3 and a trail across frame 6; and the same frames normalised by the
    // plain formula v' = k(x, y) v (offsets and bias 0, so that the spline adds nothing).
    Paths raw;
    Paths normalised;
    std::vector<std::shared_ptr<const LocalNormalisationData>> data;
    std::size_t inexact = 0;
    std::mt19937 random(5);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    for (std::size_t j = 0; j < frames; ++j) {
        const double k0 = 1.0 + static_cast<double>(j) / 16.0;
        const double sx = (static_cast<double>(j % 5) - 2.0) / 1024.0;
        const double sy = (static_cast<double>(j % 3) - 1.0) * 2.0 / 2048.0 + 1.0 / 2048.0;
        auto d = std::make_shared<LocalNormalisationData>();
        d->width = width;
        d->height = height;
        d->channels = 1;
        d->reference_identity = "exact";
        d->columns = 2;
        d->rows = 2;
        d->brightness = {k0};
        d->brightness_slope_x = {sx};
        d->brightness_slope_y = {sy};
        d->bias = {0.0};
        d->stars = {0};
        d->offsets = {std::vector<double>(4, 0.0)};
        Image frame(width, height, 1);
        Image scaled(width, height, 1);
        Noise noise(static_cast<unsigned>(j + 70));
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                double truth = 0.15;
                for (const auto& [cx, cy] :
                     {std::pair{30.0, 20.0}, std::pair{70.0, 40.0}, std::pair{55.0, 25.0}}) {
                    truth +=
                        0.3 * std::exp(-((px - cx) * (px - cx) + (py - cy) * (py - cy)) / 18.0);
                }
                const double k = (k0 + sy * (py - 32.0)) + sx * (px - 48.0);
                double v = truth / k + 0.003 * noise.next();
                if (j == 3 && uniform(random) < 0.02) {
                    v += 0.3;
                }
                if (j == 6 && std::abs(py - 0.5 * px - 8.0) < 1.5) {
                    v += 0.05;
                }
                v = dyadic(v);
                frame.plane(0)[y * width + x] = static_cast<float>(v);
                const double w = k * v;
                inexact += static_cast<double>(static_cast<float>(w)) == w ? 0U : 1U;
                scaled.plane(0)[y * width + x] = static_cast<float>(w);
            }
        }
        const std::string name = "frame_" + std::to_string(j) + ".fits";
        raw.push_back(starbench::test::save_frame(frame, directory / name));
        std::filesystem::create_directories(directory / "normalised");
        normalised.push_back(starbench::test::save_frame(scaled, directory / "normalised" / name));
        d->frame = name;
        data.push_back(d);
    }
    REQUIRE(inexact == 0);
    // An off-centre region: positions must count from the middle of the frames, not of it.
    const starbench::IntegrationRegion region{40, 12, 44, 40};
    starbench::IntegrationOptions local;
    local.weighting = starbench::IntegrationWeighting::none;
    local.region = region;
    local.local_normalisation = data;
    starbench::IntegrationOptions plain = local;
    plain.local_normalisation.clear();
    plain.output_normalisation = starbench::IntegrationNormalisation::none;
    plain.rejection_normalisation = starbench::IntegrationNormalisation::none;
    // The same samples in both runs: every rejection and every result must be the same bit for
    // bit, the tightest the arithmetic allows.
    const auto same = [&](const starbench::IntegrationOptions& with_local,
                          const starbench::IntegrationOptions& without) {
        const starbench::Integration a = starbench::integrate_frames(raw, with_local);
        const starbench::Integration b = starbench::integrate_frames(normalised, without);
        REQUIRE(a.report.local_output);
        REQUIRE(a.report.local_rejection);
        CHECK(starbench::detail::sample_hash(a.image) == starbench::detail::sample_hash(b.image));
        CHECK(starbench::detail::sample_hash(*a.low_rejection_map) ==
              starbench::detail::sample_hash(*b.low_rejection_map));
        CHECK(starbench::detail::sample_hash(*a.high_rejection_map) ==
              starbench::detail::sample_hash(*b.high_rejection_map));
        std::uint64_t rejected = 0;
        for (std::size_t j = 0; j < frames; ++j) {
            CHECK(a.report.frames[j].rejected_low == b.report.frames[j].rejected_low);
            CHECK(a.report.frames[j].rejected_high == b.report.frames[j].rejected_high);
            rejected += a.report.frames[j].rejected_low[0] + a.report.frames[j].rejected_high[0];
        }
        return std::pair{a, rejected};
    };

    SECTION("the average: the mean of the normalised frames") {
        local.rejection = starbench::IntegrationRejection::none;
        plain.rejection = starbench::IntegrationRejection::none;
        const auto [result, rejected] = same(local, plain);
        CHECK(rejected == 0);
        // The mean computed here, in frame order in double precision.
        std::vector<Image> scaled;
        for (const auto& path : normalised) {
            scaled.push_back(starbench::load_image(path));
        }
        std::size_t differing = 0;
        for (std::size_t y = 0; y < region.height; ++y) {
            for (std::size_t x = 0; x < region.width; ++x) {
                const std::size_t at = (region.y + y) * width + region.x + x;
                double sum = 0.0;
                for (const Image& frame : scaled) {
                    sum += static_cast<double>(frame.plane(0)[at]);
                }
                const auto expected = static_cast<float>(sum / static_cast<double>(frames));
                differing += result.image.plane(0)[y * region.width + x] == expected ? 0U : 1U;
            }
        }
        CHECK(differing == 0);
    }
    for (const auto method : {starbench::IntegrationRejection::sigma_clipping,
                              starbench::IntegrationRejection::averaged_sigma_clipping}) {
        DYNAMIC_SECTION("rejection " << starbench::identifier(method)) {
            local.rejection = method;
            plain.rejection = method;
            local.sigma_low = plain.sigma_low = 2.5;
            local.sigma_high = plain.sigma_high = 2.5;
            CHECK(same(local, plain).second > 100);
        }
    }
    SECTION("large-scale rejection") {
        for (starbench::IntegrationOptions* options : {&local, &plain}) {
            options->rejection = starbench::IntegrationRejection::sigma_clipping;
            options->sigma_low = 2.5;
            options->sigma_high = 2.5;
            options->large_scale_low = true;
            options->large_scale_high = true;
        }
        const auto [result, rejected] = same(local, plain);
        local.large_scale_low = false;
        local.large_scale_high = false;
        std::uint64_t pixel_only = 0;
        for (const auto& frame : starbench::integrate_frames(raw, local).report.frames) {
            pixel_only += frame.rejected_low[0] + frame.rejected_high[0];
        }
        CHECK(rejected > pixel_only);
    }
    SECTION("sensor noise clipping, against the rejection of each pixel here") {
        // The sensor model needs each sample's own frame, so the normalised frames cannot stand
        // in; each pixel is judged here as the integration judges it, with k(x, y) by the plain
        // formula as the frame's scale and its factor k(x, y) times the frame's excess.
        local.rejection = starbench::IntegrationRejection::sensor_noise_clipping;
        local.sigma_low = 3.0;
        local.sigma_high = 3.0;
        local.rejection_maps = false;
        const starbench::Integration result = starbench::integrate_frames(raw, local);
        starbench::detail::PixelRejectionSettings settings;
        settings.method = local.rejection;
        settings.sigma_low = local.sigma_low;
        settings.sigma_high = local.sigma_high;
        settings.sensor_gain = local.sensor_gain;
        settings.sensor_read_noise = local.sensor_read_noise;
        settings.sensor_scale_noise = local.sensor_scale_noise;
        settings.sensor_full_scale = local.sensor_full_scale;
        starbench::detail::PixelRejector rejector(settings);
        std::vector<Image> frames_read;
        for (const auto& path : raw) {
            frames_read.push_back(starbench::load_image(path));
        }
        std::size_t differing = 0;
        std::uint64_t rejected = 0;
        std::vector<double> samples;
        std::vector<double> weights(frames, 1.0);
        std::vector<starbench::detail::SensorSample> sensor;
        std::vector<starbench::detail::SampleFate> fates;
        std::vector<double> scratch;
        for (std::size_t y = 0; y < region.height; ++y) {
            for (std::size_t x = 0; x < region.width; ++x) {
                const std::size_t column = region.x + x;
                const std::size_t row = region.y + y;
                samples.clear();
                sensor.clear();
                for (std::size_t j = 0; j < frames; ++j) {
                    const LocalNormalisationData& d = *data[j];
                    const double k =
                        (d.brightness[0] + d.slope_y(0) * (static_cast<double>(row) + 0.5 - 32.0)) +
                        d.slope_x(0) * (static_cast<double>(column) + 0.5 - 48.0);
                    const auto v =
                        static_cast<double>(frames_read[j].plane(0)[row * width + column]);
                    samples.push_back(v * k);
                    sensor.push_back({0.0, k, 0.0, k * result.report.frames[j].sensor_excess[0]});
                }
                fates.assign(frames, starbench::detail::SampleFate::kept);
                rejector.reject(samples, fates, sensor);
                const auto kept = static_cast<std::size_t>(
                    std::count(fates.begin(), fates.end(), starbench::detail::SampleFate::kept));
                rejected += frames - kept;
                const double value =
                    kept > 0 ? starbench::detail::combine_kept(local.combination, samples, weights,
                                                               fates, scratch)
                             : starbench::detail::median_in_place(samples);
                differing +=
                    result.image.plane(0)[y * region.width + x] == static_cast<float>(value) ? 0U
                                                                                             : 1U;
            }
        }
        std::uint64_t reported = 0;
        for (const auto& frame : result.report.frames) {
            reported += frame.rejected_low[0] + frame.rejected_high[0];
        }
        CHECK(rejected > 100);
        CHECK(reported == rejected);
        CHECK(differing == 0);
    }
}

TEST_CASE("The propagated noise of a region takes the sloped scale there",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_noise");
    constexpr std::size_t width = 256;
    constexpr std::size_t height = 128;
    // Four frames of noise of 0.01 alone; k runs from 0.744 to 1.256 across them, and the
    // region is their right eighth, where it is about 1.22.
    Paths paths;
    std::vector<std::shared_ptr<const LocalNormalisationData>> data;
    for (std::size_t j = 0; j < 4; ++j) {
        Image frame(width, height, 1);
        Noise noise(static_cast<unsigned>(j + 90));
        for (float& sample : frame.plane(0)) {
            sample = static_cast<float>(0.2 + 0.01 * noise.next());
        }
        const std::string name = "frame_" + std::to_string(j) + ".fits";
        paths.push_back(starbench::test::save_frame(frame, directory / name));
        auto d = std::make_shared<LocalNormalisationData>();
        d->frame = name;
        d->width = width;
        d->height = height;
        d->channels = 1;
        d->reference_identity = "noise";
        d->columns = 1;
        d->rows = 1;
        d->brightness = {1.0};
        d->brightness_slope_x = {2e-3};
        d->brightness_slope_y = {0.0};
        d->bias = {0.0};
        d->stars = {0};
        d->offsets = {{0.0}};
        data.push_back(d);
    }
    starbench::IntegrationOptions options;
    options.rejection = starbench::IntegrationRejection::none;
    options.weighting = starbench::IntegrationWeighting::none;
    options.local_normalisation = data;
    options.region = starbench::IntegrationRegion{224, 0, 32, height};
    const starbench::Integration result = starbench::integrate_frames(paths, options);
    REQUIRE(result.report.noise.size() == 1);
    // The mean square of k over the region: k at its middle squared, plus the variance of the
    // positions of its 32 columns times the slope squared.
    const double middle = 1.0 + 2e-3 * (224.0 + 16.0 - 128.0);
    const double mean_square = middle * middle + 2e-3 * 2e-3 * (32.0 * 32.0 - 1.0) / 12.0;
    double variance = 0.0;
    double centre = 0.0;
    for (const auto& frame : result.report.frames) {
        variance += frame.noise[0] * frame.noise[0] * mean_square;
        centre += frame.noise[0] * frame.noise[0];
    }
    CHECK_THAT(result.report.noise[0], WithinRel(std::sqrt(variance) / 4.0, 1e-12));
    // What the result shows: the propagated noise within 5 % of the noise measured on it; the
    // noise at the frames' middle, where k is 1, more than 15 % below.
    UNSCOPED_INFO("propagated " << result.report.noise[0] << ", measured "
                                << result.report.measured_noise[0] << ", at the middle "
                                << std::sqrt(centre) / 4.0);
    CHECK_THAT(result.report.noise[0], WithinRel(result.report.measured_noise[0], 0.05));
    CHECK(std::sqrt(centre) / 4.0 < 0.85 * result.report.measured_noise[0]);
    // The keyword holds the same.
    const auto keyword = starbench::detail::numeric_keyword(result.image.metadata(), "NOISE00");
    REQUIRE(keyword);
    CHECK_THAT(*keyword, WithinRel(result.report.noise[0], 1e-6));
    // Both the noise and the signal scale grow with k, so the reduction stays about sqrt(4).
    CHECK_THAT(result.report.noise_reduction[0], WithinRel(2.0, 0.05));
}

TEST_CASE("Integration takes local normalisation as a choice of normalisation",
          "[local_normalisation][integration]") {
    const auto directory = starbench::test::fresh_directory("local_normalisation_choice");
    const double trail_level = 0.012;
    const GradientStack stack = gradient_stack(directory, trail_level);
    LocalNormalisationOptions normalisation;
    normalisation.scale = 128.0;
    normalisation.samples_per_scale = 4;
    normalisation.reference = NormalisationReference::best_frame;
    REQUIRE(starbench::compute_local_normalisation(stack.paths, normalisation).normalised == 8);

    starbench::IntegrationOptions global;
    global.rejection_maps = false;
    global.weighting = starbench::IntegrationWeighting::none;
    global.output_normalisation = starbench::IntegrationNormalisation::additive;
    global.rejection_normalisation = starbench::IntegrationNormalisation::additive;
    const starbench::Integration plain = starbench::integrate_frames(stack.paths, global);

    // The data, with both sides chosen by the normalisation alone: the same as the switches.
    starbench::IntegrationOptions by_switch = global;
    by_switch.local_normalisation = starbench::find_local_normalisation(stack.paths);
    const starbench::Integration switched = starbench::integrate_frames(stack.paths, by_switch);
    starbench::IntegrationOptions chosen = by_switch;
    chosen.local_rejection = false;
    chosen.local_output = false;
    chosen.output_normalisation = starbench::IntegrationNormalisation::local;
    chosen.rejection_normalisation = starbench::IntegrationNormalisation::local;
    const starbench::Integration local = starbench::integrate_frames(stack.paths, chosen);
    CHECK(local.report.local_rejection);
    CHECK(local.report.local_output);
    CHECK(starbench::detail::sample_hash(local.image) ==
          starbench::detail::sample_hash(switched.image));
    // The frames' gradients give way to the reference's flat sky; the trail is rejected.
    CHECK(background_range(local.image) < 1e-3);
    CHECK(background_range(plain.image) > 5.0 * background_range(local.image));
    CHECK(std::abs(trail_excess(local.image, stack.trail)) < 0.1 * trail_level / 8.0);
    CHECK(trail_excess(plain.image, stack.trail) > 0.5 * trail_level / 8.0);

    SECTION("for the rejection alone") {
        chosen.output_normalisation = starbench::IntegrationNormalisation::additive;
        const starbench::Integration rejection = starbench::integrate_frames(stack.paths, chosen);
        CHECK(rejection.report.local_rejection);
        CHECK_FALSE(rejection.report.local_output);
        CHECK(std::abs(trail_excess(rejection.image, stack.trail)) < 0.1 * trail_level / 8.0);
    }
    SECTION("without data: an error, or the global normalisation with the fallback") {
        chosen.local_normalisation.clear();
        CHECK_THROWS_WITH(starbench::integrate_frames(stack.paths, chosen),
                          ContainsSubstring("needs the frames' local normalisation data"));
        chosen.local_fallback = true;
        const starbench::Integration fallen = starbench::integrate_frames(stack.paths, chosen);
        CHECK_FALSE(fallen.report.local_rejection);
        CHECK_FALSE(fallen.report.local_output);
        starbench::IntegrationOptions scaled = global;
        scaled.output_normalisation = starbench::IntegrationNormalisation::additive_with_scaling;
        scaled.rejection_normalisation = starbench::IntegrationNormalisation::additive_with_scaling;
        const starbench::Integration expected = starbench::integrate_frames(stack.paths, scaled);
        CHECK(starbench::detail::sample_hash(fallen.image) ==
              starbench::detail::sample_hash(expected.image));
        REQUIRE_FALSE(fallen.report.warnings.empty());
        CHECK_THAT(fallen.report.warnings.front(),
                   ContainsSubstring("no local normalisation data"));
    }
    SECTION("no data and no local choice: nothing changes") {
        const starbench::Integration again = starbench::integrate_frames(stack.paths, global);
        CHECK(starbench::detail::sample_hash(again.image) ==
              starbench::detail::sample_hash(plain.image));
        CHECK_FALSE(plain.report.local_rejection);
        CHECK_FALSE(plain.report.local_output);
    }
}

TEST_CASE("Local normalisation protects a late destination", "[local_normalisation]") {
    const auto root = starbench::test::fresh_directory("normalisation_late");
    const auto stars = field(512, 512, 300);
    const auto reference =
        starbench::test::save_frame(render(stars, quiet_reference()), root / "reference.fits");
    const auto light =
        starbench::test::save_frame(render(stars, FrameTruth{}), root / "light.fits");
    auto options = small_options(reference);
    options.output_directory = root / "out";
    options.before_publish = [](const auto&, const auto& file) {
        starbench::test::write_file(file, "other");
    };
    const auto report = starbench::compute_local_normalisation(Paths{light}, options);
    CHECK(report.frames.front().status == NormalisationStatus::failed);
    REQUIRE(starbench::test::read_file(options.output_directory / "light.sbnorm") == "other");
}
