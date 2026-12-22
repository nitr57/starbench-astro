// SPDX-License-Identifier: GPL-3.0-or-later

// Large-scale rejection and the normalisation multiplicative with scaling of integrate_frames
// (starbench/integration.h).

#include "test_support.h"

#include "document/history_store.h"
#include "frames/large_scale_area.h"
#include "multiscale/plane_filters.h"
#include "multiscale/starlet.h"

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <numbers>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::ExecutionContext;
using starbench::Image;
using starbench::IntegrationOptions;

namespace {

using Paths = std::vector<std::filesystem::path>;

constexpr std::size_t side = 160;
constexpr std::size_t frame_count = 8;
constexpr double sky = 0.1;
constexpr double noise = 0.002;

/// Gaussian noise by the Box-Muller transform of a linear congruential generator, the same on
/// every platform.
class Noise {
  public:
    explicit Noise(std::uint64_t seed) : state_(seed * 2862933555777941757ULL + 3037000493ULL) {}
    double next() {
        const double u1 = (static_cast<double>(step() >> 11) + 1.0) / 9007199254740993.0;
        const double u2 = static_cast<double>(step() >> 11) / 9007199254740992.0;
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * std::numbers::pi * u2);
    }

  private:
    std::uint64_t step() {
        state_ = state_ * 6364136223846793005ULL + 1442695040888963407ULL;
        return state_;
    }
    std::uint64_t state_;
};

/// The distance of the pixel centre (x, y) from the trail, a line across the frame.
double trail_distance(std::size_t x, std::size_t y) {
    const double px = static_cast<double>(x) + 0.5;
    const double py = static_cast<double>(y) + 0.5;
    return std::abs(0.6 * px - 0.8 * py + 30.0);
}

/// The trail: a core of 5 pixels far above the noise, and a halo 2 to 6 pixels beside it at
/// one and a half noise widths, which no pixel rejection takes.
double trail(std::size_t x, std::size_t y) {
    const double d = trail_distance(x, y);
    return d <= 2.5 ? 0.05 : (d <= 6.5 ? 1.5 * noise : 0.0);
}

struct Stack {
    Paths paths;
    /// Pixels of the halo.
    std::vector<std::size_t> halo;
};

/// Eight frames of sky and noise; frame 3 has the trail, frame 5 a single hot pixel at (40, 120).
Stack stack(const std::filesystem::path& directory) {
    std::filesystem::create_directories(directory);
    Stack made;
    for (std::size_t k = 0; k < frame_count; ++k) {
        Image image(side, side, 1);
        Noise random(k + 1);
        for (std::size_t y = 0; y < side; ++y) {
            for (std::size_t x = 0; x < side; ++x) {
                double v = sky + noise * random.next();
                if (k == 3) {
                    v += trail(x, y);
                }
                if (k == 5 && x == 40 && y == 120) {
                    v = 0.9;
                }
                image.plane(0)[y * side + x] = static_cast<float>(v);
            }
        }
        made.paths.push_back(directory / ("frame_" + std::to_string(k) + ".fits"));
        starbench::save_image(image, made.paths.back());
    }
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const double d = trail_distance(x, y);
            if (d > 2.5 && d <= 6.5 && x > 8 && y > 8 && x + 8 < side && y + 8 < side) {
                made.halo.push_back(y * side + x);
            }
        }
    }
    return made;
}

IntegrationOptions plain_options() {
    IntegrationOptions options;
    options.weighting = starbench::IntegrationWeighting::none;
    options.evaluate_noise = false;
    return options;
}

/// The mean of the result over the pixels, less the sky.
double excess(const Image& image, const std::vector<std::size_t>& pixels) {
    double sum = 0.0;
    for (const std::size_t i : pixels) {
        sum += static_cast<double>(image.plane(0)[i]) - sky;
    }
    return sum / static_cast<double>(pixels.size());
}

} // namespace

TEST_CASE("Large-scale rejection takes the halo of a trail", "[integration][large_scale]") {
    const Stack frames = stack(starbench::test::fresh_directory("integration_large_scale"));
    const IntegrationOptions pixel = plain_options();
    const starbench::Integration without = starbench::integrate_frames(frames.paths, pixel);
    IntegrationOptions options = pixel;
    options.large_scale_high = true;
    const starbench::Integration with = starbench::integrate_frames(frames.paths, options);

    // The pixel rejection takes the core and leaves the halo: an eighth of it remains. The grown
    // area (4 pixels beyond the core) takes the halo too.
    const double left = excess(without.image, frames.halo);
    const double taken = excess(with.image, frames.halo);
    UNSCOPED_INFO("halo left: pixel rejection " << left << ", large-scale " << taken);
    CHECK(left > 0.6 * 1.5 * noise / frame_count);
    CHECK(std::abs(taken) < 0.25 * 1.5 * noise / frame_count);
    const auto& before = without.report.frames[3];
    const auto& after = with.report.frames[3];
    CHECK(after.rejected_high[0] > before.rejected_high[0] + frames.halo.size() / 2);
    // Nothing is grown below the centre, which was not asked for.
    CHECK(after.rejected_low[0] == before.rejected_low[0]);

    SECTION("an isolated hot pixel is not grown") {
        CHECK(with.report.frames[5].rejected_high[0] == without.report.frames[5].rejected_high[0]);
        const std::size_t at = 120 * side + 40;
        CHECK(with.high_rejection_map->plane(0)[at] == without.high_rejection_map->plane(0)[at]);
        CHECK(with.high_rejection_map->plane(0)[at + 2] ==
              without.high_rejection_map->plane(0)[at + 2]);
    }
    SECTION("the counts and the maps agree") {
        for (const starbench::Integration* run : {&without, &with}) {
            double mapped = 0.0;
            for (const float share : run->high_rejection_map->plane(0)) {
                mapped += static_cast<double>(share) * static_cast<double>(frame_count);
            }
            CHECK_THAT(mapped, WithinAbs(static_cast<double>(run->report.rejected_high[0]), 0.5));
        }
        // The map shows the grown area: every halo pixel has frame 3 rejected.
        std::size_t shown = 0;
        for (const std::size_t i : frames.halo) {
            shown += with.high_rejection_map->plane(0)[i] >= 1.0F / frame_count ? 1U : 0U;
        }
        CHECK(shown == frames.halo.size());
    }
    SECTION("the same with any threads and memory budget") {
        ExecutionContext one;
        one.thread_limit = 1;
        IntegrationOptions small = options;
        small.memory_budget = 1;
        const starbench::Integration again = starbench::integrate_frames(frames.paths, small, one);
        CHECK(again.report.strip_count == side);
        CHECK(starbench::detail::sample_hash(again.image) ==
              starbench::detail::sample_hash(with.image));
        CHECK(starbench::detail::sample_hash(*again.high_rejection_map) ==
              starbench::detail::sample_hash(*with.high_rejection_map));
        CHECK(again.report.rejected_high == with.report.rejected_high);
    }
    SECTION("low and high separately, with their own layers and growth") {
        IntegrationOptions low = pixel;
        low.large_scale_low = true;
        const starbench::Integration only_low = starbench::integrate_frames(frames.paths, low);
        CHECK(only_low.report.rejected_high == without.report.rejected_high);
        IntegrationOptions wide = options;
        wide.large_scale_high_growth = 4;
        const starbench::Integration wider = starbench::integrate_frames(frames.paths, wide);
        CHECK(wider.report.frames[3].rejected_high[0] > after.rejected_high[0]);
        bool said = false;
        for (const starbench::HeaderKeyword& keyword : with.image.metadata().keywords) {
            said = said || keyword.comment == "large-scale rejection high (layers 2, growth 2)";
        }
        CHECK(said);
        IntegrationOptions bad = options;
        bad.large_scale_high_layers = 7;
        CHECK_THROWS_AS(starbench::integrate_frames(frames.paths, bad), starbench::ParameterError);
        bad = options;
        bad.large_scale_low_growth = 9;
        CHECK_THROWS_AS(starbench::integrate_frames(frames.paths, bad), starbench::ParameterError);
    }
}

TEST_CASE("The large-scale area keeps large structures and drops small ones",
          "[integration][large_scale]") {
    const starbench::detail::PlaneSize size{.width = 64, .height = 64};
    std::vector<std::uint8_t> mask(size.count(), 0);
    // A single pixel and a block of 2 x 2: dropped. A band 4 pixels wide: kept and grown.
    mask[10 * 64 + 10] = 1;
    mask[50 * 64 + 50] = mask[50 * 64 + 51] = mask[51 * 64 + 50] = mask[51 * 64 + 51] = 1;
    for (std::size_t y = 30; y < 34; ++y) {
        for (std::size_t x = 0; x < 64; ++x) {
            mask[y * 64 + x] = 1;
        }
    }
    const std::vector<std::uint8_t> area = starbench::detail::large_scale_area(mask, size, 2, 2);
    CHECK(area[10 * 64 + 10] == 0);
    CHECK(area[50 * 64 + 50] == 0);
    for (std::size_t y = 26; y < 38; ++y) {
        CAPTURE(y);
        CHECK(area[y * 64 + 20] == 1);
    }
    CHECK(area[25 * 64 + 20] == 0);
    CHECK(area[38 * 64 + 20] == 0);
    // Without growth the band alone.
    const std::vector<std::uint8_t> bare = starbench::detail::large_scale_area(mask, size, 2, 0);
    CHECK(bare[30 * 64 + 20] == 1);
    CHECK(bare[29 * 64 + 20] == 0);
}

namespace {

/// The large-scale area by the filters for planes of floats, which define it.
std::vector<std::uint8_t> area_by_filters(const std::vector<std::uint8_t>& rejected,
                                          starbench::detail::PlaneSize size, std::size_t layers,
                                          std::size_t growth) {
    std::vector<float> plane(rejected.begin(), rejected.end());
    std::vector<float> denominators;
    for (std::size_t scale = 0; scale < layers; ++scale) {
        const auto kernel = starbench::detail::starlet_kernel(scale);
        starbench::detail::smooth_plane(plane, plane, size, kernel, {}, denominators, {});
    }
    for (float& value : plane) {
        value = value >= 0.5F ? 0.0F : 1.0F;
    }
    if (growth > 0) {
        starbench::detail::local_minimum(plane, size, growth << (layers - 1), {}, {});
    }
    std::vector<std::uint8_t> area;
    for (const float value : plane) {
        area.push_back(value == 0.0F ? 1 : 0);
    }
    return area;
}

} // namespace

TEST_CASE("The large-scale area is that of the starlet filters for every setting",
          "[integration][large_scale]") {
    using starbench::detail::PlaneSize;
    Noise random(77);
    unsigned with_both = 0;
    // Narrow and low masks, whose mirrored borders meet; widths around a word of 64 pixels; and
    // more rows than a block of the parallel loop.
    for (const PlaneSize size :
         {PlaneSize{.width = 1, .height = 1}, PlaneSize{.width = 1, .height = 70},
          PlaneSize{.width = 3, .height = 5}, PlaneSize{.width = 63, .height = 2},
          PlaneSize{.width = 64, .height = 33}, PlaneSize{.width = 65, .height = 40},
          PlaneSize{.width = 130, .height = 1}, PlaneSize{.width = 97, .height = 601}}) {
        // Empty, full, sparse and dense pixels, a dense stripe across sparse pixels, and one
        // large square in an empty mask.
        for (int kind = 0; kind < 6; ++kind) {
            std::vector<std::uint8_t> mask(size.count());
            for (std::size_t i = 0; i < mask.size(); ++i) {
                const std::size_t x = i % size.width;
                const std::size_t y = i / size.width;
                const double draw = random.next();
                const bool stripe = (x + 2 * y) % 90 < 9;
                const bool set = kind == 1 || (kind == 2 && draw > 1.5) ||
                                 (kind == 3 && draw > 0.0) ||
                                 (kind == 4 && draw > (stripe ? -0.3 : 1.8)) ||
                                 (kind == 5 && x / 20 == 1 && y / 20 == 1);
                mask[i] = set ? 1 : 0;
            }
            for (std::size_t layers = 1; layers <= 6; ++layers) {
                for (std::size_t growth = 0; growth <= 8; ++growth) {
                    CAPTURE(size.width, size.height, kind, layers, growth);
                    const std::vector<std::uint8_t> expected =
                        area_by_filters(mask, size, layers, growth);
                    const auto set = std::count(expected.begin(), expected.end(), 1);
                    with_both += set > 0 && set < std::ssize(expected) ? 1U : 0U;
                    ExecutionContext one;
                    one.thread_limit = 1;
                    CHECK(starbench::detail::large_scale_area(mask, size, layers, growth) ==
                          expected);
                    CHECK(starbench::detail::large_scale_area(mask, size, layers, growth, one) ==
                          expected);
                }
            }
        }
    }
    CHECK(with_both > 100);
}

TEST_CASE("Multiplicative normalisation with scaling multiplies by k m_0 / m_i",
          "[integration][normalisation]") {
    // Frames of one sky at gains 1, 2 and 0.5: multiplicative with scaling brings each to the
    // reference's level and spread, k = s_0 / s_i and m_0 / m_i both undoing the gain.
    const auto directory = starbench::test::fresh_directory("integration_multiplicative_scaling");
    Paths paths;
    for (const double gain : {1.0, 2.0, 0.5}) {
        Image image(64, 64, 1);
        Noise random(7);
        for (float& sample : image.plane(0)) {
            sample = static_cast<float>(gain * (sky + noise * random.next()));
        }
        paths.push_back(directory / ("gain_" + std::to_string(paths.size()) + ".fits"));
        starbench::save_image(image, paths.back());
    }
    IntegrationOptions options = plain_options();
    options.rejection = starbench::IntegrationRejection::none;
    options.output_normalisation = starbench::IntegrationNormalisation::multiplicative_with_scaling;
    options.rejection_normalisation =
        starbench::IntegrationNormalisation::multiplicative_with_scaling;
    const starbench::Integration result = starbench::integrate_frames(paths, options);
    const auto& frames = result.report.frames;
    for (std::size_t k = 0; k < 3; ++k) {
        CHECK(frames[k].output_offset[0] == 0.0);
        CHECK(frames[k].output_reference[0] == 0.0);
        CHECK(frames[k].output_scale[0] == (frames[0].scale[0] / frames[k].scale[0]) *
                                               (frames[0].location[0] / frames[k].location[0]));
    }
    // Here k and m_0 / m_i are each the inverse gain, so the samples are divided by its square.
    CHECK_THAT(frames[1].output_scale[0], WithinRel(0.25, 1e-3));
    CHECK_THAT(frames[2].output_scale[0], WithinRel(4.0, 1e-3));
    CHECK(starbench::integration_normalisation_from("multiplicative_with_scaling") ==
          starbench::IntegrationNormalisation::multiplicative_with_scaling);
    CHECK(starbench::integration_normalisation_from("local") ==
          starbench::IntegrationNormalisation::local);
}
