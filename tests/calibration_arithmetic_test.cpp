// SPDX-License-Identifier: GPL-3.0-or-later

// The arithmetic of Calibration (frames/calibration_vector.h) bit for bit against the loop that
// computed it sample after sample before it went by rows and lanes, kept here as the reference
// (with a result that is infinite as a float made NaN):
// every path of this processor (scalar, two lanes, AVX2) on random rows with NaN, infinities,
// zeros of both signs and flats below the least one, for every combination of the steps; the
// counts of samples; whole frames through CalibrationMasters::calibrate for every flat
// normalisation; and calibrate_frames with every option, whose files and reports do not depend
// on the path, the threads or the memory budget.

#include "frame_test_support.h"
#include "test_support.h"

#include "frames/calibration_vector.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>

using starbench::CalibrationMasters;
using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CalibrationReport;
using starbench::CfaPattern;
using starbench::DarkScaling;
using starbench::ExecutionContext;
using starbench::FlatNormalisation;
using starbench::FrameCalibration;
using starbench::Image;
using starbench::SampleFormat;
using starbench::detail::CalibrationCounts;
using starbench::detail::CalibrationLanes;
using starbench::detail::CalibrationRow;
using starbench::detail::CountedSamples;
using starbench::detail::SampleCounts;

namespace {

constexpr double infinity = std::numeric_limits<double>::infinity();

/// The paths this build and processor have.
std::vector<CalibrationLanes> available_paths() {
    std::vector<CalibrationLanes> paths;
    for (const CalibrationLanes path :
         {CalibrationLanes::scalar, CalibrationLanes::lanes2, CalibrationLanes::avx2}) {
        if (starbench::detail::calibration_lanes_available(path)) {
            paths.push_back(path);
        }
    }
    return paths;
}

/// Calibration takes this path while it lives.
class LanesInUse {
  public:
    explicit LanesInUse(CalibrationLanes path) { starbench::detail::use_calibration_lanes(path); }
    LanesInUse(const LanesInUse&) = delete;
    LanesInUse& operator=(const LanesInUse&) = delete;
    ~LanesInUse() { starbench::detail::use_calibration_lanes(CalibrationLanes::scalar, true); }
};

/// Random numbers of std::mt19937, the same on every system.
class Numbers {
  public:
    explicit Numbers(unsigned seed) : generator_(seed) {}
    double uniform() { return (static_cast<double>(generator_()) + 0.5) / 4294967296.0; }
    std::size_t below(std::size_t count) { return generator_() % count; }

  private:
    std::mt19937 generator_;
};

/// Samples from low to high, and some special ones: NaN (also with a sign and a payload), both
/// infinities, both zeros, subnormal numbers, the largest float and values far out.
std::vector<float> random_samples(std::size_t count, double low, double high, unsigned seed) {
    constexpr std::array<std::uint32_t, 10> specials{
        0x7FC00000U, 0xFFC00001U, 0x7F800000U, 0xFF800000U, 0x00000000U,
        0x80000000U, 0x00000001U, 0x80000001U, 0x7F7FFFFFU, 0xC2C80000U, // -100
    };
    Numbers numbers(seed);
    std::vector<float> samples(count);
    for (float& sample : samples) {
        if (numbers.below(23) == 0) {
            sample = std::bit_cast<float>(specials[numbers.below(specials.size())]);
        } else {
            sample = static_cast<float>(low + (high - low) * numbers.uniform());
        }
    }
    return samples;
}

/// What the reference loop is given besides the samples.
struct ReferenceSteps {
    double sample_scale = 1.0;
    double light_offset = 0.0;
    double bias_pedestal = 0.0;
    double dark_pedestal = 0.0;
    double scale = 1.0;
    double minimum_flat = 0.0;
    double literal_pedestal = 0.0;
    std::array<double, 2> lower{-infinity, -infinity};
    bool subtract_bias = false;
    bool dark_minus_bias = false;
    bool clip_here = false;
    bool count_here = false;
    /// The flat means and the group of each channel and place of the 2 x 2 cell (per channel,
    /// per CFA site, per CFA colour).
    std::vector<double> flat_means;
    std::function<std::size_t(std::size_t c, std::size_t place)> group;
};

struct ReferenceCounts {
    std::uint64_t missing = 0;
    std::uint64_t finite = 0;
    std::array<std::uint64_t, 2> below{};
};

/// The loop of CalibrationMasters::calibrate_frame before rows and lanes, sample after sample:
/// the reference. Planes are null where the master is missing.
ReferenceCounts reference_calibration(std::span<const float> input, const float* bias,
                                      const float* dark, const float* flat, std::size_t width,
                                      std::size_t height, std::size_t c,
                                      const ReferenceSteps& steps, std::span<float> output) {
    ReferenceCounts counts;
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t i = y * width + x;
            double value = input[i];
            if (steps.sample_scale != 1.0) {
                value *= steps.sample_scale;
            }
            value -= steps.light_offset;
            if (steps.subtract_bias) {
                value -= static_cast<double>(bias[i]) - steps.bias_pedestal;
            }
            if (dark != nullptr) {
                double current = static_cast<double>(dark[i]) - steps.dark_pedestal;
                if (steps.dark_minus_bias) {
                    current -= static_cast<double>(bias[i]) - steps.bias_pedestal;
                }
                value -= steps.scale * current;
            }
            if (flat != nullptr) {
                const std::size_t group = steps.group(c, CfaPattern::place(x, y));
                const double flat_value = static_cast<double>(flat[i]) / steps.flat_means[group];
                if (!(flat_value >= steps.minimum_flat) || !std::isfinite(flat_value)) {
                    output[i] = std::numeric_limits<float>::quiet_NaN();
                    ++counts.missing;
                    continue;
                }
                value /= flat_value;
            }
            value += steps.literal_pedestal;
            const auto unclipped = static_cast<float>(value);
            if (steps.clip_here && !std::isnan(value)) {
                value = std::clamp(value, 0.0, 1.0);
            }
            output[i] = std::isinf(unclipped) ? std::numeric_limits<float>::quiet_NaN()
                                              : static_cast<float>(value);
            if (steps.count_here) {
                const double counted = unclipped;
                if (std::isfinite(counted)) {
                    ++counts.finite;
                    for (std::size_t k = 0; k < 2; ++k) {
                        counts.below[k] += counted < steps.lower[k] ? 1U : 0U;
                    }
                }
            }
        }
    }
    return counts;
}

/// The counts of the scan of a light and of the results before the rows: the finite samples, in
/// double precision.
SampleCounts reference_counts(std::span<const float> samples, const CountedSamples& limits) {
    SampleCounts counts{};
    for (const float sample : samples) {
        const double value = sample;
        if (!std::isfinite(value)) {
            continue;
        }
        ++counts.finite;
        counts.nonzero += value != 0.0 ? 1U : 0U;
        for (std::size_t k = 0; k < 2; ++k) {
            counts.below[k] += value < limits.lower[k] ? 1U : 0U;
        }
        for (std::size_t k = 0; k < 4; ++k) {
            counts.above[k] += value > limits.upper[k] ? 1U : 0U;
        }
    }
    return counts;
}

bool same_bits(std::span<const float> a, std::span<const float> b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

/// The first sample whose bits differ, or the size.
std::size_t first_difference(std::span<const float> a, std::span<const float> b) {
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        if (std::bit_cast<std::uint32_t>(a[i]) != std::bit_cast<std::uint32_t>(b[i])) {
            return i;
        }
    }
    return std::min(a.size(), b.size());
}

} // namespace

TEST_CASE("Every path of the calibration rows computes what the sample loop computed",
          "[calibration][calibration_arithmetic]") {
    const std::vector<CalibrationLanes> paths = available_paths();
    CHECK(paths.front() == CalibrationLanes::scalar);
    for (unsigned trial = 0; trial < 400; ++trial) {
        Numbers numbers(1000 + trial);
        // Odd and even widths, below and above a group of lanes, so that rows start at samples
        // of every alignment and end in a scalar rest.
        constexpr std::array<std::size_t, 9> widths{1, 2, 3, 4, 5, 7, 8, 13, 37};
        const std::size_t width = widths[trial % widths.size()];
        const std::size_t height = 3 + numbers.below(3);
        const std::size_t count = width * height;
        const std::vector<float> input = random_samples(count, -0.05, 1.2, 3 * trial);
        const std::vector<float> bias = random_samples(count, 0.0, 0.05, 3 * trial + 1);
        const std::vector<float> dark = random_samples(count, 0.0, 0.1, 3 * trial + 2);
        const std::vector<float> flat = random_samples(count, 0.1, 1.3, 3 * trial + 3);
        ReferenceSteps steps;
        constexpr std::array<double, 3> sample_scales{1.0, 65535.0, 1.0 / 3.0};
        steps.sample_scale = sample_scales[numbers.below(3)];
        steps.light_offset = numbers.below(2) == 0 ? 0.0 : 0.01 * numbers.uniform();
        steps.bias_pedestal = numbers.below(2) == 0 ? 0.0 : 0.0007;
        steps.dark_pedestal = numbers.below(2) == 0 ? 0.0 : 0.0011;
        constexpr std::array<double, 4> scales{1.0, 0.0, 0.7316, 2.5};
        steps.scale = scales[numbers.below(4)];
        constexpr std::array<double, 4> minimum_flats{0.0, 0.25, 1.5, -infinity};
        steps.minimum_flat = minimum_flats[numbers.below(4)];
        steps.literal_pedestal = numbers.below(2) == 0 ? 0.0 : 100.0 / 65535.0;
        steps.lower = {0.0, numbers.below(2) == 0 ? -infinity : 0.004 * numbers.uniform()};
        steps.subtract_bias = numbers.below(2) == 0;
        const bool with_dark = numbers.below(3) != 0;
        steps.dark_minus_bias = with_dark && numbers.below(2) == 0;
        const bool with_flat = numbers.below(4) != 0;
        steps.clip_here = numbers.below(2) == 0;
        steps.count_here = numbers.below(3) != 0;
        steps.flat_means = {0.61, 0.55, 0.3 + numbers.uniform(), 0.0};
        // A flat mean of 0 makes every flat sample of its group infinite or NaN.
        const std::size_t grouping = numbers.below(4);
        steps.group = [grouping](std::size_t, std::size_t place) -> std::size_t {
            constexpr std::array<std::size_t, 4> colours{2, 1, 1, 0};
            switch (grouping) {
            case 0:
                return 0;
            case 1:
                return place;
            case 2:
                return colours[place];
            default:
                return place == 3 ? 3 : 1;
            }
        };
        const bool needs_bias = steps.subtract_bias || steps.dark_minus_bias;
        CAPTURE(trial, width, height, steps.sample_scale, steps.scale, steps.minimum_flat,
                steps.subtract_bias, steps.dark_minus_bias, with_dark, with_flat, steps.clip_here,
                steps.count_here, grouping);

        std::vector<float> expected(count);
        const ReferenceCounts expected_counts = reference_calibration(
            input, needs_bias ? bias.data() : nullptr, with_dark ? dark.data() : nullptr,
            with_flat ? flat.data() : nullptr, width, height, 0, steps, expected);

        for (const CalibrationLanes path : paths) {
            CAPTURE(static_cast<int>(path));
            std::vector<float> output(count, 12345.0F);
            CalibrationCounts counts{};
            for (std::size_t y = 0; y < height; ++y) {
                const std::size_t i = y * width;
                CalibrationRow row{};
                row.input = input.data() + i;
                row.output = output.data() + i;
                row.bias = needs_bias ? bias.data() + i : nullptr;
                row.dark = with_dark ? dark.data() + i : nullptr;
                row.flat = with_flat ? flat.data() + i : nullptr;
                row.count = width;
                row.mean_even = steps.flat_means[steps.group(0, CfaPattern::place(0, y))];
                row.mean_odd = steps.flat_means[steps.group(0, CfaPattern::place(1, y))];
                row.sample_scale = steps.sample_scale;
                row.scale_samples = steps.sample_scale != 1.0;
                row.light_offset = steps.light_offset;
                row.bias_pedestal = steps.bias_pedestal;
                row.dark_pedestal = steps.dark_pedestal;
                row.dark_scale = steps.scale;
                row.minimum_flat = steps.minimum_flat;
                row.literal_pedestal = steps.literal_pedestal;
                row.lower[0] = steps.lower[0];
                row.lower[1] = steps.lower[1];
                row.subtract_bias = steps.subtract_bias;
                row.dark_minus_bias = steps.dark_minus_bias;
                row.clip = steps.clip_here;
                row.count_results = steps.count_here;
                starbench::detail::calibrate_row(path, row, counts);
            }
            CAPTURE(first_difference(output, expected));
            CHECK(same_bits(output, expected));
            CHECK(counts.missing == expected_counts.missing);
            CHECK(counts.finite == expected_counts.finite);
            CHECK(counts.below[0] == expected_counts.below[0]);
            CHECK(counts.below[1] == expected_counts.below[1]);
        }
    }
}

TEST_CASE("Every path counts the samples as the sample loop counted them",
          "[calibration][calibration_arithmetic]") {
    for (unsigned trial = 0; trial < 200; ++trial) {
        Numbers numbers(5000 + trial);
        const std::size_t count = numbers.below(70);
        const std::vector<float> samples = random_samples(count, -0.3, 1.3, 7000 + trial);
        CountedSamples limits{};
        limits.samples = samples.data();
        limits.count = count;
        limits.lower[0] = numbers.uniform() - 0.5;
        limits.lower[1] = trial % 2 == 0 ? -infinity : 0.0;
        limits.upper[0] = 1.0;
        limits.upper[1] = numbers.uniform();
        limits.upper[2] = trial % 3 == 0 ? infinity : 0.9;
        limits.upper[3] = 0.0;
        const SampleCounts expected = reference_counts(samples, limits);
        for (const CalibrationLanes path : available_paths()) {
            CAPTURE(trial, count, static_cast<int>(path));
            SampleCounts counts{};
            starbench::detail::count_block(path, limits, counts);
            CHECK(counts.finite == expected.finite);
            CHECK(counts.nonzero == expected.nonzero);
            for (std::size_t k = 0; k < 2; ++k) {
                CHECK(counts.below[k] == expected.below[k]);
            }
            for (std::size_t k = 0; k < 4; ++k) {
                CHECK(counts.above[k] == expected.above[k]);
            }
        }
    }
}

namespace {

/// A frame of random samples from low to high; special values among them if specials.
Image random_frame(std::size_t width, std::size_t height, std::size_t channels, double low,
                   double high, unsigned seed, bool specials) {
    Image image = Image::uninitialized(width, height, channels);
    Numbers numbers(seed);
    for (float& sample : image.samples()) {
        sample = static_cast<float>(low + (high - low) * numbers.uniform());
    }
    if (specials) {
        const std::size_t count = image.sample_count();
        const auto samples = image.samples();
        samples[numbers.below(count)] = std::numeric_limits<float>::quiet_NaN();
        samples[numbers.below(count)] = std::numeric_limits<float>::infinity();
        samples[numbers.below(count)] = -std::numeric_limits<float>::infinity();
        samples[numbers.below(count)] = -0.0F;
        samples[numbers.below(count)] = -0.02F;
        samples[numbers.below(count)] = 0.0F;
    }
    return image;
}

void set_bayer(Image& image) {
    image.metadata().keywords.push_back({"BAYERPAT", std::string("GRBG"), "colour filter array"});
}

} // namespace

TEST_CASE("Calibrated frames are bit for bit those of the sample loop",
          "[calibration][calibration_arithmetic]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("calibration_arithmetic_frames");
    constexpr std::size_t width = 41;
    constexpr std::size_t height = 30;
    for (const bool cfa : {false, true}) {
        const std::size_t channels = cfa ? 1 : 3;
        const std::string tag = cfa ? "cfa" : "rgb";
        Image bias = random_frame(width, height, channels, 0.018, 0.024, cfa ? 11 : 12, false);
        Image dark = random_frame(width, height, channels, 0.02, 0.035, cfa ? 13 : 14, true);
        Image flat = random_frame(width, height, channels, 0.2, 0.9, cfa ? 15 : 16, true);
        starbench::test::set_keyword(dark, "EXPTIME", 120.0);
        Image light = random_frame(width, height, channels, 0.0, 0.9, cfa ? 17 : 18, true);
        starbench::test::set_keyword(light, "EXPTIME", 300.0);
        if (cfa) {
            set_bayer(bias);
            set_bayer(dark);
            set_bayer(flat);
            set_bayer(light);
        }
        const auto bias_path = starbench::test::save_frame(bias, directory / (tag + "_bias.fits"));
        const auto dark_path = starbench::test::save_frame(dark, directory / (tag + "_dark.fits"));
        const auto flat_path = starbench::test::save_frame(flat, directory / (tag + "_flat.fits"));
        // Masters as the reference sees them: read back.
        const Image bias_read = starbench::load_image(bias_path);
        const Image dark_read = starbench::load_image(dark_path);
        const Image flat_read = starbench::load_image(flat_path);

        std::vector<FlatNormalisation> normalisations{FlatNormalisation::per_channel};
        if (cfa) {
            normalisations.push_back(FlatNormalisation::per_cfa_site);
            normalisations.push_back(FlatNormalisation::per_cfa_colour);
        }
        for (const FlatNormalisation normalisation : normalisations) {
            for (unsigned variant = 0; variant < 12; ++variant) {
                CalibrationOptions options;
                options.measure_noise = false;
                options.flat_normalisation = normalisation;
                options.clip = variant % 2 == 0;
                options.output_pedestal = variant % 3 == 0 ? 0.0 : 100.0;
                options.minimum_flat = variant % 4 == 1 ? 0.8 : options.minimum_flat;
                const unsigned masters = variant / 2 % 6;
                if (masters != 4) {
                    options.master_bias = bias_path;
                }
                if (masters != 3 && masters != 5) {
                    options.master_dark = dark_path;
                }
                if (masters != 2) {
                    options.master_flat = flat_path;
                }
                options.dark_scaling = masters == 1 || !options.master_dark
                                           ? DarkScaling::none
                                           : DarkScaling::exposure_time;
                // A scaled dark with its bias needs the bias.
                options.dark_includes_bias = masters != 0 && masters != 4;
                CAPTURE(cfa, static_cast<int>(normalisation), variant);

                const CalibrationMasters calibration(options);
                // The reference, from what the masters report.
                Image reference_light = light;
                const bool with_bias = options.master_bias.has_value();
                const bool with_dark = options.master_dark.has_value();
                const bool with_flat = options.master_flat.has_value();
                const bool scaled = with_dark && options.dark_scaling == DarkScaling::exposure_time;
                ReferenceSteps steps;
                steps.scale = scaled ? 300.0 / 120.0 : 1.0;
                steps.minimum_flat = options.minimum_flat;
                steps.literal_pedestal = options.output_pedestal / starbench::pedestal_data_numbers;
                steps.subtract_bias =
                    with_bias && !(with_dark && options.dark_includes_bias && !scaled);
                steps.dark_minus_bias = with_dark && options.dark_includes_bias && scaled;
                steps.clip_here = options.clip;
                steps.flat_means = calibration.flat_means();
                const std::optional<CfaPattern> pattern = calibration.flat_cfa_pattern();
                const FlatNormalisation used = calibration.flat_normalisation();
                steps.group = [&](std::size_t c, std::size_t place) {
                    if (used == FlatNormalisation::per_cfa_site) {
                        return place;
                    }
                    if (used == FlatNormalisation::per_cfa_colour) {
                        return pattern->colour_index(place);
                    }
                    return c;
                };
                Image expected = Image::uninitialized(width, height, channels);
                std::uint64_t expected_missing = 0;
                for (std::size_t c = 0; c < channels; ++c) {
                    expected_missing +=
                        reference_calibration(light.plane(c),
                                              with_bias ? bias_read.plane(c).data() : nullptr,
                                              with_dark ? dark_read.plane(c).data() : nullptr,
                                              with_flat ? flat_read.plane(c).data() : nullptr,
                                              width, height, c, steps, expected.plane(c))
                            .missing;
                }

                std::optional<FrameCalibration> first;
                for (const CalibrationLanes path : available_paths()) {
                    const LanesInUse lanes(path);
                    for (const unsigned threads : {1U, 4U}) {
                        CAPTURE(static_cast<int>(path), threads);
                        Image result = light;
                        ExecutionContext context;
                        context.thread_limit = threads;
                        const FrameCalibration report =
                            calibration.calibrate(result, "light", context);
                        REQUIRE(report.data_number_scale == 1.0);
                        REQUIRE(report.input_pedestal == 0.0);
                        if (scaled) {
                            REQUIRE(report.dark_scale == steps.scale);
                        }
                        CAPTURE(first_difference(result.samples(), expected.samples()));
                        CHECK(same_bits(result.samples(), expected.samples()));
                        CHECK(report.samples_without_flat == expected_missing);
                        if (!first) {
                            first = report;
                        }
                        CHECK(report.samples_below_zero == first->samples_below_zero);
                        CHECK(report.warnings == first->warnings);
                    }
                }
            }
        }
    }
    std::filesystem::remove_all(directory);
}

namespace {

/// What a report says of a frame, and the bits of its file but for the time of the save.
struct FrameResult {
    int status = 0;
    std::string error;
    std::string file;
    std::vector<std::uint64_t> noise;
    std::vector<double> numbers;
    std::vector<std::uint64_t> counts;
    std::vector<std::string> warnings;

    bool operator==(const FrameResult&) const = default;
};

std::vector<FrameResult> results_of(const CalibrationReport& report) {
    std::vector<FrameResult> results;
    for (const auto& frame : report.frames) {
        FrameResult result;
        result.status = static_cast<int>(frame.status);
        result.error = frame.error;
        const FrameCalibration& c = frame.calibration;
        for (const double n : c.noise) {
            result.noise.push_back(std::bit_cast<std::uint64_t>(n));
        }
        result.numbers = {c.dark_scale, c.input_pedestal, c.output_pedestal, c.data_number_scale};
        for (double& n : result.numbers) {
            n = std::isnan(n) ? -1.0 : n;
        }
        result.counts = {c.samples_without_flat, c.samples_below_zero, c.defects.hot,
                         c.defects.cold,         c.defects.replaced,   c.defects.without_neighbours,
                         c.empty ? 1U : 0U};
        result.warnings = c.warnings;
        if (frame.status == starbench::CalibratedFrame::Status::calibrated) {
            result.file =
                starbench::test::without_written_date(starbench::test::read_file(frame.output));
        }
        results.push_back(std::move(result));
    }
    return results;
}

} // namespace

TEST_CASE("Calibrated files do not depend on the path, the threads or the memory budget",
          "[calibration][calibration_arithmetic]") {
    const std::filesystem::path directory =
        starbench::test::fresh_directory("calibration_arithmetic_files");
    constexpr std::size_t width = 70;
    constexpr std::size_t height = 52;
    for (const bool cfa : {false, true}) {
        const std::size_t channels = cfa ? 1 : 3;
        const std::filesystem::path masters = directory / (cfa ? "cfa" : "rgb");
        std::filesystem::create_directories(masters / "lights");
        Image bias = random_frame(width, height, channels, 0.018, 0.024, 21, false);
        Image dark = random_frame(width, height, channels, 0.02, 0.035, 22, true);
        Image flat = random_frame(width, height, channels, 0.4, 0.9, 23, true);
        starbench::test::set_keyword(bias, "PEDESTAL", 30.0);
        starbench::test::set_keyword(dark, "PEDESTAL", 30.0);
        starbench::test::set_keyword(dark, "EXPTIME", 120.0);
        std::vector<Image> lights;
        for (unsigned k = 0; k < 4; ++k) {
            Image light = random_frame(width, height, channels, 0.02, 0.2, 30 + k, k == 1);
            starbench::test::set_keyword(light, "EXPTIME", 300.0 + k);
            if (k == 2) {
                starbench::test::set_keyword(light, "PEDESTAL", 40.0);
            }
            lights.push_back(std::move(light));
        }
        if (cfa) {
            set_bayer(bias);
            set_bayer(dark);
            set_bayer(flat);
            for (Image& light : lights) {
                set_bayer(light);
            }
        }
        const auto bias_path = starbench::test::save_frame(bias, masters / "bias.fits");
        const auto dark_path = starbench::test::save_frame(dark, masters / "dark.fits");
        const auto flat_path = starbench::test::save_frame(flat, masters / "flat.fits");
        std::vector<std::filesystem::path> light_paths;
        for (std::size_t k = 0; k < lights.size(); ++k) {
            const auto path = masters / "lights" / ("light" + std::to_string(k) + ".fits");
            if (k == 3) {
                // Data numbers of 16-bit integers.
                starbench::SaveOptions integers;
                integers.sample_format = SampleFormat::uint16;
                starbench::save_image(lights[k], path, integers);
                light_paths.push_back(path);
            } else {
                light_paths.push_back(starbench::test::save_frame(lights[k], path));
            }
        }

        for (unsigned variant = 0; variant < 9; ++variant) {
            CalibrationOptions options;
            options.master_bias = bias_path;
            options.master_dark = dark_path;
            options.master_flat = flat_path;
            switch (variant) {
            case 0:
                break;
            case 1:
                options.dark_scaling = DarkScaling::exposure_time;
                options.output_pedestal = 100.0;
                break;
            case 2:
                options.output_pedestal_mode = starbench::OutputPedestal::automatic;
                break;
            case 3:
                options.detect_defects = true;
                options.clip = false;
                break;
            case 4:
                options.cosmetic_correction = starbench::CosmeticCorrectionOptions{};
                options.cosmetic_correction->master_dark = dark_path;
                break;
            case 5:
                options.flat_normalisation =
                    cfa ? FlatNormalisation::per_cfa_colour : FlatNormalisation::per_channel;
                options.dark_includes_bias = false;
                options.dark_scaling = DarkScaling::none;
                break;
            case 6:
                options.master_flat.reset();
                options.measure_noise = false;
                break;
            case 7:
                // The overscan level is taken from the flat as well, which leaves it near 0.
                options.master_flat.reset();
                options.overscan =
                    starbench::Overscan{{4, 2, width - 9, height - 4},
                                        {{{0, 0, 3, height}, {4, 2, width - 9, height - 4}}}};
                break;
            default:
                options.minimum_flat = 0.95;
                options.input_pedestal = starbench::InputPedestal::literal;
                options.input_pedestal_value = 12.0;
                break;
            }
            CAPTURE(cfa, variant);
            std::optional<std::vector<FrameResult>> reference;
            for (const CalibrationLanes path : available_paths()) {
                const LanesInUse lanes(path);
                for (const unsigned threads : {1U, 3U, 8U}) {
                    for (const std::size_t budget : {std::size_t{1}, std::size_t{1} << 32U}) {
                        CAPTURE(static_cast<int>(path), threads, budget);
                        CalibrationOutput output;
                        output.directory = directory / "out";
                        output.existing = starbench::ExistingResults::replace;
                        output.memory_budget = budget;
                        ExecutionContext context;
                        context.thread_limit = threads;
                        const CalibrationReport report =
                            starbench::calibrate_frames(light_paths, options, output, context);
                        const std::vector<FrameResult> results = results_of(report);
                        CHECK(report.failed == 0);
                        if (!reference) {
                            reference = results;
                        }
                        CHECK(results == *reference);
                        std::filesystem::remove_all(directory / "out");
                    }
                }
            }
        }
    }
    std::filesystem::remove_all(directory);
}
