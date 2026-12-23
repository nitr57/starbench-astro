// SPDX-License-Identifier: GPL-3.0-or-later

// combine_frames and its pixel rejection, on synthetic frames (frame_test_support.h): the masters
// recover the true bias, dark and flat within tolerances derived from the noise, injected
// outliers are rejected and counted, and the result does not depend on the memory budget or the
// number of threads.

#include "frame_test_support.h"
#include "multiscale_reference.h"
#include "test_support.h"

#include "frames/integration_pixel.h"
#include "frames/pixel_rejection.h"

#include <starbench/calibration.h>
#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using starbench::combine_frames;
using starbench::ExecutionContext;
using starbench::FrameCombinationOptions;
using starbench::FrameNormalisation;
using starbench::FrameRejection;
using starbench::Image;
using starbench::ProcessCancelled;
using starbench::ProcessError;
using starbench::detail::PixelCombiner;
using starbench::detail::RejectionSettings;
using starbench::detail::SampleFate;
using starbench::test::SyntheticSensor;

namespace {

using Paths = std::vector<std::filesystem::path>;

// Writes frames made by make(k) for k = 0 .. count - 1 and returns their paths.
template <typename Make>
Paths write_frames(const std::filesystem::path& directory, std::size_t count, Make make) {
    Paths paths;
    for (std::size_t k = 0; k < count; ++k) {
        paths.push_back(starbench::test::save_frame(
            make(k), directory / ("frame_" + std::to_string(k) + ".fits")));
    }
    return paths;
}

std::vector<double> values_at(const std::vector<double>& plane,
                              const std::vector<std::size_t>& pixels) {
    std::vector<double> values;
    for (const std::size_t pixel : pixels) {
        values.push_back(plane[pixel]);
    }
    return values;
}

const starbench::HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

std::size_t history_count(const Image& image, const std::string& text) {
    std::size_t count = 0;
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == "HISTORY" && keyword.comment.find(text) != std::string::npos) {
            ++count;
        }
    }
    return count;
}

} // namespace

// --- Pixel rejection --------------------------------------------------------------------------

TEST_CASE("Pixel rejection methods on single pixels", "[frames][rejection]") {
    std::vector<SampleFate> fates;
    const auto combine = [&](FrameRejection method, std::vector<double> samples) {
        RejectionSettings settings;
        settings.method = method;
        PixelCombiner combiner(settings);
        fates.assign(samples.size(), SampleFate::kept);
        return combiner.combine(samples, fates);
    };
    const auto count = [&](SampleFate fate) {
        return static_cast<std::size_t>(std::count(fates.begin(), fates.end(), fate));
    };

    SECTION("none is the mean") {
        CHECK(combine(FrameRejection::none, {1.0, 2.0, 6.0}) == 3.0);
        CHECK(count(SampleFate::kept) == 3);
    }
    SECTION("min_max leaves out the extremes when a sample remains") {
        CHECK(combine(FrameRejection::min_max, {5.0, 1.0, 9.0, 4.0}) == 4.5);
        CHECK(fates[1] == SampleFate::rejected_low);
        CHECK(fates[2] == SampleFate::rejected_high);
        CHECK(combine(FrameRejection::min_max, {5.0, 1.0}) == 3.0);
        CHECK(count(SampleFate::kept) == 2);
        // Equal samples: the first is rejected low and the last high.
        CHECK(combine(FrameRejection::min_max, {2.0, 2.0, 2.0}) == 2.0);
        CHECK(fates[0] == SampleFate::rejected_low);
        CHECK(fates[1] == SampleFate::kept);
        CHECK(fates[2] == SampleFate::rejected_high);
    }
    SECTION("percentile clipping leaves out samples beyond shares of the median, once") {
        // Median 1: below 0.8 (0.2 of it) and above 1.1 (0.1 of it) are left out.
        CHECK(combine(FrameRejection::percentile_clipping, {1.0, 1.05, 1.3, 0.7, 0.75}) ==
              (1.0 + 1.05) / 2.0);
        CHECK(fates[0] == SampleFate::kept);
        CHECK(fates[1] == SampleFate::kept);
        CHECK(fates[2] == SampleFate::rejected_high);
        CHECK(fates[3] == SampleFate::rejected_low);
        CHECK(fates[4] == SampleFate::rejected_low);
        // Exactly at the limits (median 10: 8 and 11) a sample is kept.
        CHECK(combine(FrameRejection::percentile_clipping, {10.0, 11.0, 8.0}) == 29.0 / 3.0);
        CHECK(count(SampleFate::kept) == 3);
        // A negative median: the limits are shares of its magnitude, 2 below and 1 above -10.
        CHECK(combine(FrameRejection::percentile_clipping, {-10.0, -12.5, -8.5, -11.5, -9.5}) ==
              (-10.0 + -11.5 + -9.5) / 3.0);
        CHECK(fates[1] == SampleFate::rejected_low);
        CHECK(fates[2] == SampleFate::rejected_high);
        // The median of an even number of samples is the mean of the middle ones; where both
        // lie beyond the limits, every sample would go, and none does.
        CHECK(combine(FrameRejection::percentile_clipping, {1.0, 3.0}) == 2.0);
        CHECK(count(SampleFate::kept) == 2);
        CHECK(combine(FrameRejection::percentile_clipping, {1.0, 1.5, 2.5, 3.0}) == 2.0);
        CHECK(count(SampleFate::kept) == 4);
        // The mean of all of them, not their median (3).
        CHECK(combine(FrameRejection::percentile_clipping, {1.0, 2.0, 4.0, 17.0}) == 6.0);
        CHECK(count(SampleFate::kept) == 4);
        // A median of 0 between the two middle samples: every sample lies beyond it.
        CHECK(combine(FrameRejection::percentile_clipping, {-9.0, -1.0, 1.0, 5.0}) == -1.0);
        CHECK(count(SampleFate::kept) == 4);
        // A median of 0 keeps only samples equal to it.
        CHECK(combine(FrameRejection::percentile_clipping, {-2.0, 0.0, 3.0}) == 0.0);
        CHECK(count(SampleFate::rejected_low) == 1);
        CHECK(count(SampleFate::rejected_high) == 1);
        // Limits of 0 keep the median of an odd number of samples only.
        RejectionSettings zero;
        zero.method = FrameRejection::percentile_clipping;
        zero.percentile_low = 0.0;
        zero.percentile_high = 0.0;
        PixelCombiner combiner(zero);
        const std::vector<double> three{3.0, 1.0, 2.0};
        fates.assign(three.size(), SampleFate::kept);
        CHECK(combiner.combine(three, fates) == 2.0);
        CHECK(fates == std::vector<SampleFate>{SampleFate::rejected_high, SampleFate::rejected_low,
                                               SampleFate::kept});
        // integrate_frames' form of the same code leaves out every sample there.
        starbench::detail::PercentileLimits limits;
        std::vector<double> scratch;
        const std::vector<double> pair{1.0, 3.0};
        fates.assign(pair.size(), SampleFate::kept);
        starbench::detail::percentile_clipping(pair, fates, limits, scratch);
        CHECK(fates ==
              std::vector<SampleFate>{SampleFate::rejected_low, SampleFate::rejected_high});
    }
    const std::vector<double> with_outliers{1.00, 1.01, 0.99, 1.02, 0.98, 1.00,  1.01,
                                            0.99, 5.00, 1.00, -3.0, 1.00, 0.995, 1.005};
    SECTION("robust sigma clipping") {
        const double mean = combine(FrameRejection::robust_sigma_clipping, with_outliers);
        CHECK(fates[8] == SampleFate::rejected_high);
        CHECK(fates[10] == SampleFate::rejected_low);
        CHECK(count(SampleFate::kept) == 12);
        CHECK_THAT(mean, WithinAbs(1.0, 1e-12));
    }
    SECTION("sigma clipping takes the standard deviation as the spread") {
        // The two outliers widen the standard deviation so much that neither lies beyond the
        // limits (2.5 of them from the median): the classic form keeps them, the robust one
        // does not.
        CHECK_THAT(combine(FrameRejection::sigma_clipping, with_outliers), WithinAbs(1.0, 1e-12));
        CHECK(count(SampleFate::kept) == 14);
        // One outlier among 20 samples does lie beyond: it is left out, then no other.
        std::vector<double> many(20, 1.0);
        for (std::size_t i = 0; i < many.size(); ++i) {
            many[i] += 0.01 * static_cast<double>(static_cast<int>(i % 5) - 2);
        }
        many[13] = 5.0;
        const double mean = combine(FrameRejection::sigma_clipping, many);
        CHECK(fates[13] == SampleFate::rejected_high);
        CHECK(count(SampleFate::kept) == 19);
        CHECK_THAT(mean, WithinAbs(18.99 / 19.0, 1e-12));
    }
    SECTION("winsorised sigma clipping") {
        const double mean = combine(FrameRejection::winsorised_sigma_clipping, with_outliers);
        CHECK(fates[8] == SampleFate::rejected_high);
        CHECK(fates[10] == SampleFate::rejected_low);
        CHECK(count(SampleFate::kept) == 12);
        CHECK_THAT(mean, WithinAbs(1.0, 1e-12));
        // More than half of the samples equal: the spread starts from the standard deviation.
        CHECK(combine(FrameRejection::winsorised_sigma_clipping,
                      {2.0, 2.0, 2.0, 2.0, 2.0, 2.0, 2.1, 9.0}) < 2.1);
        CHECK(fates[7] == SampleFate::rejected_high);
    }
    SECTION("clipping needs three samples and never rejects all") {
        CHECK(combine(FrameRejection::sigma_clipping, {1.0, 100.0}) == 50.5);
        CHECK(combine(FrameRejection::robust_sigma_clipping, {1.0, 100.0}) == 50.5);
        CHECK(combine(FrameRejection::winsorised_sigma_clipping, {1.0, 100.0}) == 50.5);
        CHECK(combine(FrameRejection::sigma_clipping, {3.0, 3.0, 3.0, 3.0}) == 3.0);
        CHECK(count(SampleFate::kept) == 4);
        CHECK(combine(FrameRejection::robust_sigma_clipping, {3.0, 3.0, 3.0, 3.0}) == 3.0);
        CHECK(count(SampleFate::kept) == 4);
        // Limits so narrow that every sample lies beyond them: none is left out.
        RejectionSettings narrow;
        narrow.method = FrameRejection::sigma_clipping;
        narrow.sigma_low = 0.1;
        narrow.sigma_high = 0.1;
        PixelCombiner combiner(narrow);
        const std::vector<double> pair{0.0, 0.0, 1.0, 1.0};
        fates.assign(pair.size(), SampleFate::kept);
        CHECK(combiner.combine(pair, fates) == 0.5);
        CHECK(count(SampleFate::kept) == 4);
        CHECK(combine(FrameRejection::winsorised_sigma_clipping, {3.0, 3.0, 3.0, 3.0}) == 3.0);
        CHECK(count(SampleFate::kept) == 4);
    }
}

TEST_CASE("Sigma clipping keeps normally distributed samples", "[frames][rejection]") {
    // Ten frames of normally distributed samples: the classic form, with the standard deviation
    // as the spread, leaves out almost none of them (the tails beyond 3 and 4 of the spread hold
    // 0.14 %, and the standard deviation of so few samples is itself one of them); the robust
    // form, whose MAD of ten samples varies much, leaves out about 3 % and makes the mean
    // noisier. The robust form is what sigma_clipping meant before.
    std::mt19937_64 random(20261211);
    std::normal_distribution<double> normal(0.0, 1.0);
    constexpr std::size_t pixels = 20000;
    constexpr std::size_t frames = 10;
    std::vector<double> samples(frames);
    std::vector<SampleFate> fates(frames);
    const auto run = [&](FrameRejection method) {
        RejectionSettings settings;
        settings.method = method;
        PixelCombiner combiner(settings);
        std::size_t rejected = 0;
        double squares = 0.0;
        random.seed(20261211);
        for (std::size_t p = 0; p < pixels; ++p) {
            for (double& sample : samples) {
                sample = normal(random);
            }
            const double mean = combiner.combine(samples, fates);
            squares += mean * mean;
            rejected += frames - static_cast<std::size_t>(
                                     std::count(fates.begin(), fates.end(), SampleFate::kept));
        }
        return std::pair{static_cast<double>(rejected) / double{pixels * frames},
                         std::sqrt(squares / double{pixels})};
    };
    const auto [classic_share, classic_noise] = run(FrameRejection::sigma_clipping);
    const auto [robust_share, robust_noise] = run(FrameRejection::robust_sigma_clipping);
    const auto [plain_share, plain_noise] = run(FrameRejection::none);
    CHECK(plain_share == 0.0);
    CHECK(classic_share < 0.001);
    CHECK(robust_share > 0.02);
    CHECK(classic_noise < 1.01 * plain_noise);
    CHECK(robust_noise > 1.04 * plain_noise);
}

TEST_CASE("What the rejection methods cost in good samples and which keep a single hit",
          "[frames][rejection]") {
    // The shares of normally distributed samples that each method leaves out of ten frames at the
    // limits 4 and 3. The expected ones were computed apart, in NumPy, from the formulas of
    // docs/methods/pixel-rejection.md for 200000 pixels; their standard errors and those of the
    // shares of the 20000 pixels here add up to 0.00026, 0.00015 and 0.00067, and the margins are
    // five of them.
    using starbench::IntegrationRejection;
    using starbench::detail::PixelRejectionSettings;
    using starbench::detail::PixelRejector;
    constexpr std::size_t pixels = 20000;
    const auto fates_of_master = [](FrameRejection method, const std::vector<double>& samples) {
        RejectionSettings settings;
        settings.method = method;
        PixelCombiner combiner(settings);
        std::vector<SampleFate> fates(samples.size());
        (void)combiner.combine(samples, fates);
        return fates;
    };
    const auto fates_of_stack = [](IntegrationRejection method,
                                   const std::vector<double>& samples) {
        PixelRejectionSettings settings;
        settings.method = method;
        PixelRejector rejector(settings);
        std::vector<SampleFate> fates(samples.size(), SampleFate::kept);
        rejector.reject(samples, fates);
        return fates;
    };
    const auto lost = [](const std::vector<SampleFate>& fates) {
        return static_cast<std::size_t>(std::count_if(
            fates.begin(), fates.end(), [](SampleFate fate) { return fate != SampleFate::kept; }));
    };
    std::mt19937_64 random(20261223);
    std::normal_distribution<double> normal(0.0, 1.0);
    std::size_t winsorised = 0;
    std::size_t robust_winsorised = 0;
    std::size_t robust = 0;
    std::size_t different = 0;
    std::vector<double> samples(10);
    for (std::size_t p = 0; p < pixels; ++p) {
        for (double& sample : samples) {
            sample = normal(random);
        }
        winsorised +=
            lost(fates_of_stack(IntegrationRejection::winsorised_sigma_clipping, samples));
        const auto master = fates_of_master(FrameRejection::winsorised_sigma_clipping, samples);
        robust_winsorised += lost(master);
        robust += lost(fates_of_master(FrameRejection::robust_sigma_clipping, samples));
        // Integration has the robust winsorised method of Masters under a name of its own.
        different += master == fates_of_stack(
                                   IntegrationRejection::robust_winsorised_sigma_clipping, samples)
                         ? 0U
                         : 1U;
    }
    const auto share = [&](std::size_t count) {
        return static_cast<double>(count) / static_cast<double>(pixels * samples.size());
    };
    CHECK_THAT(share(winsorised), WithinAbs(0.00713, 0.0013));
    CHECK_THAT(share(robust_winsorised), WithinAbs(0.00351, 0.0008));
    CHECK_THAT(share(robust), WithinAbs(0.02983, 0.0034));
    CHECK(different == 0);

    // One hit of 50 noise widths in a pixel. It lies about sqrt(n) of the standard deviations it
    // widens itself from the median of n samples: 2.4 with 6 frames and 2.8 with 8, so sigma
    // clipping at 3 keeps every one; with 12 frames it is 3.5, and every one goes. The other
    // methods find it with 6 frames too.
    for (const std::size_t frames : {std::size_t{6}, std::size_t{8}, std::size_t{12}}) {
        CAPTURE(frames);
        constexpr std::size_t hits = 1000;
        std::size_t sigma_kept = 0;
        std::size_t others_kept = 0;
        samples.resize(frames);
        for (std::size_t p = 0; p < hits; ++p) {
            for (double& sample : samples) {
                sample = normal(random);
            }
            samples[2] += 50.0;
            const auto kept = [](const std::vector<SampleFate>& fates) {
                return fates[2] == SampleFate::kept ? 1U : 0U;
            };
            sigma_kept += kept(fates_of_master(FrameRejection::sigma_clipping, samples));
            sigma_kept += kept(fates_of_stack(IntegrationRejection::sigma_clipping, samples));
            others_kept += kept(fates_of_master(FrameRejection::robust_sigma_clipping, samples));
            others_kept +=
                kept(fates_of_master(FrameRejection::winsorised_sigma_clipping, samples));
            others_kept +=
                kept(fates_of_stack(IntegrationRejection::winsorised_sigma_clipping, samples));
        }
        CHECK(sigma_kept == (frames < 9 ? 2 * hits : 0));
        CHECK(others_kept == 0);
    }
}

TEST_CASE("Rejection identifiers and the automatic choice", "[frames]") {
    for (const auto rejection :
         {FrameRejection::automatic, FrameRejection::none, FrameRejection::min_max,
          FrameRejection::percentile_clipping, FrameRejection::sigma_clipping,
          FrameRejection::winsorised_sigma_clipping, FrameRejection::robust_sigma_clipping}) {
        CHECK(starbench::frame_rejection_from_identifier(
                  starbench::frame_rejection_identifier(rejection)) == rejection);
    }
    for (const auto normalisation :
         {FrameNormalisation::none, FrameNormalisation::multiplicative,
          FrameNormalisation::additive, FrameNormalisation::additive_with_scaling}) {
        CHECK(starbench::frame_normalisation_from_identifier(
                  starbench::frame_normalisation_identifier(normalisation)) == normalisation);
    }
    CHECK_FALSE(starbench::frame_rejection_from_identifier("Sigma_Clipping"));
    CHECK_FALSE(starbench::frame_normalisation_from_identifier(""));
    const auto automatic = [](std::size_t count) {
        return starbench::automatic_frame_rejection(count, FrameNormalisation::multiplicative);
    };
    CHECK(automatic(1) == FrameRejection::none);
    CHECK(automatic(2) == FrameRejection::none);
    CHECK(automatic(3) == FrameRejection::percentile_clipping);
    CHECK(automatic(4) == FrameRejection::percentile_clipping);
    CHECK(automatic(5) == FrameRejection::percentile_clipping);
    // Frames that are not normalised: bias and dark frames.
    for (const std::size_t count : {std::size_t{3}, std::size_t{5}}) {
        CHECK(starbench::automatic_frame_rejection(count, FrameNormalisation::none) ==
              FrameRejection::min_max);
        CHECK(starbench::automatic_frame_rejection(count, FrameNormalisation::additive) ==
              FrameRejection::percentile_clipping);
    }
    CHECK(starbench::automatic_frame_rejection(2, FrameNormalisation::none) ==
          FrameRejection::none);
    CHECK(starbench::automatic_frame_rejection(6, FrameNormalisation::none) ==
          FrameRejection::robust_sigma_clipping);
    CHECK(starbench::frame_rejection_identifier(FrameRejection::percentile_clipping) ==
          "percentile_clipping");
    CHECK(starbench::frame_rejection_identifier(FrameRejection::robust_sigma_clipping) ==
          "robust_sigma_clipping");
    CHECK(automatic(6) == FrameRejection::robust_sigma_clipping);
    CHECK(automatic(9) == FrameRejection::robust_sigma_clipping);
    CHECK(automatic(10) == FrameRejection::winsorised_sigma_clipping);
}

// --- Masters ----------------------------------------------------------------------------------

TEST_CASE("A master bias recovers the bias and rejects cosmic rays and a trail", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_master_bias");
    const SyntheticSensor sensor;
    const std::size_t width = sensor.width;
    constexpr std::size_t frame_count = 20;
    constexpr std::size_t trail_frame = 7;
    // Cosmic rays: five pixels per frame, 150 read-noise sigmas high. A satellite trail across
    // the whole width of one frame, 25 sigmas high.
    std::vector<std::vector<std::size_t>> cosmic_rays(frame_count);
    for (std::size_t k = 0; k < frame_count; ++k) {
        for (std::size_t j = 0; j < 5; ++j) {
            cosmic_rays[k].push_back((k * 977 + j * 613 + 101) % (width * sensor.height));
        }
    }
    std::vector<std::size_t> trail;
    for (std::size_t x = 0; x < width; ++x) {
        trail.push_back((5 + x * 30 / width) * width + x);
    }
    const Paths paths = write_frames(directory, frame_count, [&](std::size_t k) {
        Image frame =
            starbench::test::synthetic_frame(sensor, 0.0, 0.0, 100 + static_cast<unsigned>(k));
        for (const std::size_t pixel : cosmic_rays[k]) {
            frame.samples()[pixel] += 0.3F;
        }
        if (k == trail_frame) {
            for (const std::size_t pixel : trail) {
                frame.samples()[pixel] += 0.05F;
            }
        }
        return frame;
    });

    const auto result = combine_frames(paths);
    const auto& report = result.report;
    CHECK(report.rejection == FrameRejection::winsorised_sigma_clipping);
    CHECK(report.normalisation == FrameNormalisation::none);
    REQUIRE(report.frames.size() == frame_count);

    // The noise of the mean of 20 frames, with a margin for the rejection's loss of efficiency.
    const std::vector<double> truth = sensor.bias(0);
    const std::vector<double> master = starbench::test::plane_of(result.image);
    const double expected_noise = sensor.read_noise / std::sqrt(double{frame_count});
    CHECK(starbench::test::rms_difference(master, truth) < 1.25 * expected_noise);
    std::vector<std::size_t> hit = trail;
    for (const auto& rays : cosmic_rays) {
        hit.insert(hit.end(), rays.begin(), rays.end());
    }
    for (const std::size_t pixel : hit) {
        CAPTURE(pixel);
        CHECK(std::abs(master[pixel] - truth[pixel]) < 5.0 * expected_noise);
    }

    // Every injected outlier is rejected; few other samples are (about 0.3 % for 3 sigmas).
    std::uint64_t total_high = 0;
    std::uint64_t total_low = 0;
    for (std::size_t k = 0; k < frame_count; ++k) {
        CAPTURE(k);
        const auto& frame = report.frames[k];
        const std::size_t injected = cosmic_rays[k].size() + (k == trail_frame ? trail.size() : 0);
        CHECK(frame.rejected_high >= injected);
        CHECK(frame.rejected_high <= injected + 40);
        CHECK(frame.rejected_low <= 10);
        // The spread of a frame holds the read noise and the bias pattern.
        CHECK(frame.noise[0] > sensor.read_noise);
        CHECK(frame.noise[0] < 2.0 * sensor.read_noise);
        CHECK_THAT(frame.median[0], WithinAbs(0.0222, 0.002));
        CHECK(frame.scale[0] == 1.0);
        total_high += frame.rejected_high;
        total_low += frame.rejected_low;
    }
    CHECK(report.rejected_high[0] == total_high);
    CHECK(report.rejected_low[0] == total_low);
    CHECK(report.non_finite_samples == 0);
    CHECK(report.decoded_frames == 0);
    CHECK(report.warnings.empty());

    // Without rejection the trail stays in the mean.
    FrameCombinationOptions plain;
    plain.rejection = FrameRejection::none;
    const auto unrejected = combine_frames(paths, plain);
    CHECK(unrejected.report.rejected_high[0] == 0);
    const std::vector<double> plain_master = starbench::test::plane_of(unrejected.image);
    CHECK(starbench::test::rms_difference(values_at(plain_master, trail), values_at(truth, trail)) >
          0.002);

    // Metadata: the first frame's keywords, the number of frames and how they were combined.
    const auto* ncombine = find_keyword(result.image, "NCOMBINE");
    REQUIRE(ncombine != nullptr);
    CHECK(ncombine->value == starbench::HeaderValue{std::int64_t{20}});
    CHECK(find_keyword(result.image, "EXPTIME") != nullptr);
    CHECK(history_count(result.image, "Starbench combine_frames: mean of 20 frames") == 1);
    CHECK(history_count(result.image, "rejection winsorised_sigma_clipping (low 4, high 3)") == 1);
    CHECK(history_count(result.image, "normalisation none") == 1);
}

TEST_CASE("A master dark keeps the hot pixels", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_master_dark");
    const SyntheticSensor sensor;
    constexpr std::size_t frame_count = 15;
    constexpr double exposure = 60.0;
    const Paths paths = write_frames(directory, frame_count, [&](std::size_t k) {
        return starbench::test::synthetic_frame(sensor, exposure, 0.0,
                                                300 + static_cast<unsigned>(k));
    });
    FrameCombinationOptions options;
    options.rejection = FrameRejection::sigma_clipping;
    const auto result = combine_frames(paths, options);

    std::vector<double> truth = sensor.bias(0);
    const std::vector<double> current = sensor.dark_current(0);
    for (std::size_t i = 0; i < truth.size(); ++i) {
        truth[i] += current[i] * exposure;
    }
    const std::vector<double> master = starbench::test::plane_of(result.image);
    const double n = double{frame_count};
    const double background_sigma =
        std::sqrt(sensor.read_noise * sensor.read_noise + sensor.shot_noise * 1e-4 * exposure);
    CHECK(starbench::test::rms_difference(master, truth) < 1.25 * background_sigma / std::sqrt(n));
    const double hot_sigma =
        std::sqrt(sensor.read_noise * sensor.read_noise + sensor.shot_noise * 0.004 * exposure);
    for (const std::size_t pixel : sensor.hot_pixels()) {
        CAPTURE(pixel);
        CHECK(std::abs(master[pixel] - truth[pixel]) < 5.0 * hot_sigma / std::sqrt(n));
    }
    // Hot pixels are in every frame, so they are not rejected. Iterated clipping with the MAD of
    // 15 samples rejects about 1.7 % of Gaussian samples (by simulation), so at most 3 % here.
    CHECK(result.report.rejected_high[0] + result.report.rejected_low[0] <
          3 * frame_count * sensor.width * sensor.height / 100);
}

TEST_CASE("Percentile clipping of few bias and dark frames with a pedestal", "[frames]") {
    // Frames of a pedestal of 0.05 with read noise 0.0005 (the pedestal 100 times the noise), a
    // hot pixel 0.3 above it in every frame, and in frame 1 a cosmic-ray hit of 0.05 on another
    // pixel and one on the hot pixel. For 3 to 5 frames percentile clipping leaves both
    // hits out, keeps the hot pixel and almost every good sample, and its
    // noise is that of the plain mean, below that of min/max (by 16, 9 and 7 % in simulations
    // of 3, 4 and 5 frames).
    constexpr std::size_t width = 128;
    constexpr std::size_t height = 96;
    constexpr double pedestal = 0.05;
    constexpr double read_noise = 0.0005;
    constexpr double hot_level = 0.3;
    constexpr double ray_height = 0.05;
    constexpr std::size_t hot = 40 * width + 50;
    constexpr std::size_t ray = 70 * width + 20;
    const std::size_t frame_count = GENERATE(std::size_t{3}, std::size_t{4}, std::size_t{5});
    CAPTURE(frame_count);
    const auto directory =
        starbench::test::fresh_directory("frames_percentile_" + std::to_string(frame_count));
    std::vector<double> truth(width * height, pedestal);
    truth[hot] += hot_level;
    const Paths paths = write_frames(directory, frame_count, [&](std::size_t k) {
        std::mt19937_64 random(4000 + 10 * frame_count + k);
        std::normal_distribution<double> normal(0.0, read_noise);
        Image frame(width, height, 1);
        for (std::size_t i = 0; i < truth.size(); ++i) {
            frame.samples()[i] = static_cast<float>(truth[i] + normal(random));
        }
        if (k == 1) {
            frame.samples()[ray] += static_cast<float>(ray_height);
            frame.samples()[hot] += static_cast<float>(ray_height);
        }
        return frame;
    });
    // The noise of a master: the root mean square of its difference from the truth, without the
    // two pixels hit.
    std::vector<double> clean = truth;
    clean[hot] = std::numeric_limits<double>::quiet_NaN();
    clean[ray] = std::numeric_limits<double>::quiet_NaN();
    const auto with = [&](FrameRejection rejection) {
        FrameCombinationOptions options;
        options.rejection = rejection;
        return combine_frames(paths, options);
    };

    const auto percentile = with(FrameRejection::percentile_clipping);
    // The automatic choice for frames that are not normalised stays min/max: the pedestal of
    // these frames lies far above their noise, which a camera's offset need not.
    CHECK(with(FrameRejection::automatic).report.rejection == FrameRejection::min_max);
    const std::vector<double> master = starbench::test::plane_of(percentile.image);
    CHECK(std::abs(master[ray] - truth[ray]) < 5.0 * read_noise);
    CHECK(std::abs(master[hot] - truth[hot]) < 5.0 * read_noise);
    CHECK(percentile.report.frames[1].rejected_high >= 2);
    const std::uint64_t rejected =
        percentile.report.rejected_low[0] + percentile.report.rejected_high[0];
    CHECK(rejected <= 2 + frame_count * width * height / 1000);
    CHECK(history_count(percentile.image, "rejection percentile_clipping (low 0.2, high 0.1)") ==
          1);

    const auto plain = with(FrameRejection::none);
    const auto min_max = with(FrameRejection::min_max);
    const std::vector<double> plain_master = starbench::test::plane_of(plain.image);
    // Without rejection the hit stays in the mean.
    CHECK(plain_master[ray] - truth[ray] > 0.5 * ray_height / static_cast<double>(frame_count));
    const double percentile_noise = starbench::test::rms_difference(master, clean);
    const double plain_noise = starbench::test::rms_difference(plain_master, clean);
    const double min_max_noise =
        starbench::test::rms_difference(starbench::test::plane_of(min_max.image), clean);
    CAPTURE(percentile_noise, plain_noise, min_max_noise);
    CHECK(percentile_noise < 1.01 * plain_noise);
    const double below_min_max = frame_count == 3 ? 0.92 : frame_count == 4 ? 0.96 : 0.98;
    CHECK(percentile_noise < below_min_max * min_max_noise);
}

TEST_CASE("A master flat from flats with the bias subtracted and normalised", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_master_flat");
    SyntheticSensor sensor;
    sensor.channels = 3;
    constexpr std::size_t frame_count = 12;
    // The light changes from flat to flat, as twilight or a panel does.
    const auto light_of = [](std::size_t k) { return 0.4 + 0.02 * static_cast<double>(k); };
    const Paths paths = write_frames(directory, frame_count, [&](std::size_t k) {
        return starbench::test::synthetic_frame(sensor, 1.0, light_of(k),
                                                500 + static_cast<unsigned>(k));
    });
    const auto bias_path = starbench::test::save_frame(
        starbench::test::image_of(sensor, {sensor.bias(0), sensor.bias(1), sensor.bias(2)}),
        directory / "bias.fits");

    FrameCombinationOptions options;
    options.normalisation = FrameNormalisation::multiplicative;
    options.subtract = bias_path;
    const auto result = combine_frames(paths, options);
    const auto& report = result.report;
    CHECK(report.rejection == FrameRejection::winsorised_sigma_clipping);
    CHECK(report.normalisation == FrameNormalisation::multiplicative);

    for (std::size_t c = 0; c < 3; ++c) {
        CAPTURE(c);
        // Scale factors bring every frame to the first one's level.
        for (std::size_t k = 0; k < frame_count; ++k) {
            CHECK_THAT(report.frames[k].scale[c], WithinRel(light_of(0) / light_of(k), 0.01));
            CHECK(report.frames[k].offset[c] == 0.0);
            CHECK(report.frames[k].reference[c] == 0.0);
        }
        // The shape of the flat: relative noise of a frame about 1.6 %, of the mean of 12 below
        // 0.5 %.
        std::vector<double> master = starbench::test::plane_of(result.image, c);
        std::vector<double> truth = sensor.flat(c);
        const double master_mean =
            std::accumulate(master.begin(), master.end(), 0.0) / static_cast<double>(master.size());
        const double truth_mean =
            std::accumulate(truth.begin(), truth.end(), 0.0) / static_cast<double>(truth.size());
        for (std::size_t i = 0; i < master.size(); ++i) {
            master[i] /= master_mean;
            truth[i] /= truth_mean;
        }
        CHECK(starbench::test::rms_difference(master, truth) < 0.0065);
    }
    CHECK(history_count(result.image, "subtracted from every frame: bias.fits") == 1);
    CHECK(history_count(result.image, "normalisation multiplicative") == 1);
}

TEST_CASE("Additive normalisation brings frames to the first frame's level", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_additive");
    // Frames with the backgrounds 0.1, 0.15, 0.2, ... and noise that grows from frame to frame.
    const Paths paths = write_frames(directory, 6, [&](std::size_t k) {
        const double level = 0.1 + 0.05 * static_cast<double>(k);
        const double sigma = 0.002 * (1.0 + 0.2 * static_cast<double>(k));
        const std::vector<float> samples = starbench::test::with_noise(
            std::vector<double>(64 * 48, level), sigma, 700 + static_cast<unsigned>(k));
        Image frame(64, 48, 1);
        std::copy(samples.begin(), samples.end(), frame.samples().begin());
        return frame;
    });
    FrameCombinationOptions options;
    options.normalisation = FrameNormalisation::additive;
    const auto additive = combine_frames(paths, options);
    const double first_median = additive.report.frames[0].median[0];
    for (std::size_t k = 0; k < 6; ++k) {
        CHECK_THAT(additive.report.frames[k].offset[0] - first_median,
                   WithinAbs(0.05 * static_cast<double>(k), 0.002));
        CHECK(additive.report.frames[k].reference[0] == first_median);
        CHECK(additive.report.frames[k].scale[0] == 1.0);
    }
    CHECK_THAT(starbench::test::median_of(starbench::test::plane_of(additive.image)),
               WithinAbs(first_median, 0.001));

    options.normalisation = FrameNormalisation::additive_with_scaling;
    const auto scaled = combine_frames(paths, options);
    for (std::size_t k = 0; k < 6; ++k) {
        CHECK_THAT(scaled.report.frames[k].scale[0],
                   WithinRel(1.0 / (1.0 + 0.2 * static_cast<double>(k)), 0.06));
    }
    // The spread of the result is about that of the first frame over the square root of 6.
    std::vector<double> result = starbench::test::plane_of(scaled.image);
    const double centre = starbench::test::median_of(result);
    for (double& value : result) {
        value = std::abs(value - centre);
    }
    CHECK_THAT(1.4826 * starbench::test::median_of(result),
               WithinRel(0.002 / std::sqrt(6.0), 0.15));
}

// --- Strips and threads -----------------------------------------------------------------------

TEST_CASE("Combining frames gives the same bits for every memory budget and thread count",
          "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_identical");
    SyntheticSensor sensor;
    sensor.width = 150; // more than two tiles of 64 pixels
    sensor.height = 23;
    sensor.channels = 3;
    const Paths paths = write_frames(directory, 9, [&](std::size_t k) {
        Image frame = starbench::test::synthetic_frame(
            sensor, 30.0, 0.1 + 0.01 * static_cast<double>(k), 900 + static_cast<unsigned>(k));
        frame.samples()[(k * 1009) % frame.sample_count()] = 0.9F;
        frame.samples()[(k * 2003 + 7) % frame.sample_count()] =
            std::numeric_limits<float>::quiet_NaN();
        return frame;
    });
    const auto [rejection, normalisation] = GENERATE(table<FrameRejection, FrameNormalisation>({
        {FrameRejection::none, FrameNormalisation::none},
        {FrameRejection::min_max, FrameNormalisation::multiplicative},
        {FrameRejection::percentile_clipping, FrameNormalisation::multiplicative},
        {FrameRejection::sigma_clipping, FrameNormalisation::additive},
        {FrameRejection::winsorised_sigma_clipping, FrameNormalisation::additive_with_scaling},
    }));
    CAPTURE(starbench::frame_rejection_identifier(rejection));

    FrameCombinationOptions options;
    options.rejection = rejection;
    options.normalisation = normalisation;
    ExecutionContext single;
    single.thread_limit = 1;
    const auto reference = combine_frames(paths, options, single);
    CHECK(reference.report.strip_count == 1);
    CHECK(reference.report.non_finite_samples == 9);

    const std::size_t row_bytes = 9 * 3 * sensor.width * sizeof(float);
    for (const std::size_t budget : {std::size_t{1}, row_bytes * 5, row_bytes * 22}) {
        for (const unsigned threads : {1U, 3U, 0U}) {
            CAPTURE(budget, threads);
            options.memory_budget = budget;
            ExecutionContext context;
            context.thread_limit = threads;
            const auto result = combine_frames(paths, options, context);
            CHECK(starbench::test::identical(result.image, reference.image));
            CHECK(result.report.rejected_low == reference.report.rejected_low);
            CHECK(result.report.rejected_high == reference.report.rejected_high);
            for (std::size_t k = 0; k < 9; ++k) {
                CHECK(result.report.frames[k].rejected_high ==
                      reference.report.frames[k].rejected_high);
                CHECK(result.report.frames[k].scale == reference.report.frames[k].scale);
            }
            const std::size_t rows = std::max<std::size_t>(budget / row_bytes, 1);
            CHECK(result.report.rows_per_strip == std::min<std::size_t>(rows, sensor.height));
            CHECK(result.report.strip_count == (sensor.height + result.report.rows_per_strip - 1) /
                                                   result.report.rows_per_strip);
        }
    }
}

TEST_CASE("Samples that are not finite do not count", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_non_finite");
    const Paths paths = write_frames(directory, 3, [](std::size_t k) {
        Image frame(2, 1, 1);
        frame.at(0, 0) = 0.1F * static_cast<float>(k + 1);
        frame.at(1, 0) = k == 1 ? std::numeric_limits<float>::infinity()
                                : std::numeric_limits<float>::quiet_NaN();
        return frame;
    });
    FrameCombinationOptions options;
    options.rejection = FrameRejection::none;
    const auto result = combine_frames(paths, options);
    CHECK_THAT(result.image.at(0, 0), WithinAbs(0.2, 1e-7));
    CHECK(std::isnan(result.image.at(1, 0)));
    CHECK(result.report.non_finite_samples == 3);
}

// --- Errors, warnings and cancellation --------------------------------------------------------

TEST_CASE("Combining frames reports wrong lists and options", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_errors");
    const SyntheticSensor sensor;
    const Paths paths = write_frames(directory, 3, [&](std::size_t k) {
        return starbench::test::synthetic_frame(sensor, 10.0, 0.0, 40 + static_cast<unsigned>(k));
    });

    CHECK_THROWS_AS(combine_frames({}), ProcessError);

    SECTION("a frame of another size or channel count") {
        starbench::test::save_frame(Image(64, 47, 1), directory / "small.fits");
        starbench::test::save_frame(Image(64, 48, 3), directory / "colour.fits");
        for (const char* name : {"small.fits", "colour.fits"}) {
            Paths mixed = paths;
            mixed.push_back(directory / name);
            try {
                static_cast<void>(combine_frames(mixed));
                FAIL("no error");
            } catch (const ProcessError& error) {
                CHECK_THAT(error.what(), ContainsSubstring("differ in size"));
                CHECK_THAT(error.what(), ContainsSubstring(name));
            }
        }
    }
    SECTION("a file that cannot be read") {
        Paths missing = paths;
        missing.push_back(directory / "missing.fits");
        CHECK_THROWS_AS(combine_frames(missing), starbench::ImageIoError);
    }
    SECTION("a master to subtract of another size") {
        FrameCombinationOptions options;
        options.subtract = starbench::test::save_frame(Image(3, 3, 1), directory / "master.fits");
        CHECK_THROWS_WITH(combine_frames(paths, options), ContainsSubstring("master to subtract"));
    }
    SECTION("invalid sigmas") {
        FrameCombinationOptions options;
        options.sigma_low = 0.0;
        CHECK_THROWS_AS(combine_frames(paths, options), starbench::ParameterError);
        options.sigma_low = 3.0;
        options.sigma_high = std::numeric_limits<double>::quiet_NaN();
        CHECK_THROWS_AS(combine_frames(paths, options), starbench::ParameterError);
    }
    SECTION("frames that cannot be normalised") {
        // A frame of zeros: its median is 0 and it has no spread.
        Paths with_zero = paths;
        with_zero.push_back(starbench::test::save_frame(Image(64, 48, 1), directory / "zero.fits"));
        FrameCombinationOptions options;
        options.normalisation = FrameNormalisation::multiplicative;
        CHECK_THROWS_WITH(combine_frames(with_zero, options),
                          ContainsSubstring("needs a median above 0"));
        options.normalisation = FrameNormalisation::additive_with_scaling;
        CHECK_THROWS_WITH(combine_frames(with_zero, options),
                          ContainsSubstring("no measurable spread"));
    }
}

TEST_CASE("Combining frames warns about repeated files and other settings", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_warnings");
    const SyntheticSensor sensor;
    Paths paths = write_frames(directory, 3, [&](std::size_t k) {
        Image frame = starbench::test::synthetic_frame(sensor, k == 2 ? 30.0 : 10.0, 0.0,
                                                       50 + static_cast<unsigned>(k));
        starbench::test::set_keyword(frame, "CCD-TEMP", k == 1 ? -5.0 : -10.0);
        starbench::test::set_keyword(frame, "GAIN", 100.0);
        starbench::test::set_keyword(frame, "XBINNING", k == 1 ? 2.0 : 1.0);
        return frame;
    });
    paths.push_back(paths[0]);
    const auto result = combine_frames(paths);
    const auto& warnings = result.report.warnings;
    REQUIRE(warnings.size() == 4);
    const auto any = [&](const std::string& text) {
        return std::any_of(warnings.begin(), warnings.end(), [&](const std::string& warning) {
            return warning.find(text) != std::string::npos;
        });
    };
    CHECK(any("frame_2.fits: its exposure (30 s) differs from that of the first frame"));
    CHECK(any("frame_1.fits: its temperature (-5 degrees C)"));
    CHECK(any("frame_1.fits: its horizontal binning (2)"));
    CHECK(any("frame_0.fits: the file is in the list more than once"));
}

TEST_CASE("Combining frames can be cancelled", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_cancel");
    const SyntheticSensor sensor;
    const Paths paths = write_frames(directory, 5, [&](std::size_t k) {
        return starbench::test::synthetic_frame(sensor, 10.0, 0.0, 60 + static_cast<unsigned>(k));
    });
    std::atomic<bool> cancel{true};
    ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(combine_frames(paths, {}, context), ProcessCancelled);

    // Cancelled while the strips are combined, one row per strip.
    cancel = false;
    std::vector<double> fractions;
    context.progress = [&](double fraction) {
        fractions.push_back(fraction);
        if (fraction > 0.5) {
            cancel = true;
        }
    };
    FrameCombinationOptions options;
    options.memory_budget = 1;
    CHECK_THROWS_AS(combine_frames(paths, options, context), ProcessCancelled);
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));

    // Progress of a complete run rises to 1.
    cancel = false;
    fractions.clear();
    context.progress = [&](double fraction) { fractions.push_back(fraction); };
    static_cast<void>(combine_frames(paths, options, context));
    CHECK(std::is_sorted(fractions.begin(), fractions.end()));
    REQUIRE_FALSE(fractions.empty());
    CHECK(fractions.back() == 1.0);
}

TEST_CASE("Combining frames with non-ASCII file names", "[frames]") {
    const auto directory = starbench::test::fresh_directory("frames_unicode");
    const SyntheticSensor sensor;
    Paths paths;
    for (std::size_t k = 0; k < 3; ++k) {
        paths.push_back(starbench::test::save_frame(
            starbench::test::synthetic_frame(sensor, 1.0, 0.0, 70 + static_cast<unsigned>(k)),
            directory / std::filesystem::path(u8"Dämmerung Ω" +
                                              std::u8string(1, static_cast<char8_t>('0' + k)) +
                                              u8".fits")));
    }
    const auto result = combine_frames(paths);
    CHECK(result.report.frames.size() == 3);
    CHECK(result.report.frames[2].path == paths[2]);
}

TEST_CASE("Master flats match all four Bayer sites after subtraction", "[frame_combination]") {
    const auto dir = starbench::test::fresh_directory("flat_sites");
    const auto paths = write_frames(dir, 3, [](std::size_t k) {
        Image frame(31, 33, 1);
        frame.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), "pattern"});
        for (std::size_t y = 0; y < 33; ++y) {
            for (std::size_t x = 0; x < 31; ++x) {
                const auto site = x % 2 + 2 * (y % 2);
                frame.at(x, y, 0) = static_cast<float>(1 + (site + 1) * (1 + k * (site + 1))) / 64;
            }
        }
        return frame;
    });
    Image bias(31, 33, 1);
    std::ranges::fill(bias.samples(), 1.0F / 64);
    FrameCombinationOptions options;
    options.subtract = starbench::test::save_frame(bias, dir / "bias.fits");
    options.normalisation = FrameNormalisation::multiplicative;
    options.rejection = FrameRejection::none;
    options.memory_budget = 1;
    const auto flat = combine_frames(paths, options);
    REQUIRE(flat.report.frames[0].median.size() == 4);
    for (std::size_t y = 0; y < 33; ++y) {
        for (std::size_t x = 0; x < 31; ++x) {
            REQUIRE(flat.image.at(x, y, 0) == static_cast<float>(1 + x % 2 + 2 * (y % 2)) / 64);
        }
    }
    options.cfa_sites = false;
    CHECK(combine_frames(paths, options).report.frames[0].median.size() == 1);
}

TEST_CASE("Master flats grow coherent rejected areas into their faint edges",
          "[frame_combination]") {
    const auto dir = starbench::test::fresh_directory("flat_rejection");
    const auto paths = write_frames(dir, 5, [](std::size_t k) {
        Image frame(65, 64, 1);
        std::ranges::fill(frame.samples(), 0.5F);
        if (k == 0) {
            for (std::size_t y = 20; y < 44; ++y) {
                for (std::size_t x = 20; x < 44; ++x) {
                    frame.at(x, y, 0) = 0.9F;
                }
            }
            frame.at(44, 30, 0) = 0.51F;
        }
        return frame;
    });
    FrameCombinationOptions options;
    options.normalisation = FrameNormalisation::multiplicative;
    options.rejection = FrameRejection::percentile_clipping;
    options.percentile_high = 0.1;
    CHECK(combine_frames(paths, options).image.at(44, 30, 0) > 0.5F);
    options.large_scale_flats = true;
    options.memory_budget = 1;
    const auto flat = combine_frames(paths, options);
    CHECK(flat.image.at(44, 30, 0) == 0.5F);
    CHECK(flat.report.rejected_high[0] > 24 * 24);
}

TEST_CASE("Master overscan precedes combining and a recorded correction is checked on reuse",
          "[frames][calibration]") {
    const auto dir = starbench::test::fresh_directory("master_overscan");
    const auto paths = write_frames(dir, 3, [](std::size_t k) {
        Image raw(41, 20, 1);
        const float offset = static_cast<float>(k + 1) / 16;
        std::ranges::fill(raw.samples(), offset + 0.125F);
        for (std::size_t y = 0; y < 20; ++y) {
            raw.at(0, y) = offset;
        }
        raw.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), {}});
        return raw;
    });
    FrameCombinationOptions options;
    options.overscan = "1,0,40,20; 0,0,1,20 > 1,0,40,20";
    options.temporary_directory = dir;
    options.normalisation = FrameNormalisation::multiplicative;
    const auto master = combine_frames(paths, options);
    REQUIRE(master.image.width() == 40);
    for (const auto& frame : master.report.frames) {
        CHECK(frame.median.at(0) == 0.125);
    }
    CHECK(master.image.at(10, 10) == 0.125F);
    const auto file = starbench::test::save_frame(master.image, dir / "bias.fits");
    starbench::CalibrationOptions calibration;
    calibration.master_bias = file;
    calibration.overscan = starbench::parse_overscan(options.overscan);
    Image light(41, 20, 1);
    std::ranges::fill(light.samples(), 0.5F);
    for (std::size_t y = 0; y < 20; ++y) {
        light.at(0, y) = 0.0625F;
    }
    static_cast<void>(starbench::CalibrationMasters(calibration).calibrate(light, "light"));
    CHECK(light.width() == 40);
    CHECK(light.at(10, 10) == 0.3125F);
    calibration.overscan = starbench::parse_overscan("1,0,40,20; 0,0,1,15 > 1,0,40,20");
    CHECK_THROWS_AS(starbench::CalibrationMasters{calibration}, ProcessError);
}
