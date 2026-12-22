// SPDX-License-Identifier: GPL-3.0-or-later

// The rejection and combination of integrate_frames on GPU devices (frames/integration.comp,
// frames/integration_device.cpp): for every rejection, combination, normalisation and weighting
// the device's run gives the CPU's result, rejection maps, report and the spread of the kept
// samples and their number (integrate_frames_with_spread), bit for bit, on synthetic
// stacks with NaN samples, frames of zeros, one and two frames, more frames than a work group's
// tally was first sized for, more rows than a chunk holds, grey and colour, local normalisation;
// pixels beyond the device's exact range go to the CPU; devices that cannot do it exactly, or
// fail in the middle of a run (at any step of any chunk: its upload while the kernel of the one
// before runs, its kernel, the wait for it with the next chunk uploaded, its download), leave the
// work to the CPU and the report says so; the device and
// the CPU share the rows in any proportion with the same result, and a slow device takes no more
// than the row it is measured on; a run on a device can be cancelled; the chunks keep every
// buffer within the device's largest. Unless a test says otherwise,
// the device takes every row (set_device_integration_share).

#include "frame_test_support.h"
#include "test_support.h"

#include "frames/integration_device.h"
#include "frames/integration_frames.h"
#include "gpu/gpu_common.h"

#include <starbench/gpu.h>
#include <starbench/image.h>
#include <starbench/integration.h>
#include <starbench/local_normalisation.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <tuple>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::ExecutionContext;
using starbench::GpuDevice;
using starbench::Image;
using starbench::Integration;
using starbench::IntegrationCombination;
using starbench::IntegrationNormalisation;
using starbench::IntegrationOptions;
using starbench::IntegrationRejection;
using starbench::IntegrationWeighting;
using starbench::test::on_each_device;
using starbench::test::on_each_float64_way;

namespace {

using Paths = std::vector<std::filesystem::path>;

const std::vector<IntegrationRejection> all_methods{
    IntegrationRejection::none,
    IntegrationRejection::min_max,
    IntegrationRejection::percentile_clipping,
    IntegrationRejection::sigma_clipping,
    IntegrationRejection::winsorised_sigma_clipping,
    IntegrationRejection::averaged_sigma_clipping,
    IntegrationRejection::sensor_noise_clipping,
    IntegrationRejection::robust_sigma_clipping,
    IntegrationRejection::robust_winsorised_sigma_clipping,
    IntegrationRejection::linear_fit_clipping,
    IntegrationRejection::generalised_esd,
};

const std::vector<IntegrationCombination> all_combinations{
    IntegrationCombination::average,
    IntegrationCombination::median,
    IntegrationCombination::minimum,
    IntegrationCombination::maximum,
};

// A stack with outliers, equal samples and NaN samples: frames of level 0.3 plus Gaussian noise
// rounded to steps of 2^-10 (so that many samples are equal), cosmic-ray-like highs, dead lows,
// a satellite trail along row 5 of frame 3, and NaN or infinite samples here and there.
std::vector<Image> outlier_stack(std::size_t frames, std::size_t width, std::size_t height,
                                 std::size_t channels, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.0, 0.004);
    std::vector<Image> images;
    for (std::size_t k = 0; k < frames; ++k) {
        Image image(width, height, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            auto plane = image.plane(c);
            for (std::size_t y = 0; y < height; ++y) {
                for (std::size_t x = 0; x < width; ++x) {
                    double v = 0.3 + 0.05 * static_cast<double>(c) +
                               0.001 * static_cast<double>(x) + noise(random);
                    if ((x + y + k) % 3 == 0) {
                        v = std::round(v * 1024.0) / 1024.0;
                    }
                    if ((x * 7 + y * 3 + k * 5) % 41 == 0) {
                        v += 0.6;
                    }
                    if ((x * 5 + y * 11 + k) % 53 == 0) {
                        v = 0.02;
                    }
                    if (k == 3 && y == 5) {
                        v += 0.3;
                    }
                    auto sample = static_cast<float>(v);
                    if ((x * 13 + y * 7 + k * 3) % 97 == 0) {
                        sample = std::numeric_limits<float>::quiet_NaN();
                    } else if ((x * 3 + y * 17 + k * 11) % 211 == 0) {
                        sample = std::numeric_limits<float>::infinity();
                    }
                    plane[y * width + x] = sample;
                }
            }
        }
        images.push_back(std::move(image));
    }
    return images;
}

Paths save_all(const std::filesystem::path& directory, const std::vector<Image>& images) {
    std::filesystem::create_directories(directory);
    Paths paths;
    for (std::size_t k = 0; k < images.size(); ++k) {
        paths.push_back(starbench::test::save_frame(
            images[k], directory / ("frame_" + std::to_string(k) + ".fits")));
    }
    return paths;
}

IntegrationOptions plain_options(IntegrationRejection rejection) {
    IntegrationOptions options;
    options.rejection = rejection;
    options.output_normalisation = IntegrationNormalisation::none;
    options.rejection_normalisation = IntegrationNormalisation::none;
    options.weighting = IntegrationWeighting::none;
    options.range_low = false;
    options.range_high = false;
    return options;
}

// The same result, maps and report, bit for bit.
void check_same(const Integration& gpu, const Integration& cpu) {
    CHECK(starbench::test::identical(gpu.image, cpu.image));
    REQUIRE(gpu.low_rejection_map.has_value() == cpu.low_rejection_map.has_value());
    if (cpu.low_rejection_map) {
        CHECK(starbench::test::identical(*gpu.low_rejection_map, *cpu.low_rejection_map));
        CHECK(starbench::test::identical(*gpu.high_rejection_map, *cpu.high_rejection_map));
    }
    const auto& g = gpu.report;
    const auto& c = cpu.report;
    CHECK(g.rejected_low == c.rejected_low);
    CHECK(g.rejected_high == c.rejected_high);
    CHECK(g.range_low == c.range_low);
    CHECK(g.range_high == c.range_high);
    CHECK(g.all_rejected_pixels == c.all_rejected_pixels);
    CHECK(g.non_finite_samples == c.non_finite_samples);
    CHECK(g.included == c.included);
    REQUIRE(g.frames.size() == c.frames.size());
    for (std::size_t k = 0; k < c.frames.size(); ++k) {
        CHECK(g.frames[k].rejected_low == c.frames[k].rejected_low);
        CHECK(g.frames[k].rejected_high == c.frames[k].rejected_high);
        CHECK(g.frames[k].range_low == c.frames[k].range_low);
        CHECK(g.frames[k].range_high == c.frames[k].range_high);
        CHECK(g.frames[k].non_finite == c.frames[k].non_finite);
        CHECK(g.frames[k].weight == c.frames[k].weight);
    }
    // NaN where the noise could not be measured: compared by their bits.
    const auto same_bits = [](const std::vector<double>& a, const std::vector<double>& b) {
        return a.size() == b.size() &&
               std::equal(a.begin(), a.end(), b.begin(), [](double x, double y) {
                   return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
               });
    };
    CHECK(same_bits(g.location, c.location));
    CHECK(same_bits(g.scale, c.scale));
    CHECK(same_bits(g.noise, c.noise));
    CHECK(same_bits(g.measured_noise, c.measured_noise));
    CHECK(same_bits(g.noise_reduction, c.noise_reduction));
    CHECK(g.strip_count == c.strip_count);
    CHECK(g.rows_per_strip == c.rows_per_strip);
}

Integration on_cpu(const Paths& paths, const IntegrationOptions& options, unsigned threads = 0) {
    ExecutionContext context;
    context.thread_limit = threads;
    return starbench::integrate_frames(paths, options, context);
}

// Sets the device's share of the rows for the life of the object (0: the measured share, from
// nothing remembered).
class DeviceShare {
  public:
    explicit DeviceShare(double share) {
        starbench::detail::slow_device_integration(0.0);
        starbench::detail::set_device_integration_share(share);
    }
    ~DeviceShare() { starbench::detail::set_device_integration_share(0.0); }
    DeviceShare(const DeviceShare&) = delete;
    DeviceShare& operator=(const DeviceShare&) = delete;
};

// A run with the device, which takes every row unless share says otherwise (0: the measured
// share).
Integration on_device(GpuDevice& device, const Paths& paths, const IntegrationOptions& options,
                      std::size_t max_pixels = 0, unsigned threads = 0, double share = 1.0) {
    const DeviceShare forced(share);
    ExecutionContext context;
    context.thread_limit = threads;
    context.gpu.device = &device;
    context.gpu.max_tile_pixels = max_pixels;
    return starbench::integrate_frames(paths, options, context);
}

// The device combined every row.
void check_all_on_device(const Integration& result, const GpuDevice& device) {
    CHECK(result.report.device == device.info().name);
    CHECK(result.report.device_rows == result.report.region.height);
    CHECK(result.report.device_note.empty());
}

} // namespace

TEST_CASE("Every rejection and combination on the GPU gives the CPU's bits", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_methods");
    const Paths grey = save_all(directory / "grey", outlier_stack(9, 37, 29, 1, 17));
    const Paths colour = save_all(directory / "colour", outlier_stack(7, 23, 19, 3, 29));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const IntegrationRejection method : all_methods) {
            for (const IntegrationCombination combination : all_combinations) {
                CAPTURE(starbench::identifier(method), starbench::identifier(combination));
                IntegrationOptions options;
                options.rejection = method;
                options.combination = combination;
                // Sigma limits that reject in the samples of this stack.
                options.sigma_low = 2.0;
                options.sigma_high = 1.5;
                options.min_max_low = 2;
                options.percentile_low = 0.05;
                options.percentile_high = 0.02;
                options.sensor_read_noise = 3.0;
                options.sensor_gain = 2.0;
                options.sensor_scale_noise = 0.01;
                options.range_high = true;
                options.range_high_limit = 0.9;
                const Integration cpu = on_cpu(grey, options);
                const Integration gpu = on_device(device, grey, options);
                check_same(gpu, cpu);
                check_all_on_device(gpu, device);
                CHECK(gpu.report.device_cpu_pixels == 0);
                if (combination == IntegrationCombination::average ||
                    method == IntegrationRejection::winsorised_sigma_clipping) {
                    check_same(on_device(device, colour, options), on_cpu(colour, options));
                }
            }
        }
    });
}

TEST_CASE("The spread of the kept samples on the GPU gives the CPU's bits", "[integration][gpu]") {
    // integrate_frames_with_spread, which drizzle's first result uses: the standard deviation of
    // the samples each pixel keeps, their number and their mean's offset from the result, for
    // every rejection, with and without the maps, grey and colour. Without rejection they are those
    // of all the finite samples; with it the number kept and those the maps count rejected make up
    // the finite samples.
    const auto directory = starbench::test::fresh_directory("integration_gpu_spread");
    const std::vector<Image> grey_stack = outlier_stack(9, 37, 29, 1, 17);
    const std::vector<Image> colour_stack = outlier_stack(7, 23, 19, 3, 29);
    const Paths grey = save_all(directory / "grey", grey_stack);
    const Paths colour = save_all(directory / "colour", colour_stack);
    std::vector<Image> grey_frames = grey_stack;
    // Pixels 0 to 2 with no, one and two finite samples, the two the same.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (std::size_t k = 0; k < grey_frames.size(); ++k) {
        grey_frames[k].plane(0)[0] = nan;
        grey_frames[k].plane(0)[1] = k == 4 ? 0.25F : nan;
        grey_frames[k].plane(0)[2] = k == 2 || k == 6 ? 0.25F : nan;
    }
    const Paths holes = save_all(directory / "holes", grey_frames);
    {
        starbench::detail::KeptSpread kept;
        const Integration plain = starbench::detail::integrate_frames_with_spread(
            holes, plain_options(IntegrationRejection::none), kept, true);
        REQUIRE(kept.spread.width() == plain.image.width());
        REQUIRE(kept.kept.size() == kept.spread.plane(0).size());
        double worst = 0.0;
        double worst_mean = 0.0;
        std::size_t wrong = 0;
        std::size_t below_two = 0;
        for (std::size_t i = 0; i < kept.spread.plane(0).size(); ++i) {
            std::vector<double> finite;
            for (const Image& frame : grey_frames) {
                if (std::isfinite(frame.plane(0)[i])) {
                    finite.push_back(frame.plane(0)[i]);
                }
            }
            const double spread = kept.spread.plane(0)[i];
            const double offset = kept.offset.plane(0)[i];
            wrong += kept.kept_plane(0)[i] == finite.size() && std::isfinite(spread) &&
                             std::isfinite(offset)
                         ? 0U
                         : 1U;
            if (finite.size() < 2) {
                // No spread from fewer than two samples, and no offset: none, or the sample.
                ++below_two;
                wrong += spread == 0.0 && offset == 0.0 ? 0U : 1U;
                continue;
            }
            double mean = 0.0;
            for (const double v : finite) {
                mean += v / static_cast<double>(finite.size());
            }
            // The result plus the offset is the samples' mean, as near as doubles tell.
            worst_mean = std::max(
                worst_mean, std::abs(static_cast<double>(plain.image.plane(0)[i]) + offset - mean) /
                                std::max(std::abs(mean), 1e-30));
            double squares = 0.0;
            for (const double v : finite) {
                squares += (v - mean) * (v - mean);
            }
            const double expected = std::sqrt(squares / static_cast<double>(finite.size() - 1));
            if (!std::isfinite(expected)) {
                ++wrong;
            } else if (expected == 0.0) {
                wrong += spread == 0.0 ? 0U : 1U;
            } else {
                worst = std::max(worst, std::abs(spread - expected) / expected);
            }
        }
        CHECK(below_two == 2);
        CHECK(kept.offset.plane(0)[2] == 0.0F);
        CHECK(wrong == 0);
        CHECK(worst < 1e-6);
        CHECK(worst_mean < 1e-12);
    }
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // The pixels of no, one and two finite samples on the device too: the counts 0, 1 and
        // 2, without spread, as the CPU gives them, also where a rejection runs.
        for (const IntegrationRejection method :
             {IntegrationRejection::none, IntegrationRejection::sigma_clipping}) {
            CAPTURE(starbench::identifier(method));
            const IntegrationOptions options = plain_options(method);
            starbench::detail::KeptSpread cpu_spread;
            starbench::detail::KeptSpread gpu_spread;
            const Integration cpu =
                starbench::detail::integrate_frames_with_spread(holes, options, cpu_spread, true);
            const DeviceShare forced(1.0);
            ExecutionContext context;
            context.gpu.device = &device;
            const Integration gpu = starbench::detail::integrate_frames_with_spread(
                holes, options, gpu_spread, true, context);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            CHECK(starbench::test::identical(gpu_spread.spread, cpu_spread.spread));
            CHECK(gpu_spread.kept == cpu_spread.kept);
            CHECK(starbench::test::identical(gpu_spread.offset, cpu_spread.offset));
            for (std::size_t i = 0; i < 3; ++i) {
                CAPTURE(i);
                CHECK(gpu_spread.kept_plane(0)[i] == i);
                CHECK(gpu_spread.spread.plane(0)[i] == 0.0F);
                CHECK(gpu_spread.offset.plane(0)[i] == 0.0F);
            }
        }
        for (const IntegrationRejection method : all_methods) {
            for (const bool maps : {false, true}) {
                CAPTURE(starbench::identifier(method), maps);
                IntegrationOptions options;
                options.rejection = method;
                options.sigma_low = 2.0;
                options.sigma_high = 1.5;
                options.min_max_low = 2;
                options.percentile_low = 0.05;
                options.percentile_high = 0.02;
                options.sensor_read_noise = 3.0;
                options.sensor_gain = 2.0;
                options.sensor_scale_noise = 0.01;
                options.rejection_maps = maps;
                for (const bool is_grey : {true, false}) {
                    const Paths* paths = is_grey ? &grey : &colour;
                    const std::vector<Image>& stack = is_grey ? grey_stack : colour_stack;
                    starbench::detail::KeptSpread cpu_spread;
                    starbench::detail::KeptSpread gpu_spread;
                    const Integration cpu = starbench::detail::integrate_frames_with_spread(
                        *paths, options, cpu_spread, true);
                    const DeviceShare forced(1.0);
                    ExecutionContext context;
                    context.gpu.device = &device;
                    const Integration gpu = starbench::detail::integrate_frames_with_spread(
                        *paths, options, gpu_spread, true, context);
                    check_same(gpu, cpu);
                    check_all_on_device(gpu, device);
                    CHECK(starbench::test::identical(gpu_spread.spread, cpu_spread.spread));
                    CHECK(gpu_spread.kept == cpu_spread.kept);
                    CHECK(starbench::test::identical(gpu_spread.offset, cpu_spread.offset));
                    if (maps) {
                        // Kept, rejected low and high (the range rejection counted in the
                        // maps) and not finite: every frame's sample.
                        std::size_t wrong = 0;
                        const auto frames = static_cast<double>(stack.size());
                        for (std::size_t c = 0; c < cpu.image.channels(); ++c) {
                            for (std::size_t i = 0; i < cpu.image.plane(c).size(); ++i) {
                                double missing = 0.0;
                                for (const Image& frame : stack) {
                                    missing += std::isfinite(frame.plane(c)[i]) ? 0.0 : 1.0;
                                }
                                const double rejected =
                                    std::round(cpu.low_rejection_map->plane(c)[i] * frames) +
                                    std::round(cpu.high_rejection_map->plane(c)[i] * frames);
                                wrong += static_cast<double>(cpu_spread.kept_plane(c)[i]) +
                                                     rejected + missing ==
                                                 frames
                                             ? 0U
                                             : 1U;
                            }
                        }
                        CHECK(wrong == 0);
                    }
                }
            }
        }
    });
}

TEST_CASE("The spread run that leaves the frames' statistics unmeasured gives the same bits",
          "[integration]") {
    // As drizzle's first result runs it: unweighted, both normalisations given as local
    // normalisation data of one node per frame (or none at all), the noise not evaluated.
    const auto directory = starbench::test::fresh_directory("integration_spread_unmeasured");
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        const std::size_t frames = 7;
        const Paths paths = save_all(directory / std::to_string(channels),
                                     outlier_stack(frames, 31, 23, channels, 41));
        for (const bool local : {true, false}) {
            for (const IntegrationRejection method : all_methods) {
                CAPTURE(channels, local, starbench::identifier(method));
                IntegrationOptions options = plain_options(method);
                options.sigma_low = 2.0;
                options.sigma_high = 1.5;
                options.min_max_low = 2;
                options.percentile_low = 0.05;
                options.percentile_high = 0.02;
                options.sensor_read_noise = 3.0;
                options.sensor_gain = 2.0;
                options.sensor_scale_noise = 0.01;
                options.rejection_maps = true;
                options.evaluate_noise = false;
                if (local) {
                    options.rejection_normalisation = IntegrationNormalisation::local;
                    options.output_normalisation = IntegrationNormalisation::local;
                    options.local_fallback = false;
                    for (std::size_t k = 0; k < frames; ++k) {
                        auto data = std::make_shared<starbench::LocalNormalisationData>();
                        data->frame = paths[k].filename().string();
                        data->width = 31;
                        data->height = 23;
                        data->channels = channels;
                        data->reference = "a test reference";
                        data->reference_identity = "test";
                        data->columns = 1;
                        data->rows = 1;
                        for (std::size_t c = 0; c < channels; ++c) {
                            data->brightness.push_back(1.0 + 0.01 * static_cast<double>(k + c));
                            data->bias.push_back(0.002 * static_cast<double>(k));
                            data->stars.push_back(0);
                            data->offsets.push_back({0.001 * static_cast<double>(c)});
                        }
                        options.local_normalisation.push_back(std::move(data));
                    }
                }
                starbench::detail::KeptSpread measured_spread;
                starbench::detail::KeptSpread unmeasured_spread;
                const Integration measured = starbench::detail::integrate_frames_with_spread(
                    paths, options, measured_spread, true);
                const Integration unmeasured = starbench::detail::integrate_frames_with_spread(
                    paths, options, unmeasured_spread, false);
                CHECK(starbench::test::identical(unmeasured.image, measured.image));
                CHECK(starbench::test::identical(*unmeasured.low_rejection_map,
                                                 *measured.low_rejection_map));
                CHECK(starbench::test::identical(*unmeasured.high_rejection_map,
                                                 *measured.high_rejection_map));
                CHECK(starbench::test::identical(unmeasured_spread.spread, measured_spread.spread));
                CHECK(unmeasured_spread.kept == measured_spread.kept);
                CHECK(starbench::test::identical(unmeasured_spread.offset, measured_spread.offset));
                // Sensor noise clipping reads them, so they are measured for it.
                const bool left_out = method != IntegrationRejection::sensor_noise_clipping;
                CHECK((unmeasured.report.frames[1].scale[0] == 0.0) == left_out);
                CHECK(measured.report.frames[1].scale[0] > 0.0);
            }
        }
    }
}

TEST_CASE("Every normalisation and weighting on the GPU gives the CPU's bits",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_normalisation");
    const Paths paths = save_all(directory, outlier_stack(8, 31, 17, 3, 41));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const std::string_view normalisation :
             starbench::integration_normalisation_identifiers()) {
            // Local needs data; the test of local normalisation on the GPU has them.
            if (normalisation == "local") {
                continue;
            }
            for (const std::string_view weighting : {"none", "noise", "snr"}) {
                CAPTURE(normalisation, weighting);
                IntegrationOptions options;
                options.output_normalisation =
                    *starbench::integration_normalisation_from(normalisation);
                options.rejection_normalisation = options.output_normalisation;
                const auto weights = starbench::integration_weighting_from(weighting);
                REQUIRE(weights.has_value());
                options.weighting = *weights;
                options.sigma_low = 2.5;
                options.sigma_high = 2.0;
                check_same(on_device(device, paths, options), on_cpu(paths, options));
            }
        }
        // Clipping on one side only, the other normalisation for the rejection, the highest
        // weight as the reference, and a region.
        IntegrationOptions options;
        options.clip_low = false;
        options.rejection_normalisation = IntegrationNormalisation::additive;
        options.reference_highest_weight = true;
        options.region = starbench::IntegrationRegion{3, 2, 20, 11};
        check_same(on_device(device, paths, options), on_cpu(paths, options));
        options.clip_low = true;
        options.clip_high = false;
        options.rejection = IntegrationRejection::min_max;
        check_same(on_device(device, paths, options), on_cpu(paths, options));
    });
}

TEST_CASE("Small and large stacks on the GPU give the CPU's bits", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_sizes");
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // One frame, two frames.
        for (const std::size_t frames : {std::size_t{1}, std::size_t{2}}) {
            const Paths paths =
                save_all(directory / std::to_string(frames), outlier_stack(frames, 13, 7, 1, 5));
            for (const IntegrationRejection method : all_methods) {
                CAPTURE(frames, starbench::identifier(method));
                IntegrationOptions options = plain_options(method);
                // Percentile clipping at 0 rejects both samples of two that differ: the pixel
                // takes their median.
                options.percentile_low = 0.0;
                options.percentile_high = 0.0;
                options.min_max_low = 0;
                const Integration cpu = on_cpu(paths, options);
                check_same(on_device(device, paths, options), cpu);
                if (frames == 2 && method == IntegrationRejection::percentile_clipping) {
                    CHECK(cpu.report.all_rejected_pixels.front() > 0);
                }
            }
        }
        // Frames of zeros among others, and 70 frames: more than a tally for 64.
        {
            std::vector<Image> images = outlier_stack(70, 11, 9, 1, 7);
            for (const std::size_t k : {std::size_t{4}, std::size_t{9}}) {
                for (float& sample : images[k].plane(0)) {
                    sample = 0.0F;
                }
            }
            const Paths paths = save_all(directory / "many", images);
            for (const IntegrationRejection method :
                 {IntegrationRejection::winsorised_sigma_clipping, IntegrationRejection::min_max,
                  IntegrationRejection::robust_winsorised_sigma_clipping,
                  IntegrationRejection::percentile_clipping}) {
                CAPTURE(starbench::identifier(method));
                IntegrationOptions options = plain_options(method);
                options.combination = IntegrationCombination::median;
                check_same(on_device(device, paths, options), on_cpu(paths, options));
                options.range_low = true;
                options.combination = IntegrationCombination::average;
                check_same(on_device(device, paths, options), on_cpu(paths, options));
            }
        }
        // More rows than a chunk holds (two rows of 37 pixels each) and several strips, with any
        // number of threads.
        const Paths paths = save_all(directory / "rows", outlier_stack(9, 37, 29, 3, 17));
        IntegrationOptions options;
        options.memory_budget = 9 * 3 * 37 * sizeof(float) * 7;
        const Integration cpu = on_cpu(paths, options, 1);
        CHECK(cpu.report.strip_count > 1);
        for (const unsigned threads : {1U, 3U, 0U}) {
            CAPTURE(threads);
            const Integration gpu = on_device(device, paths, options, 80, threads);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            // The device and the CPU share the rows: as their speeds say (at least the row the
            // device is first measured on), and half each.
            for (const double share : {0.0, 0.5}) {
                CAPTURE(share);
                const Integration shared = on_device(device, paths, options, 80, threads, share);
                check_same(shared, cpu);
                CHECK(shared.report.device == device.info().name);
                CHECK(shared.report.device_rows >= 1);
            }
        }
    });
}

TEST_CASE("Local normalisation on the GPU gives the CPU's bits", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_local");
    const std::size_t width = 41;
    const std::size_t height = 23;
    const std::size_t channels = 3;
    const std::size_t frames = 6;
    const Paths paths = save_all(directory, outlier_stack(frames, width, height, channels, 3));
    // Data as local normalisation writes them, with offsets that vary over a grid of 4 x 3.
    std::mt19937 random(11);
    std::uniform_real_distribution<double> offset(-0.02, 0.02);
    std::uniform_real_distribution<double> brightness(0.9, 1.1);
    IntegrationOptions options;
    options.rejection = IntegrationRejection::sigma_clipping;
    options.sigma_low = 2.0;
    options.sigma_high = 2.0;
    for (std::size_t k = 0; k < frames; ++k) {
        auto data = std::make_shared<starbench::LocalNormalisationData>();
        data->frame = paths[k].filename().string();
        data->width = width;
        data->height = height;
        data->channels = channels;
        data->reference = "a test reference";
        data->reference_identity = "test";
        data->scale = 128;
        data->samples_per_scale = 4;
        data->columns = 4;
        data->rows = 3;
        for (std::size_t c = 0; c < channels; ++c) {
            data->brightness.push_back(k == 0 ? 1.0 : brightness(random));
            data->bias.push_back(k == 0 ? 0.0 : offset(random));
            data->stars.push_back(100);
            std::vector<double> nodes;
            for (std::size_t i = 0; i < 12; ++i) {
                nodes.push_back(offset(random));
            }
            data->offsets.push_back(std::move(nodes));
        }
        options.local_normalisation.push_back(std::move(data));
    }
    // The same with a brightness scale that changes across the frame by up to about 8 %, as
    // under a gradient of transparency, and one channel of each frame without a slope.
    IntegrationOptions sloped = options;
    std::uniform_real_distribution<double> slope(-2e-3, 2e-3);
    for (auto& data : sloped.local_normalisation) {
        auto tilted = std::make_shared<starbench::LocalNormalisationData>(*data);
        for (std::size_t c = 0; c < channels; ++c) {
            tilted->brightness_slope_x.push_back(c == 1 ? 0.0 : slope(random));
            tilted->brightness_slope_y.push_back(c == 1 ? 0.0 : slope(random));
        }
        data = std::move(tilted);
    }
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const bool output : {true, false}) {
            for (const bool rejection : {true, false}) {
                for (const bool tilt : {false, true}) {
                    CAPTURE(output, rejection, tilt);
                    IntegrationOptions run = tilt ? sloped : options;
                    run.local_output = output;
                    run.local_rejection = rejection;
                    for (const IntegrationRejection method :
                         {IntegrationRejection::sigma_clipping,
                          IntegrationRejection::robust_sigma_clipping,
                          IntegrationRejection::averaged_sigma_clipping,
                          IntegrationRejection::sensor_noise_clipping}) {
                        run.rejection = method;
                        const Integration gpu = on_device(device, paths, run, 100);
                        check_same(gpu, on_cpu(paths, run));
                        check_all_on_device(gpu, device);
                    }
                }
            }
        }
    });
}

TEST_CASE("Pixels beyond the GPU's exact range are computed on the CPU", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_range");
    // Sensor noise clipping with a full scale of 2^190: a signal above 2^200, where the median is
    // above 2^10, leaves the range the device computes exactly.
    std::vector<Image> images = outlier_stack(7, 17, 9, 1, 23);
    for (Image& image : images) {
        auto plane = image.plane(0);
        for (std::size_t i = 0; i < plane.size(); i += 2) {
            plane[i] *= 8192.0F;
        }
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::sensor_noise_clipping);
    options.sensor_full_scale = 0x1p190;
    options.sensor_read_noise = 0x1p180;
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const Integration gpu = on_device(device, paths, options);
        check_same(gpu, on_cpu(paths, options));
        check_all_on_device(gpu, device);
        CHECK(gpu.report.device_cpu_pixels > 0);
        CHECK(gpu.report.device_cpu_pixels < 17 * 9);
    });
}

TEST_CASE("The CPU combines where the GPU cannot do it exactly", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_refused");
    const Paths paths = save_all(directory, outlier_stack(5, 37, 11, 1, 31));
    const IntegrationOptions options;
    const Integration cpu = on_cpu(paths, options);
    CHECK(cpu.report.device.empty());
    CHECK(cpu.report.device_note.empty());

    SECTION("without 64-bit floating point") {
        const std::size_t index = starbench::test::device_under_test();
        const starbench::test::ValidationMessages validation;
        {
            starbench::GpuDeviceOptions device_options = validation.options();
            device_options.float64 = false;
            GpuDevice device = starbench::open_gpu_device(index, device_options);
            const Integration gpu = on_device(device, paths, options);
            check_same(gpu, cpu);
            CHECK(gpu.report.device.empty());
            CHECK(gpu.report.device_rows == 0);
            CHECK_THAT(gpu.report.device_note, ContainsSubstring("64-bit floating point"));
            CHECK_THAT(gpu.report.device_note, ContainsSubstring(device.info().name));
            CHECK(device.compiled_kernel_count() == 0);
        }
        validation.check_none();
    }
    SECTION("with chunks too small for one row") {
        on_each_device([&](GpuDevice& device) {
            const Integration gpu = on_device(device, paths, options, 36);
            check_same(gpu, cpu);
            CHECK(gpu.report.device.empty());
            if (device.info().float64) {
                CHECK_THAT(gpu.report.device_note, ContainsSubstring("at most 36 pixels"));
            }
        });
    }
    SECTION("with settings beyond its exact range") {
        IntegrationOptions tiny = options;
        tiny.rejection = IntegrationRejection::percentile_clipping;
        tiny.percentile_low = 1e-70;
        const Integration reference = on_cpu(paths, tiny);
        on_each_device([&](GpuDevice& device) {
            if (!device.info().float64) {
                return;
            }
            const Integration gpu = on_device(device, paths, tiny);
            check_same(gpu, reference);
            CHECK(gpu.report.device.empty());
            CHECK_THAT(gpu.report.device_note, ContainsSubstring("2^-200"));
        });
    }
}

TEST_CASE("Averaged sigma clipping on the GPU measures whole rows as the CPU does",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_averaged");
    // Rows of 1100 pixels (a row spans many work groups, three runs of 512 columns and two parts
    // of the threads), with a row of constant samples (row 2), one with an outlier on constant
    // samples (row 3) and one whose pixels mostly lack two frames (row 6, too few samples for a
    // factor).
    const std::size_t width = 1100;
    const auto stack = [&](std::size_t frames, std::size_t channels) {
        std::vector<Image> images = outlier_stack(frames, width, 13, channels, 61);
        for (std::size_t k = 0; k < frames; ++k) {
            for (std::size_t c = 0; c < channels; ++c) {
                auto plane = images[k].plane(c);
                for (std::size_t x = 0; x < width; ++x) {
                    plane[2 * width + x] = 0.25F;
                    plane[3 * width + x] = k == 1 && x == 700 ? 0.5F : 0.25F;
                    if (k < 2 && x >= 4) {
                        plane[6 * width + x] = std::numeric_limits<float>::quiet_NaN();
                    }
                }
            }
        }
        return images;
    };
    const Paths four = save_all(directory / "four", stack(4, 1));
    const Paths colour = save_all(directory / "colour", stack(9, 3));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const auto& [paths, channels] :
             {std::pair{four, std::size_t{1}}, std::pair{colour, std::size_t{3}}}) {
            CAPTURE(channels);
            IntegrationOptions options;
            options.rejection = IntegrationRejection::averaged_sigma_clipping;
            options.sigma_low = 3.0;
            options.sigma_high = 2.5;
            options.memory_budget = paths.size() * channels * width * sizeof(float) * 5;
            const Integration cpu = on_cpu(paths, options, 1);
            CHECK(cpu.report.strip_count > 1);
            CHECK(cpu.report.rejected_high[0] > 0);
            // One row a chunk, two, as many as fit; the device alone, and sharing the rows.
            for (const std::size_t max_pixels : {width, 2 * width, std::size_t{0}}) {
                for (const unsigned threads : {1U, 3U, 0U}) {
                    CAPTURE(max_pixels, threads);
                    const Integration gpu = on_device(device, paths, options, max_pixels, threads);
                    check_same(gpu, cpu);
                    check_all_on_device(gpu, device);
                    CHECK(gpu.report.device_cpu_pixels == 0);
                    for (const double share : {0.0, 0.5}) {
                        CAPTURE(share);
                        check_same(on_device(device, paths, options, max_pixels, threads, share),
                                   cpu);
                    }
                }
            }
            // A region narrower than the frames: the CPU measures the whole rows.
            options.region = starbench::IntegrationRegion{10, 1, 50, 9};
            const Integration part = on_device(device, paths, options);
            check_same(part, on_cpu(paths, options));
            CHECK(part.report.device.empty());
            CHECK_THAT(part.report.device_note, ContainsSubstring("whole rows"));
        }
    });
}

TEST_CASE("A row of averaged sigma clipping with a pixel beyond the GPU's exact range is computed "
          "on the CPU",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_averaged_range");
    // Frame 2 holds samples near 1e-36 with a spread of 1e-37, which the normalisation scales by
    // some 1e34 to the others' level; its one sample of 1e30 in row 4 becomes some 1e64, beyond
    // 2^200: the device leaves that row to the CPU, every pixel of it.
    const std::size_t width = 90;
    std::vector<Image> images = outlier_stack(6, width, 9, 1, 67);
    std::mt19937 random(5);
    std::normal_distribution<double> noise(0.0, 1e-37);
    for (float& sample : images[2].plane(0)) {
        sample = static_cast<float>(1e-36 + noise(random));
    }
    images[2].plane(0)[4 * width + 40] = 1e30F;
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::averaged_sigma_clipping);
    options.rejection_normalisation = IntegrationNormalisation::additive_with_scaling;
    const Integration cpu = on_cpu(paths, options);
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const Integration gpu = on_device(device, paths, options);
        check_same(gpu, cpu);
        check_all_on_device(gpu, device);
        CHECK(gpu.report.device_cpu_pixels == width);
    });
}

TEST_CASE("The winsorisation cutoff and the maps of range rejection on the GPU give the CPU's "
          "bits",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_cutoff");
    const Paths paths = save_all(directory, outlier_stack(11, 29, 13, 1, 43));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const double cutoff : {0.0, 1.0, 2.5, 5.0}) {
            for (const bool map_range : {true, false}) {
                CAPTURE(cutoff, map_range);
                IntegrationOptions options;
                options.rejection = IntegrationRejection::winsorised_sigma_clipping;
                options.sigma_low = 2.0;
                options.sigma_high = 1.5;
                options.winsorisation_cutoff = cutoff;
                options.map_range_rejection = map_range;
                options.range_high = true;
                options.range_high_limit = 0.9;
                const Integration cpu = on_cpu(paths, options);
                const Integration gpu = on_device(device, paths, options);
                check_same(gpu, cpu);
                check_all_on_device(gpu, device);
            }
        }
    });
}

TEST_CASE("The CPU takes over from a GPU that fails in a run", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_failure");
    const Paths paths = save_all(directory, outlier_stack(6, 29, 21, 3, 13));
    IntegrationOptions options;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    const Integration cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // Chunks of two rows: the strips of two rows of the half buffers take three channels,
        // one chunk each; the seventh run fails, in the third strip.
        starbench::detail::fail_device_integration_run(7);
        const Integration gpu = on_device(device, paths, options, 58);
        starbench::detail::fail_device_integration_run(0);
        check_same(gpu, cpu);
        CHECK(gpu.report.device == device.info().name);
        CHECK(gpu.report.device_rows > 0);
        CHECK(gpu.report.device_rows < 21);
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
        CHECK_THAT(gpu.report.device_note, ContainsSubstring("the CPU combined the rows from"));
        // Failing while the CPU combines the other rows of the strip.
        starbench::detail::fail_device_integration_run(2);
        const Integration shared = on_device(device, paths, options, 58, 0, 0.5);
        starbench::detail::fail_device_integration_run(0);
        check_same(shared, cpu);
        CHECK_THAT(shared.report.device_note, ContainsSubstring("failed"));
    });
}

TEST_CASE("The CPU takes over from a GPU that fails at any step of a chunk", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_failure_steps");
    const Paths paths = save_all(directory, outlier_stack(6, 29, 21, 3, 31));
    IntegrationOptions options;
    options.rejection = IntegrationRejection::winsorised_sigma_clipping;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    const Integration cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    using starbench::detail::DeviceIntegrationStep;
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // Chunks of one row: the device's rows of a strip pass through it in several chunks, one
        // uploaded while the kernel combines the one before.
        // Two sets of chunk buffers where the host writes the device's memory directly, and one.
        for (const bool one : {false, true}) {
            starbench::detail::one_device_chunk_set(one);
            for (const DeviceIntegrationStep step :
                 {DeviceIntegrationStep::upload, DeviceIntegrationStep::kernel,
                  DeviceIntegrationStep::wait, DeviceIntegrationStep::download}) {
                for (const std::size_t chunk : {std::size_t{1}, std::size_t{2}, std::size_t{5}}) {
                    for (const double share : {1.0, 0.5}) {
                        CAPTURE(one, static_cast<int>(step), chunk, share);
                        starbench::detail::fail_device_integration(chunk, step);
                        const Integration gpu = on_device(device, paths, options, 29, 0, share);
                        starbench::detail::fail_device_integration(0, step);
                        check_same(gpu, cpu);
                        CHECK(gpu.report.device_rows < 21);
                        CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
                    }
                }
            }
            starbench::detail::one_device_chunk_set(false);
        }
        // The device works again afterwards.
        check_same(on_device(device, paths, options, 29), cpu);
    });
}

TEST_CASE("The CPU combines where the GPU has too little memory free", "[integration][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    using starbench::detail::fix_gpu_memory_allowance;
    using starbench::detail::gpu_memory_allowance;
    const auto directory = starbench::test::fresh_directory("integration_gpu_memory");
    const Paths paths = save_all(directory, outlier_stack(6, 29, 21, 3, 37));
    const IntegrationOptions options;
    const Integration cpu = on_cpu(paths, options);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const std::uint64_t memory = device.info().device_local_memory;
        // Nothing free when the run decides: the CPU combines every row, and the report says
        // what was free.
        fix_gpu_memory_allowance(device, gpu_memory_allowance(memory, 0));
        const Integration full = on_device(device, paths, options);
        fix_gpu_memory_allowance(device, std::nullopt);
        check_same(full, cpu);
        CHECK(full.report.device_rows == 0);
        CHECK_THAT(full.report.device_note,
                   ContainsSubstring("ran on the CPU: the GPU device " + device.info().name +
                                     " had 0 bytes of memory free, of which a process may take "
                                     "0 bytes, and allows buffers of at most"));
        CHECK_THAT(full.report.device_note, ContainsSubstring("too little for one row of 29 "
                                                              "pixels of the 6 frames."));
        // Room for one row and its constants (a few kilobytes): chunks of a row or two, the
        // CPU's bits.
        fix_gpu_memory_allowance(
            device, starbench::detail::GpuMemoryAllowance{
                        .bytes = 16 * 1024, .device_memory = memory, .free = std::nullopt});
        const Integration narrow = on_device(device, paths, options);
        fix_gpu_memory_allowance(device, std::nullopt);
        check_same(narrow, cpu);
        CHECK(narrow.report.device_rows == 21);
        // Enough free when it decides, but the driver refuses the buffers afterwards.
        fix_gpu_memory_allowance(device, gpu_memory_allowance(memory, std::uint64_t{64} << 30U));
        fail_gpu_buffer_allocations(device, true);
        const Integration refused = on_device(device, paths, options);
        fail_gpu_buffer_allocations(device, false);
        fix_gpu_memory_allowance(device, std::nullopt);
        check_same(refused, cpu);
        CHECK(refused.report.device_rows == 0);
        CHECK_THAT(refused.report.device_note, ContainsSubstring("ran on the CPU"));
        CHECK_THAT(refused.report.device_note,
                   ContainsSubstring("not enough free memory for a buffer"));
        // The device works on afterwards.
        check_all_on_device(on_device(device, paths, options), device);
    });
}

TEST_CASE("A device's chunks keep every buffer within the largest the device allows",
          "[integration]") {
    // The planner without a device: three frames of rows of 4096 pixels on a device that allows
    // buffers of 128 MiB and memory without limit. With the spread the results have six planes
    // (the value, the two maps, the spread, the number kept and their mean's offset), more than
    // the three of the samples: the results decide the rows, 1365, where three planes would
    // allow 2730.
    const IntegrationOptions options = plain_options(IntegrationRejection::sigma_clipping);
    starbench::GpuDeviceInfo device;
    device.name = "a planned device";
    device.float64 = true;
    device.max_buffer_size = std::uint64_t{128} << 20U;
    const starbench::detail::GpuMemoryAllowance allowance{.bytes = std::uint64_t{64} << 30U,
                                                          .device_memory = std::uint64_t{64} << 30U,
                                                          .free = std::nullopt};
    starbench::detail::DeviceIntegrationRun run;
    run.options = &options;
    run.channels = 1;
    run.width = 4096;
    for (const bool spread : {false, true}) {
        for (const std::size_t frames : {std::size_t{2}, std::size_t{3}, std::size_t{5}}) {
            CAPTURE(spread, frames);
            run.spread = spread;
            run.frames = frames;
            const starbench::detail::DeviceIntegrationBuffers buffers =
                starbench::detail::device_integration_buffers(device, allowance, run, 0);
            CHECK(buffers.rows > 0);
            CHECK(buffers.samples <= device.max_buffer_size);
            CHECK(buffers.coefficients <= device.max_buffer_size);
            CHECK(buffers.results <= device.max_buffer_size);
            CHECK(buffers.counters <= device.max_buffer_size);
        }
    }
    run.frames = 3;
    run.spread = true;
    CHECK(starbench::detail::device_integration_buffers(device, allowance, run, 0).rows == 1365);
    run.spread = false;
    CHECK(starbench::detail::device_integration_buffers(device, allowance, run, 0).rows == 2730);
    // Buffers of four rows of words: the samples of three frames fit, six planes of results do
    // not, so the device is refused that run, and given the one without the spread.
    device.max_buffer_size = 4 * 4 * 4096;
    CHECK_FALSE(starbench::detail::device_integration_refusal(device, allowance, run, 0));
    run.spread = true;
    const std::optional<std::string> refusal =
        starbench::detail::device_integration_refusal(device, allowance, run, 0);
    REQUIRE(refusal);
    CHECK_THAT(*refusal, ContainsSubstring("too little for one row of 4096 pixels"));
}

TEST_CASE("A device's chunks with all their buffers fit the memory the planner allows",
          "[integration]") {
    // The sum of every buffer the device makes for a run (each set's samples and coefficients,
    // the results, counters, row factors and constants; a buffer without contents still a
    // word) against the memory the planner gives a row: with exactly that sum a row fits, with
    // a word less none does. Three frames of rows of 4096 pixels, with and without the spread,
    // local normalisation and the row factors of averaged sigma clipping, one set of chunks and
    // two; and 100 frames with large-scale rejection, whose marks need more room than the planes
    // of the results.
    starbench::GpuDeviceInfo device;
    device.name = "a planned device";
    device.float64 = true;
    device.max_buffer_size = std::uint64_t{1} << 30U;
    const starbench::detail::GpuMemoryAllowance ample{.bytes = std::uint64_t{64} << 30U,
                                                      .device_memory = std::uint64_t{64} << 30U,
                                                      .free = std::nullopt};
    const std::vector<starbench::detail::BSplineSurface::Taps> taps(4096);
    for (const IntegrationRejection method :
         {IntegrationRejection::sigma_clipping, IntegrationRejection::averaged_sigma_clipping}) {
        const IntegrationOptions options = plain_options(method);
        for (const bool spread : {false, true}) {
            for (const auto& [local, large_scale] :
                 {std::pair{false, false}, std::pair{true, false}, std::pair{false, true}}) {
                for (const std::size_t sets : {std::size_t{1}, std::size_t{2}}) {
                    CAPTURE(starbench::identifier(method), spread, local, large_scale, sets);
                    starbench::detail::DeviceIntegrationRun run;
                    run.options = &options;
                    run.frames = large_scale ? 100 : 3;
                    run.channels = 1;
                    run.width = 4096;
                    run.spread = spread;
                    run.large_scale = large_scale;
                    if (local) {
                        run.column_taps = taps;
                        run.row_length = 16;
                    }
                    // One row.
                    const starbench::detail::DeviceIntegrationBuffers one_row =
                        starbench::detail::device_integration_buffers(device, ample, run, 4096,
                                                                      sets);
                    REQUIRE(one_row.rows == 1);
                    if (large_scale) {
                        // A bit per sample and side: 128 words for a row of a frame's mask.
                        CHECK(one_row.samples == std::uint64_t{4} * 100 * (4096 + 2 * 128));
                        CHECK(one_row.results == std::uint64_t{4} * 100 * 2 * 128);
                    }
                    starbench::detail::GpuMemoryAllowance exact = ample;
                    exact.bytes = one_row.total();
                    const auto fitting =
                        starbench::detail::device_integration_buffers(device, exact, run, 0, sets);
                    CHECK(fitting.rows == 1);
                    CHECK(fitting.total() == one_row.total());
                    exact.bytes -= 4;
                    CHECK(starbench::detail::device_integration_buffers(device, exact, run, 0, sets)
                              .rows == 0);
                    if (sets == 1) {
                        CHECK(starbench::detail::device_integration_memory(device, run, 0).least ==
                              one_row.total());
                    }
                }
            }
        }
    }
}

namespace {

// What the device's ledger held at each progress report of a run, in their order.
class ReservedAtProgress {
  public:
    explicit ReservedAtProgress(const GpuDevice& device) : device_(device) {}

    [[nodiscard]] std::function<void(double)> reporter() {
        return [this](double) {
            const std::lock_guard lock(mutex_);
            seen_.push_back(starbench::detail::gpu_memory_reserved(device_).first);
        };
    }

    // Whether some report saw memory reserved.
    [[nodiscard]] bool any_held() const {
        return std::any_of(seen_.begin(), seen_.end(), [](std::uint64_t b) { return b > 0; });
    }

    // The reports after the last that saw memory reserved, all of which saw none.
    [[nodiscard]] std::size_t free_after_last_held() const {
        const auto last = std::find_if(seen_.rbegin(), seen_.rend(),
                                       [](std::uint64_t bytes) { return bytes > 0; });
        return static_cast<std::size_t>(last - seen_.rbegin());
    }

    [[nodiscard]] std::size_t reports() const { return seen_.size(); }

  private:
    const GpuDevice& device_;
    std::mutex mutex_;
    std::vector<std::uint64_t> seen_;
};

} // namespace

TEST_CASE("A run that leaves the GPU gives up its memory reservation then", "[integration][gpu]") {
    using starbench::detail::fail_gpu_buffer_allocations;
    const auto directory = starbench::test::fresh_directory("integration_gpu_leaves");
    const Paths paths = save_all(directory, outlier_stack(6, 29, 21, 3, 13));
    IntegrationOptions options;
    options.memory_budget = 6 * 3 * 29 * sizeof(float) * 4;
    const Integration cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const auto run = [&](ReservedAtProgress& watch) {
            const DeviceShare forced(1.0);
            ExecutionContext context;
            context.gpu.device = &device;
            context.gpu.max_tile_pixels = 58;
            context.progress = watch.reporter();
            return starbench::integrate_frames(paths, options, context);
        };
        // The device fails in the third strip: the strips after it, which the CPU combines,
        // run with the memory free for other runs.
        {
            ReservedAtProgress watch(device);
            starbench::detail::fail_device_integration_run(7);
            const Integration gpu = run(watch);
            starbench::detail::fail_device_integration_run(0);
            check_same(gpu, cpu);
            CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
            CHECK(watch.any_held());
            CHECK(watch.free_after_last_held() >= 3);
        }
        // The device's buffers are refused when the run sets it up: none of the run holds the
        // memory.
        {
            ReservedAtProgress watch(device);
            fail_gpu_buffer_allocations(device, true);
            const Integration refused = run(watch);
            fail_gpu_buffer_allocations(device, false);
            check_same(refused, cpu);
            CHECK(refused.report.device_rows == 0);
            CHECK(watch.reports() > 3);
            CHECK_FALSE(watch.any_held());
        }
        CHECK(starbench::detail::gpu_memory_reserved(device) ==
              std::pair<std::uint64_t, std::size_t>{0, 0});
    });
}

TEST_CASE("Any share of the rows between the GPU and the threads gives the CPU's bits",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_share");
    const Paths grey = save_all(directory / "grey", outlier_stack(12, 45, 31, 1, 43));
    const Paths colour = save_all(directory / "colour", outlier_stack(7, 33, 27, 3, 47));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const auto& [paths, frames, width, channels] :
             {std::tuple{grey, std::size_t{12}, std::size_t{45}, std::size_t{1}},
              std::tuple{colour, std::size_t{7}, std::size_t{33}, std::size_t{3}}}) {
            CAPTURE(channels);
            IntegrationOptions options;
            options.rejection = IntegrationRejection::robust_winsorised_sigma_clipping;
            // One strip, and many.
            for (const std::size_t budget_rows : {std::size_t{64}, std::size_t{3}}) {
                CAPTURE(budget_rows);
                options.memory_budget = frames * channels * width * sizeof(float) * budget_rows;
                const Integration cpu = on_cpu(paths, options, 1);
                for (const unsigned threads : {2U, 0U}) {
                    for (const double share : {0.0, 0.1, 0.3, 0.7, 0.9, 1.0}) {
                        CAPTURE(threads, share);
                        check_same(on_device(device, paths, options, 3 * width, threads, share),
                                   cpu);
                    }
                    // A second measured run, which starts from the speeds of the first.
                    const DeviceShare measured(0.0);
                    ExecutionContext context;
                    context.thread_limit = threads;
                    context.gpu.device = &device;
                    context.gpu.max_tile_pixels = 3 * width;
                    check_same(starbench::integrate_frames(paths, options, context), cpu);
                    check_same(starbench::integrate_frames(paths, options, context), cpu);
                }
            }
        }
    });
}

TEST_CASE("A slow GPU does not hold up integrate_frames", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_slow");
    const Paths paths = save_all(directory, outlier_stack(8, 31, 40, 3, 53));
    IntegrationOptions options;
    options.memory_budget = 8 * 3 * 31 * sizeof(float) * 8;
    const Integration cpu = on_cpu(paths, options);
    REQUIRE(cpu.report.strip_count > 3);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // A tenth of a second more per row of each channel: the device combines the row it is
        // measured on, and the threads all the others, in every strip.
        const DeviceShare measured(0.0);
        starbench::detail::slow_device_integration(0.1);
        ExecutionContext context;
        context.gpu.device = &device;
        const Integration slow = starbench::integrate_frames(paths, options, context);
        check_same(slow, cpu);
        CHECK(slow.report.device_rows <= 1);
        // The next run starts from the speeds remembered: the device takes nothing, which the
        // report says.
        const Integration again = starbench::integrate_frames(paths, options, context);
        starbench::detail::slow_device_integration(0.0);
        check_same(again, cpu);
        CHECK(again.report.device_rows == 0);
        CHECK(again.report.device.empty());
        CHECK_THAT(again.report.device_note, ContainsSubstring("would not have made it faster"));
    });
}

TEST_CASE("A run on the GPU can be cancelled", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_cancel");
    const Paths paths = save_all(directory, outlier_stack(6, 29, 21, 1, 19));
    IntegrationOptions options;
    options.memory_budget = 6 * 29 * sizeof(float) * 4;
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const DeviceShare forced(1.0);
        std::atomic<bool> cancel{true};
        ExecutionContext context;
        context.cancel = &cancel;
        context.gpu.device = &device;
        CHECK_THROWS_AS(starbench::integrate_frames(paths, options, context),
                        starbench::ProcessCancelled);
        // Cancelled while the device combines.
        cancel = false;
        int calls = 0;
        context.gpu.max_tile_pixels = 29;
        context.progress = [&](double fraction) {
            if (fraction > 0.5 && ++calls == 2) {
                cancel = true;
            }
        };
        CHECK_THROWS_AS(starbench::integrate_frames(paths, options, context),
                        starbench::ProcessCancelled);
        CHECK(cancel);
        // The device is usable after it.
        cancel = false;
        context.progress = nullptr;
        check_same(starbench::integrate_frames(paths, options, context), on_cpu(paths, options));
    });
}

TEST_CASE("Sensor noise clipping on the GPU gives the CPU's bits", "[integration][gpu]") {
    // Frames of several cells (a measured background and excess) whose brightness, sky and noise
    // differ, so that every sample has a spread of its own, with every normalisation that
    // scales or shifts them.
    const auto directory = starbench::test::fresh_directory("integration_gpu_sensor");
    std::mt19937 random(5);
    std::normal_distribution<double> noise(0.0, 1.0);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::vector<Image> images;
    for (std::size_t k = 0; k < 11; ++k) {
        const double brightness = 0.6 + 0.5 * unit(random);
        const double sky = 0.02 + 0.03 * unit(random);
        const double read = 0.0005 + 0.001 * unit(random);
        Image image(150, 70, 2);
        for (std::size_t c = 0; c < 2; ++c) {
            auto plane = image.plane(c);
            for (std::size_t y = 0; y < 70; ++y) {
                for (std::size_t x = 0; x < 150; ++x) {
                    const double dx = static_cast<double>(x % 30) - 15.0;
                    const double dy = static_cast<double>(y % 35) - 17.0;
                    const double star = 0.4 * std::exp(-(dx * dx + dy * dy) / 6.0);
                    double v = sky * (1.0 + 0.002 * static_cast<double>(x)) + brightness * star;
                    v += std::sqrt(read * read + v / 3000.0) * noise(random);
                    if (unit(random) < 0.004) {
                        v += 0.5 * unit(random);
                    }
                    plane[y * 150 + x] = static_cast<float>(v);
                }
            }
        }
        images.push_back(std::move(image));
    }
    const Paths paths = save_all(directory, images);
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const std::string_view normalisation :
             starbench::integration_normalisation_identifiers()) {
            if (normalisation == "local") {
                continue;
            }
            CAPTURE(normalisation);
            IntegrationOptions options;
            options.rejection = IntegrationRejection::sensor_noise_clipping;
            options.rejection_normalisation =
                *starbench::integration_normalisation_from(normalisation);
            options.sensor_gain = 0.8;
            options.sensor_read_noise = 3.0;
            options.sensor_full_scale = 65535.0;
            options.sensor_scale_noise = 0.002;
            options.sigma_low = 2.5;
            options.sigma_high = 2.0;
            const Integration cpu = on_cpu(paths, options);
            const Integration gpu = on_device(device, paths, options);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            CHECK(gpu.report.device_cpu_pixels == 0);
            std::uint64_t rejected = 0;
            for (const auto& frame : cpu.report.frames) {
                rejected += frame.rejected_high[0] + frame.rejected_low[0];
                CHECK(frame.sensor_excess[0] != 1.0);
            }
            CHECK(rejected > 0);
        }
    });
}

TEST_CASE("Linear fit clipping and generalised ESD on the GPU give the CPU's bits",
          "[integration][gpu]") {
    // Random stacks as the random rejection test of integration_test.cpp draws them: from 3 to 40
    // frames of noise around a sky that drifts from frame to frame, partly quantised so that many
    // samples are equal (and lines through more than two of them are common), with outliers on
    // both sides; the limits, the sides and the ESD settings vary from stack to stack.
    const auto directory = starbench::test::fresh_directory("integration_gpu_fit");
    std::mt19937 random(2026);
    std::uniform_int_distribution<std::size_t> frame_count(3, 40);
    std::uniform_real_distribution<double> unit(0.0, 1.0);
    std::normal_distribution<double> noise(0.0, 1.0);
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        std::uint64_t compared = 0;
        for (int stack = 0; stack < 24; ++stack) {
            const std::size_t frames = frame_count(random);
            const double drift = 0.02 * unit(random);
            const double sigma = 0.001 + 0.01 * unit(random);
            const double step = stack % 3 == 0 ? 1.0 / 256.0 : 0.0;
            std::vector<Image> images;
            for (std::size_t k = 0; k < frames; ++k) {
                Image image(19, 11, 1);
                for (float& sample : image.plane(0)) {
                    double v = 0.2 + drift * static_cast<double>(k) + sigma * noise(random);
                    const double u = unit(random);
                    if (u < 0.05) {
                        v += 0.3 * unit(random);
                    } else if (u < 0.08) {
                        v -= 0.15 * unit(random);
                    }
                    if (step > 0.0) {
                        v = std::round(v / step) * step;
                    }
                    sample = static_cast<float>(v);
                }
                images.push_back(std::move(image));
            }
            const Paths paths = save_all(directory / ("stack_" + std::to_string(stack)), images);
            for (const IntegrationRejection method : {IntegrationRejection::linear_fit_clipping,
                                                      IntegrationRejection::generalised_esd}) {
                CAPTURE(stack, frames, starbench::identifier(method));
                IntegrationOptions options = plain_options(method);
                options.linear_fit_low = 1.0 + 4.0 * unit(random);
                options.linear_fit_high = 1.0 + 4.0 * unit(random);
                options.esd_outliers = 0.05 + 0.6 * unit(random);
                options.esd_significance = 0.01 + 0.2 * unit(random);
                options.esd_low_relaxation = 1.0 + 3.0 * unit(random);
                options.clip_low = stack % 5 != 1;
                options.clip_high = stack % 5 != 2;
                options.range_high = stack % 4 == 3;
                options.range_high_limit = 0.4;
                options.combination = stack % 2 == 0 ? IntegrationCombination::average
                                                     : IntegrationCombination::median;
                const Integration cpu = on_cpu(paths, options);
                const Integration gpu = on_device(device, paths, options);
                check_same(gpu, cpu);
                check_all_on_device(gpu, device);
                CHECK(gpu.report.device_cpu_pixels == 0);
                compared += 19 * 11;
            }
        }
        CHECK(compared == 2 * 24 * 19 * 11);
        // Many frames in chunks of a few rows and strips within a small memory budget.
        std::vector<Image> images = outlier_stack(150, 17, 9, 1, 3);
        const Paths paths = save_all(directory / "many", images);
        for (const IntegrationRejection method :
             {IntegrationRejection::linear_fit_clipping, IntegrationRejection::generalised_esd}) {
            CAPTURE(starbench::identifier(method));
            IntegrationOptions options;
            options.rejection = method;
            options.memory_budget = 150 * 17 * sizeof(float) * 6;
            const Integration cpu = on_cpu(paths, options, 1);
            CHECK(cpu.report.strip_count > 1);
            const Integration gpu = on_device(device, paths, options, 34);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
        }
    });
}

namespace {

// outlier_stack with a wide bright trail across frame 2 and a dark one across frame 4, whose
// edges fade into the noise, so that both sides have large areas to grow.
std::vector<Image> trail_stack(std::size_t frames, std::size_t width, std::size_t height,
                               std::size_t channels, unsigned seed) {
    std::vector<Image> images = outlier_stack(frames, width, height, channels, seed);
    for (const std::size_t k : {std::size_t{2}, std::size_t{4}}) {
        for (std::size_t c = 0; c < channels; ++c) {
            auto plane = images[k].plane(c);
            for (std::size_t i = 0; i < plane.size(); ++i) {
                const auto x = static_cast<double>(i % width);
                const auto y = static_cast<double>(i / width);
                const double from_middle =
                    std::abs(y - 0.5 * static_cast<double>(height) + (k == 2 ? 0.3 : -0.3) * x);
                const double depth = from_middle < 4.0 ? 0.2 : from_middle < 9.0 ? 0.004 : 0.0;
                plane[i] += static_cast<float>(k == 2 ? depth : -depth);
            }
        }
    }
    return images;
}

IntegrationOptions large_scale_options(IntegrationRejection method) {
    IntegrationOptions options;
    options.rejection = method;
    options.sigma_low = 2.0;
    options.sigma_high = 1.8;
    options.min_max_low = 1;
    options.min_max_high = 1;
    options.percentile_low = 0.05;
    options.percentile_high = 0.05;
    options.sensor_read_noise = 3.0;
    options.sensor_gain = 2.0;
    options.sensor_scale_noise = 0.01;
    options.large_scale_low = true;
    options.large_scale_high = true;
    return options;
}

} // namespace

TEST_CASE("Large-scale rejection on the GPU gives the CPU's bits", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale");
    const Paths grey = save_all(directory / "grey", trail_stack(9, 70, 61, 1, 17));
    const Paths colour = save_all(directory / "colour", trail_stack(7, 45, 52, 3, 29));
    on_each_float64_way([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        std::size_t grown_low = 0;
        std::size_t grown_high = 0;
        for (const IntegrationRejection method : all_methods) {
            CAPTURE(starbench::identifier(method));
            IntegrationOptions options = large_scale_options(method);
            const Integration cpu = on_cpu(grey, options);
            const Integration gpu = on_device(device, grey, options);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            CHECK(gpu.report.device_cpu_pixels == 0);
            check_same(on_device(device, colour, options), on_cpu(colour, options));
            // The areas took samples the pixel rejection keeps.
            options.large_scale_low = false;
            options.large_scale_high = false;
            const Integration pixel = on_cpu(grey, options);
            grown_low += cpu.report.rejected_low[0] > pixel.report.rejected_low[0] ? 1U : 0U;
            grown_high += cpu.report.rejected_high[0] > pixel.report.rejected_high[0] ? 1U : 0U;
        }
        CHECK(grown_low > 5);
        CHECK(grown_high > 5);
        // One side alone, other layers and growths, every combination, the range rejection in the
        // maps, and a region.
        for (const bool high : {false, true}) {
            CAPTURE(high);
            IntegrationOptions options =
                large_scale_options(IntegrationRejection::winsorised_sigma_clipping);
            options.large_scale_low = !high;
            options.large_scale_high = high;
            options.large_scale_low_layers = 1;
            options.large_scale_high_layers = 3;
            options.large_scale_high_growth = 5;
            options.range_high = true;
            options.range_high_limit = 0.9;
            options.map_range_rejection = true;
            for (const IntegrationCombination combination : all_combinations) {
                CAPTURE(starbench::identifier(combination));
                options.combination = combination;
                const Integration gpu = on_device(device, colour, options);
                check_same(gpu, on_cpu(colour, options));
                check_all_on_device(gpu, device);
            }
            options.region = {.x = 3, .y = 5, .width = 37, .height = 40};
            const Integration gpu = on_device(device, colour, options);
            check_same(gpu, on_cpu(colour, options));
            check_all_on_device(gpu, device);
        }
    });
}

TEST_CASE("Large-scale rejection on the GPU gives the CPU's bits for any width, chunk and share",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_chunks");
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // Rows of whole and of broken words and bytes, and more frames than the results have
        // room for beside the planes of the result and the maps.
        for (const auto& [frames, width] :
             {std::pair<std::size_t, std::size_t>{7, 1},
              {7, 31},
              {7, 32},
              {7, 33},
              {7, 64},
              {7, 73},
              {60, 5},
              {60, 40}}) {
            CAPTURE(frames, width);
            const Paths paths =
                save_all(directory / (std::to_string(frames) + "_" + std::to_string(width)),
                         trail_stack(frames, width, 41, 1, static_cast<unsigned>(width)));
            IntegrationOptions options =
                large_scale_options(IntegrationRejection::winsorised_sigma_clipping);
            options.memory_budget = frames * width * sizeof(float) * 20;
            const Integration cpu = on_cpu(paths, options);
            for (const bool one : {false, true}) {
                starbench::detail::one_device_chunk_set(one);
                for (const std::size_t rows : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
                    CAPTURE(one, rows);
                    const Integration gpu = on_device(device, paths, options, rows * width);
                    check_same(gpu, cpu);
                    check_all_on_device(gpu, device);
                }
                for (const double share : {0.0, 0.5}) {
                    for (const unsigned threads : {1U, 3U, 0U}) {
                        CAPTURE(one, share, threads);
                        check_same(on_device(device, paths, options, 3 * width, threads, share),
                                   cpu);
                    }
                }
                starbench::detail::one_device_chunk_set(false);
            }
        }
    });
}

TEST_CASE("Large-scale rejection with the spread on the GPU gives the CPU's bits",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_spread");
    const Paths paths = save_all(directory, trail_stack(7, 45, 52, 3, 5));
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        for (const bool maps : {false, true}) {
            CAPTURE(maps);
            IntegrationOptions options =
                large_scale_options(IntegrationRejection::averaged_sigma_clipping);
            options.rejection_maps = maps;
            starbench::detail::KeptSpread cpu_spread;
            starbench::detail::KeptSpread gpu_spread;
            const Integration cpu =
                starbench::detail::integrate_frames_with_spread(paths, options, cpu_spread, true);
            const DeviceShare forced(1.0);
            ExecutionContext context;
            context.gpu.device = &device;
            const Integration gpu = starbench::detail::integrate_frames_with_spread(
                paths, options, gpu_spread, true, context);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            CHECK(starbench::test::identical(gpu_spread.spread, cpu_spread.spread));
            CHECK(gpu_spread.kept == cpu_spread.kept);
            CHECK(starbench::test::identical(gpu_spread.offset, cpu_spread.offset));
        }
    });
}

TEST_CASE("Large-scale rejection marks the pixels a GPU leaves to the CPU", "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_range");
    // As "Pixels beyond the GPU's exact range are computed on the CPU": every other pixel.
    std::vector<Image> images = trail_stack(7, 45, 40, 1, 23);
    for (Image& image : images) {
        auto plane = image.plane(0);
        for (std::size_t i = 0; i < plane.size(); i += 2) {
            plane[i] *= 8192.0F;
        }
    }
    const Paths paths = save_all(directory, images);
    IntegrationOptions options = plain_options(IntegrationRejection::sensor_noise_clipping);
    options.sensor_full_scale = 0x1p190;
    options.sensor_read_noise = 0x1p180;
    options.sigma_low = 2.0;
    options.sigma_high = 2.0;
    options.large_scale_low = true;
    options.large_scale_high = true;
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const Integration gpu = on_device(device, paths, options);
        check_same(gpu, on_cpu(paths, options));
        check_all_on_device(gpu, device);
        // Counted once, though both passes left them to the CPU.
        CHECK(gpu.report.device_cpu_pixels > 0);
        CHECK(gpu.report.device_cpu_pixels <= 45 * 40 / 2);
    });
}

TEST_CASE("The CPU takes over a large-scale rejection from a GPU that fails in either pass",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_failure");
    const Paths paths = save_all(directory, trail_stack(6, 29, 40, 1, 31));
    const IntegrationOptions options =
        large_scale_options(IntegrationRejection::winsorised_sigma_clipping);
    const Integration cpu = on_cpu(paths, options);
    using starbench::detail::DeviceIntegrationStep;
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        // Chunks of four rows: ten in each pass.
        for (const DeviceIntegrationStep step :
             {DeviceIntegrationStep::upload, DeviceIntegrationStep::kernel,
              DeviceIntegrationStep::wait, DeviceIntegrationStep::download}) {
            for (const std::size_t chunk : {std::size_t{1}, std::size_t{4}, std::size_t{14}}) {
                CAPTURE(static_cast<int>(step), chunk);
                starbench::detail::fail_device_integration(chunk, step);
                const Integration gpu = on_device(device, paths, options, std::size_t{4} * 29);
                starbench::detail::fail_device_integration(0, step);
                check_same(gpu, cpu);
                CHECK_THAT(gpu.report.device_note, ContainsSubstring("failed"));
                if (chunk <= 10) {
                    // Failed in the first pass: the CPU combined every row.
                    CHECK(gpu.report.device_rows == 0);
                    CHECK_THAT(gpu.report.device_note, ContainsSubstring("the rows from 1 on"));
                } else {
                    CHECK(gpu.report.device_rows > 0);
                    CHECK(gpu.report.device_rows < 40);
                }
            }
        }
    });
}

TEST_CASE("Large-scale rejection with local normalisation on the GPU gives the CPU's bits",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_local");
    const std::size_t width = 45;
    const std::size_t height = 40;
    const Paths paths = save_all(directory, trail_stack(7, width, height, 1, 41));
    std::mt19937 random(7);
    std::uniform_real_distribution<double> offset(-0.002, 0.002);
    // Offsets within the device's exact range, and those of one frame below it, for which the CPU
    // computes every pixel of a chunk again, in both passes.
    for (const bool exact : {true, false}) {
        CAPTURE(exact);
        IntegrationOptions options = large_scale_options(IntegrationRejection::sigma_clipping);
        options.local_output = true;
        options.local_rejection = true;
        for (std::size_t k = 0; k < paths.size(); ++k) {
            auto data = std::make_shared<starbench::LocalNormalisationData>();
            data->frame = paths[k].filename().string();
            data->width = width;
            data->height = height;
            data->channels = 1;
            data->reference = "a test reference";
            data->reference_identity = "test";
            data->scale = 128;
            data->samples_per_scale = 4;
            data->columns = 4;
            data->rows = 3;
            data->brightness.push_back(1.0);
            data->bias.push_back(0.0);
            data->stars.push_back(100);
            std::vector<double> nodes;
            for (std::size_t i = 0; i < 12; ++i) {
                nodes.push_back(!exact && k == 5 ? 1e-70 : offset(random));
            }
            data->offsets.push_back(std::move(nodes));
            options.local_normalisation.push_back(std::move(data));
        }
        const Integration cpu = on_cpu(paths, options);
        on_each_device([&](GpuDevice& device) {
            if (!device.info().float64) {
                return;
            }
            const Integration gpu = on_device(device, paths, options, 3 * width);
            check_same(gpu, cpu);
            check_all_on_device(gpu, device);
            CHECK(gpu.report.device_cpu_pixels == (exact ? 0 : width * height));
        });
    }
}

TEST_CASE("Large-scale rejection on the GPU can be cancelled in either pass",
          "[integration][gpu]") {
    const auto directory = starbench::test::fresh_directory("integration_gpu_large_scale_cancel");
    const Paths paths = save_all(directory, trail_stack(6, 29, 40, 1, 19));
    IntegrationOptions options =
        large_scale_options(IntegrationRejection::winsorised_sigma_clipping);
    options.memory_budget = 6 * 29 * sizeof(float) * 8;
    const Integration cpu = on_cpu(paths, options);
    on_each_device([&](GpuDevice& device) {
        if (!device.info().float64) {
            return;
        }
        const DeviceShare forced(1.0);
        // The progress reported by a whole run, to cancel early, in the middle and late in it.
        std::vector<double> reported;
        ExecutionContext context;
        context.gpu.device = &device;
        context.gpu.max_tile_pixels = 29;
        context.progress = [&](double fraction) { reported.push_back(fraction); };
        check_same(starbench::integrate_frames(paths, options, context), cpu);
        REQUIRE(reported.size() > 10);
        for (const std::size_t eighth : {std::size_t{2}, std::size_t{3}, std::size_t{4},
                                         std::size_t{5}, std::size_t{6}}) {
            const double at = reported[reported.size() * eighth / 8];
            CAPTURE(eighth, at);
            std::atomic<bool> cancel{false};
            context.cancel = &cancel;
            context.progress = [&](double fraction) {
                if (fraction >= at) {
                    cancel = true;
                }
            };
            CHECK_THROWS_AS(starbench::integrate_frames(paths, options, context),
                            starbench::ProcessCancelled);
        }
    });
}
