// SPDX-License-Identifier: GPL-3.0-or-later

// The reading of frames a strip at a time while the strip before is combined (read_strips,
// frames/frame_set.h), and what integrate_frames and combine_frames make of it: every row read
// once and in order whatever the budget and the threads; a failure or a cancellation while a
// strip is read on the other thread ends the run cleanly and leaves no temporary file; and the
// statistics of the frames, measured within each frame on several threads, equal those of the
// plain sorted references bit for bit.

#include "test_support.h"

#include "frames/frame_set.h"
#include "frames/integration_pixel.h"
#include "io/private_directory.h"

#include <starbench/frame_combination.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/integration.h>
#include <starbench/process.h>
#include <starbench/statistics.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

using starbench::ExecutionContext;
using starbench::Image;
using starbench::IntegrationOptions;
using starbench::ProcessCancelled;
using starbench::ScaleEstimator;

namespace {

using Paths = std::vector<std::filesystem::path>;

/// Frames of a level with noise and, for some, outliers; channel c is offset by 0.05 c.
std::vector<Image> noisy_frames(std::size_t frames, std::size_t width, std::size_t height,
                                std::size_t channels, unsigned seed) {
    std::mt19937 random(seed);
    std::normal_distribution<double> noise(0.0, 0.01);
    std::vector<Image> images;
    for (std::size_t k = 0; k < frames; ++k) {
        Image image(width, height, channels);
        for (std::size_t c = 0; c < channels; ++c) {
            const auto plane = image.plane(c);
            for (std::size_t i = 0; i < plane.size(); ++i) {
                double value = 0.3 + 0.05 * static_cast<double>(c) +
                               0.01 * static_cast<double>(k % 3) + noise(random);
                if ((i * 7 + k * 13) % 97 == 0) {
                    value = 0.9;
                }
                plane[i] = static_cast<float>(value);
            }
        }
        images.push_back(std::move(image));
    }
    return images;
}

Paths save_frames(const std::filesystem::path& directory, const std::vector<Image>& images,
                  const std::string& extension) {
    std::filesystem::create_directories(directory);
    Paths paths;
    for (std::size_t k = 0; k < images.size(); ++k) {
        paths.push_back(directory / ("frame_" + std::to_string(k) + extension));
        starbench::save_image(images[k], paths.back());
    }
    return paths;
}

/// The files below a folder, at any depth.
std::vector<std::filesystem::path> files_below(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(folder)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    return files;
}

/// Frame files that are decoded to temporary files (TIFF) where the build reads TIFF, else FITS
/// files read directly.
std::string indirect_extension() {
    return starbench::format_available(starbench::FileFormat::tiff) ? ".tif" : ".fits";
}

/// Cuts every file below the folder (or the frame files themselves when no temporary file was
/// written) after the first half of the rows of their first channel, so that reading a following
/// strip fails.
void cut_files(const std::filesystem::path& temporary, const Paths& frames, std::size_t width,
               std::size_t height) {
    std::vector<std::filesystem::path> files = files_below(temporary);
    if (files.empty()) {
        files = frames;
        // The FITS header comes first: keep it and the first half of the samples.
        for (const auto& file : files) {
            const auto size = std::filesystem::file_size(file);
            std::filesystem::resize_file(file, size - width * height * sizeof(float) / 2);
        }
        return;
    }
    for (const auto& file : files) {
        std::filesystem::resize_file(file, width * (height / 2) * sizeof(float));
    }
}

/// The location and scale as integrate_frames measured them before they were measured on several
/// threads: the finite samples in the range, as doubles in the order of the rows, by
/// std::nth_element.
std::pair<double, double> sorted_reference(const Image& image, std::size_t channel,
                                           const IntegrationOptions& options) {
    std::vector<double> values;
    for (const float sample : image.plane(channel)) {
        const auto value = static_cast<double>(sample);
        if (std::isfinite(value) && !(options.range_low && value <= options.range_low_limit) &&
            !(options.range_high && value >= options.range_high_limit)) {
            values.push_back(value);
        }
    }
    const double median = starbench::detail::median_in_place(values);
    return {median, starbench::detail::scale_of(options.scale_estimator, values, median)};
}

} // namespace

TEST_CASE("Temporary image folders are private and cannot be reused", "[frames][strips]") {
    const auto parent = starbench::test::fresh_directory("private_frames");
    const auto directory = parent / "frames";
    std::error_code error;
    REQUIRE(starbench::detail::create_private_directory(directory, error));
    CHECK_FALSE(error);
#ifndef _WIN32
    using std::filesystem::perms;
    const auto permissions = std::filesystem::status(directory).permissions();
    CHECK((permissions & (perms::group_all | perms::others_all)) == perms::none);
#endif
    CHECK_FALSE(starbench::detail::create_private_directory(directory, error));
    CHECK(error == std::errc::file_exists);
    CHECK(starbench::detail::create_private_directory(parent / "second", error));
    CHECK_FALSE(error);
}

TEST_CASE("Strips are read once each, in order, for every budget and thread count",
          "[frames][strips]") {
    const auto directory = starbench::test::fresh_directory("strips_rows");
    const std::size_t width = 23;
    const std::size_t height = 41;
    const std::vector<Image> images = noisy_frames(5, width, height, 2, 3);
    const Paths paths = save_frames(directory, images, ".fits");
    const starbench::detail::FrameSet frames(paths);
    // The frames in another order than the files, as integrate_frames lists those it uses.
    const std::vector<std::size_t> which{4, 0, 2};
    for (const std::size_t rows_per_strip : {std::size_t{1}, std::size_t{2}, std::size_t{3},
                                             std::size_t{7}, std::size_t{41}, std::size_t{500}}) {
        for (const unsigned threads : {1U, 3U, 0U}) {
            for (const auto& [first_row, row_count] :
                 {std::pair<std::size_t, std::size_t>{0, height}, {5, 30}, {40, 1}}) {
                CAPTURE(rows_per_strip, threads, first_row, row_count);
                ExecutionContext context;
                context.thread_limit = threads;
                std::vector<double> fractions;
                context.progress = [&](double fraction) { fractions.push_back(fraction); };
                starbench::detail::FrameStackClock clock;
                std::atomic<int> after{0};
                std::size_t next_row = first_row;
                bool same = true;
                // after_reading may run on a thread of background, which its destructor joins.
                std::optional<starbench::detail::BackgroundTasks> background(std::in_place);
                starbench::detail::read_strips(
                    frames, {which, first_row, row_count, rows_per_strip}, context, *background,
                    [&] { ++after; },
                    [&](const starbench::detail::FrameStrip& strip, const ExecutionContext&) {
                        CHECK(strip.first_row() == next_row);
                        CHECK(strip.rows() >= 1);
                        CHECK(strip.rows() <= std::max<std::size_t>(rows_per_strip / 2, 1));
                        next_row += strip.rows();
                        for (std::size_t k = 0; k < which.size(); ++k) {
                            for (std::size_t c = 0; c < 2; ++c) {
                                for (std::size_t r = 0; r < strip.rows(); ++r) {
                                    const auto expected = images[which[k]].plane(c).subspan(
                                        (strip.first_row() + r) * width, width);
                                    same = same && std::equal(expected.begin(), expected.end(),
                                                              strip.row(k, c, r));
                                }
                            }
                        }
                    },
                    clock);
                background.reset();
                CHECK(same);
                CHECK(next_row == first_row + row_count);
                CHECK(after == 1);
                CHECK(std::is_sorted(fractions.begin(), fractions.end()));
                REQUIRE_FALSE(fractions.empty());
                CHECK(fractions.back() == 1.0);
            }
        }
    }
}

TEST_CASE("A combination that fails stops the strip being read", "[frames][strips]") {
    const auto directory = starbench::test::fresh_directory("strips_combine_fails");
    const Paths paths = save_frames(directory, noisy_frames(4, 30, 64, 1, 5), ".fits");
    const starbench::detail::FrameSet frames(paths);
    const std::vector<std::size_t> which{0, 1, 2, 3};
    starbench::detail::BackgroundTasks background;
    starbench::detail::FrameStackClock clock;
    std::size_t strips = 0;
    CHECK_THROWS_AS(starbench::detail::read_strips(
                        frames, {which, 0, 64, 64}, {}, background, [] {},
                        [&](const starbench::detail::FrameStrip&, const ExecutionContext&) {
                            if (++strips == 2) {
                                throw std::runtime_error("combination failed");
                            }
                        },
                        clock),
                    std::runtime_error);
    CHECK(strips == 2);
}

TEST_CASE("A strip that cannot be read while another is combined ends the run cleanly",
          "[frames][strips][integration]") {
    const auto directory = starbench::test::fresh_directory("strips_read_fails");
    const std::size_t width = 32;
    const std::size_t height = 40;
    const auto temporary = directory / "temporary";
    std::filesystem::create_directories(temporary);
    for (const bool integration : {true, false}) {
        CAPTURE(integration);
        // Written anew each time, since the run cuts them.
        const Paths paths = save_frames(directory / (integration ? "integrate" : "combine"),
                                        noisy_frames(6, width, height, 1, 7), indirect_extension());
        ExecutionContext context;
        bool cut = false;
        // The strips begin after the statistics: 0.3 of the progress for both. The first progress
        // report beyond comes while the first strip, of one row, is read; the rows of the second
        // half are read afterwards, on the reading thread, while a strip before them is combined.
        context.progress = [&](double fraction) {
            if (!cut && fraction > 0.3) {
                cut = true;
                cut_files(temporary, paths, width, height);
            }
        };
        if (integration) {
            IntegrationOptions options;
            options.temporary_directory = temporary;
            options.weighting = starbench::IntegrationWeighting::none;
            CHECK_THROWS(starbench::integrate_frames(paths, options, context));
        } else {
            starbench::FrameCombinationOptions options;
            options.temporary_directory = temporary;
            CHECK_THROWS(starbench::combine_frames(paths, options, context));
        }
        CHECK(cut);
        CHECK(starbench::test::directory_entries(temporary).empty());
    }
}

TEST_CASE("A run cancelled while a strip is read on the other thread leaves nothing behind",
          "[frames][strips][integration]") {
    const auto directory = starbench::test::fresh_directory("strips_cancel");
    const auto temporary = directory / "temporary";
    std::filesystem::create_directories(temporary);
    const Paths paths =
        save_frames(directory / "frames", noisy_frames(6, 32, 200, 1, 9), indirect_extension());
    for (const bool integration : {true, false}) {
        for (const double at : {0.31, 0.5, 0.9}) {
            CAPTURE(integration, at);
            std::atomic<bool> cancel{false};
            ExecutionContext context;
            context.cancel = &cancel;
            std::vector<double> fractions;
            context.progress = [&](double fraction) {
                fractions.push_back(fraction);
                if (fraction > at) {
                    cancel = true;
                }
            };
            if (integration) {
                IntegrationOptions options;
                options.temporary_directory = temporary;
                CHECK_THROWS_AS(starbench::integrate_frames(paths, options, context),
                                ProcessCancelled);
            } else {
                starbench::FrameCombinationOptions options;
                options.temporary_directory = temporary;
                CHECK_THROWS_AS(starbench::combine_frames(paths, options, context),
                                ProcessCancelled);
            }
            CHECK(std::is_sorted(fractions.begin(), fractions.end()));
            CHECK(starbench::test::directory_entries(temporary).empty());
        }
    }
}

TEST_CASE("Strips read with and without overlap give the same bits",
          "[frames][strips][integration]") {
    const auto directory = starbench::test::fresh_directory("strips_bits");
    const std::size_t width = 40;
    const std::size_t height = 300;
    const auto temporary = directory / "temporary";
    std::filesystem::create_directories(temporary);
    for (const std::string& extension : {std::string(".fits"), indirect_extension()}) {
        CAPTURE(extension);
        const Paths paths = save_frames(directory / extension.substr(1),
                                        noisy_frames(7, width, height, 3, 11), extension);
        const std::size_t row_bytes = 7 * 3 * width * sizeof(float);
        IntegrationOptions options;
        options.temporary_directory = temporary;
        starbench::FrameCombinationOptions combine_options;
        combine_options.temporary_directory = temporary;
        // One row at a time without overlap, against strips that overlap.
        options.memory_budget = 1;
        combine_options.memory_budget = 1;
        ExecutionContext single;
        single.thread_limit = 1;
        const auto reference = starbench::integrate_frames(paths, options, single);
        const auto combined = starbench::combine_frames(paths, combine_options, single);
        for (const std::size_t budget : {row_bytes * 2, row_bytes * 37, row_bytes * 300}) {
            for (const unsigned threads : {2U, 0U}) {
                CAPTURE(budget, threads);
                ExecutionContext context;
                context.thread_limit = threads;
                options.memory_budget = budget;
                combine_options.memory_budget = budget;
                const auto result = starbench::integrate_frames(paths, options, context);
                CHECK(starbench::test::identical(result.image, reference.image));
                CHECK(starbench::test::identical(*result.low_rejection_map,
                                                 *reference.low_rejection_map));
                CHECK(starbench::test::identical(*result.high_rejection_map,
                                                 *reference.high_rejection_map));
                CHECK(result.report.rejected_low == reference.report.rejected_low);
                CHECK(result.report.rejected_high == reference.report.rejected_high);
                CHECK(result.report.noise == reference.report.noise);
                const auto again = starbench::combine_frames(paths, combine_options, context);
                CHECK(starbench::test::identical(again.image, combined.image));
                CHECK(again.report.rejected_low == combined.report.rejected_low);
            }
        }
        CHECK(starbench::test::directory_entries(temporary).empty());
    }
}

TEST_CASE("The statistics measured on several threads equal the sorted references",
          "[frames][strips][integration]") {
    const auto directory = starbench::test::fresh_directory("strips_statistics");
    const std::size_t width = 50;
    const std::size_t height = 37;
    std::vector<Image> images = noisy_frames(3, width, height, 2, 13);
    // Samples on the limits of the range, below 0, both zeros and samples that do not count.
    for (Image& image : images) {
        const auto plane = image.plane(1);
        plane[3] = 0.25F;
        plane[4] = 0.75F;
        plane[5] = -0.5F;
        plane[6] = std::numeric_limits<float>::quiet_NaN();
        plane[7] = std::numeric_limits<float>::infinity();
    }
    images[1].plane(0)[10] = -0.0F;
    images[1].plane(0)[11] = 0.0F;
    for (std::size_t i = 0; i < width * height; i += 2) {
        images[2].plane(0)[i] = (i % 4 == 0) ? 0.0F : -0.0F;
    }
    const Paths paths = save_frames(directory, images, ".fits");
    for (const auto estimator : {ScaleEstimator::mad, ScaleEstimator::average_absolute_deviation,
                                 ScaleEstimator::biweight_midvariance}) {
        for (const auto& [low, high] :
             {std::pair<bool, bool>{false, false}, {true, false}, {true, true}}) {
            for (const unsigned threads : {1U, 0U}) {
                CAPTURE(starbench::identifier(estimator), low, high, threads);
                IntegrationOptions options;
                options.scale_estimator = estimator;
                options.range_low = low;
                options.range_low_limit = low && high ? 0.25 : 0.0;
                options.range_high = high;
                options.range_high_limit = 0.75;
                options.weighting = starbench::IntegrationWeighting::none;
                options.output_normalisation = starbench::IntegrationNormalisation::none;
                options.rejection_normalisation = starbench::IntegrationNormalisation::none;
                ExecutionContext context;
                context.thread_limit = threads;
                const auto result = starbench::integrate_frames(paths, options, context);
                for (std::size_t k = 0; k < images.size(); ++k) {
                    for (std::size_t c = 0; c < 2; ++c) {
                        CAPTURE(k, c);
                        const auto [location, scale] = sorted_reference(images[k], c, options);
                        const auto& frame = result.report.frames[k];
                        CHECK((frame.location[c] == location ||
                               (std::isnan(location) && std::isnan(frame.location[c]))));
                        CHECK(frame.scale[c] == scale);
                    }
                }
                IntegrationOptions finite;
                finite.scale_estimator = estimator;
                finite.range_low = false;
                for (std::size_t c = 0; c < 2; ++c) {
                    const auto [location, scale] = sorted_reference(result.image, c, finite);
                    CHECK(result.report.location[c] == location);
                    CHECK(result.report.scale[c] == scale);
                }
            }
        }
    }

    // combine_frames: the median and 1.4826 times the MAD of the finite samples.
    const auto combined = starbench::combine_frames(paths);
    for (std::size_t k = 0; k < images.size(); ++k) {
        for (std::size_t c = 0; c < 2; ++c) {
            CAPTURE(k, c);
            std::vector<double> values;
            for (const float sample : images[k].plane(c)) {
                if (std::isfinite(sample)) {
                    values.push_back(static_cast<double>(sample));
                }
            }
            const double median = starbench::detail::median_in_place(values);
            for (double& value : values) {
                value = std::abs(value - median);
            }
            const double mad = starbench::detail::median_in_place(values);
            CHECK(combined.report.frames[k].median[c] == median);
            CHECK(combined.report.frames[k].noise[c] == starbench::mad_to_standard_deviation * mad);
        }
    }
}
