// SPDX-License-Identifier: GPL-3.0-or-later

// The memory that calibrating a frame and measuring its noise and PSF signal take
// (frames/frame_memory.h): the most memory each step holds at one time, counted by the replaced
// global operator new of this program, is within what the functions of the memory budget give
// for it, and near it; calibrate_frames holds no more than the masters and the frames at once
// the budget allows; and a drizzle no more than drizzle_memory gives besides what it reads.

#include "frame_test_support.h"
#include "star_field_support.h"

#include "frames/frame_memory.h"
#include "multiscale/noise_estimate.h"
#include "radix_selection.h"
#include "stars/star_detection.h"

#include <starbench/calibration.h>
#include <starbench/drizzle.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/psf_signal.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>
#include <starbench/star_measurement.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <malloc.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <new>
#include <string>
#include <vector>

namespace {

std::atomic<std::size_t> held{0};
std::atomic<std::size_t> most{0};

void count(std::ptrdiff_t change) {
    const std::size_t now =
        held.fetch_add(static_cast<std::size_t>(change)) + static_cast<std::size_t>(change);
    std::size_t seen = most.load();
    while (now > seen && !most.compare_exchange_weak(seen, now)) {
    }
}

/// The blocks are counted by the size glibc gives them, so that a block freed here which was not
/// allocated here (as a sanitizer's runtime may do) only changes the count.
void* counted_new(std::size_t size, std::size_t alignment) {
    void* block =
        alignment <= alignof(std::max_align_t)
            ? std::malloc(std::max<std::size_t>(size, 1))
            : std::aligned_alloc(alignment, (std::max<std::size_t>(size, 1) + alignment - 1) /
                                                alignment * alignment);
    if (block == nullptr) {
        throw std::bad_alloc();
    }
    count(static_cast<std::ptrdiff_t>(malloc_usable_size(block)));
    return block;
}

void counted_delete(void* pointer) noexcept {
    if (pointer != nullptr) {
        count(-static_cast<std::ptrdiff_t>(malloc_usable_size(pointer)));
        std::free(pointer);
    }
}

/// The most bytes body holds at one time besides what was held when it started.
template <typename Body> std::size_t peak_of(Body&& body) {
    const std::size_t start = held.load();
    most.store(start);
    body();
    return most.load() - start;
}

using starbench::ExecutionContext;
using starbench::Image;
using starbench::detail::PlaneSize;

constexpr std::size_t width = 640;
constexpr std::size_t height = 480;

/// A field of stars in channels planes, each plane a little brighter than the one before.
Image star_frame(std::size_t channels, unsigned seed) {
    const auto stars = starbench::test::star_field(width, height, 400, seed, 0.0, 0.4, 20.0);
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        starbench::test::FrameSettings settings;
        settings.width = width;
        settings.height = height;
        settings.exposure = 1.0 + 0.2 * static_cast<double>(c);
        settings.seed = seed + static_cast<unsigned>(c);
        const Image plane = starbench::test::render_frame(stars, settings);
        std::copy(plane.plane(0).begin(), plane.plane(0).end(), image.plane(c).begin());
    }
    return image;
}

/// Some samples of every plane set to NaN.
void add_holes(Image& image) {
    for (std::size_t c = 0; c < image.channels(); ++c) {
        auto plane = image.plane(c);
        for (std::size_t i = 0; i < plane.size(); i += 997) {
            plane[i] = std::numeric_limits<float>::quiet_NaN();
        }
    }
}

ExecutionContext on_threads(unsigned threads) {
    ExecutionContext context;
    context.thread_limit = threads;
    return context;
}

/// Measured is within the estimate, and at least share of it without the memory of the selection
/// of medians on threads threads, which takes much less than it may.
void check_estimate(std::size_t measured, std::size_t estimate, double share, unsigned threads) {
    INFO("measured " << measured << " bytes, estimated " << estimate);
    CHECK(measured <= estimate);
    const std::size_t selection = starbench::detail::selection_memory(threads);
    CHECK(static_cast<double>(measured) >= share * static_cast<double>(estimate - selection));
}

} // namespace

void* operator new(std::size_t size) { return counted_new(size, 0); }
void* operator new[](std::size_t size) { return counted_new(size, 0); }
void* operator new(std::size_t size, std::align_val_t alignment) {
    return counted_new(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
    return counted_new(size, static_cast<std::size_t>(alignment));
}
void operator delete(void* pointer) noexcept { counted_delete(pointer); }
void operator delete[](void* pointer) noexcept { counted_delete(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { counted_delete(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { counted_delete(pointer); }
void operator delete(void* pointer, std::align_val_t) noexcept { counted_delete(pointer); }
void operator delete[](void* pointer, std::align_val_t) noexcept { counted_delete(pointer); }
void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept {
    counted_delete(pointer);
}
void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept {
    counted_delete(pointer);
}

TEST_CASE("Finding star candidates holds what star_candidates_memory gives", "[frame_memory]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const bool holes : {false, true}) {
            Image image = star_frame(channels, 5);
            if (holes) {
                add_holes(image);
            }
            const std::size_t measured = peak_of([&] {
                const auto found =
                    starbench::detail::find_star_candidates(image, {}, on_threads(3));
                CHECK(found.parts.size() > 100);
            });
            INFO(channels << " channel(s), holes " << holes);
            check_estimate(measured,
                           starbench::detail::star_candidates_memory(
                               PlaneSize{.width = width, .height = height}, channels, holes, 3),
                           0.75, 3);
        }
    }
}

TEST_CASE("The PSF signal holds what psf_signal_memory gives", "[frame_memory]") {
    for (const std::size_t channels : {std::size_t{1}, std::size_t{3}}) {
        for (const bool holes : {false, true}) {
            Image image = star_frame(channels, 7);
            if (holes) {
                add_holes(image);
            }
            const std::size_t measured = peak_of([&] {
                const starbench::PsfSignal signal =
                    starbench::measure_psf_signal(image, {}, on_threads(3));
                CHECK(signal.channels.size() == channels);
            });
            INFO(channels << " channel(s), holes " << holes);
            check_estimate(measured,
                           starbench::detail::psf_signal_memory(width, height, channels, holes, 3),
                           0.75, 3);
        }
    }
}

TEST_CASE("The noise of a plane holds what noise_support_memory gives", "[frame_memory]") {
    for (const bool holes : {false, true}) {
        for (const unsigned threads : {1U, 4U}) {
            Image image = star_frame(1, 9);
            std::vector<std::uint8_t> usable;
            if (holes) {
                add_holes(image);
                usable = starbench::detail::finite_mask(image.plane(0));
            }
            const PlaneSize size{.width = width, .height = height};
            starbench::detail::NoiseWorkspace workspace;
            const std::size_t measured = peak_of([&] {
                const double sigma = starbench::detail::noise_sigma(
                    image.plane(0), size, usable, on_threads(threads), &workspace);
                CHECK(sigma > 0.0);
            });
            INFO("holes " << holes << ", threads " << threads);
            CHECK(measured <= starbench::detail::noise_support_memory(size, holes, threads));
        }
    }
}

TEST_CASE("Calibrating frames holds no more than the masters and the frames at once",
          "[frame_memory]") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::path(STARBENCH_TEST_OUTPUT_DIR) / "frame_memory";
    fs::remove_all(directory);
    fs::create_directories(directory);
    Image dark(width, height, 1);
    std::fill(dark.samples().begin(), dark.samples().end(), 0.01F);
    const fs::path dark_path = starbench::test::save_frame(dark, directory / "dark.fits");
    starbench::SaveOptions sixteen;
    sixteen.sample_format = starbench::SampleFormat::uint16;
    std::vector<fs::path> lights;
    for (unsigned k = 0; k < 4; ++k) {
        lights.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(star_frame(1, 20 + k), lights.back(), sixteen);
    }
    starbench::CalibrationOptions options;
    options.master_dark = dark_path;
    options.dark_scaling = starbench::DarkScaling::none;

    starbench::detail::CalibrationFrameShape shape;
    shape.width = width;
    shape.height = height;
    const std::size_t masters = width * height * sizeof(float);
    for (const unsigned at_once : {1U, 2U}) {
        shape.threads = at_once;
        const std::size_t frame = starbench::detail::calibration_frame_memory(shape);
        CHECK(starbench::detail::calibration_frames_at_once(
                  masters + at_once * frame, masters, frame, at_once, lights.size()) == at_once);
        starbench::CalibrationOutput output;
        output.directory = directory / ("out_" + std::to_string(at_once));
        output.memory_budget = masters + at_once * frame;
        starbench::CalibrationReport report;
        const std::size_t measured = peak_of([&] {
            report = starbench::calibrate_frames(lights, options, output, on_threads(at_once));
        });
        CHECK(report.calibrated == lights.size());
        CHECK(report.warnings.empty());
        INFO(at_once << " frame(s) at once, measured " << measured << " bytes, budget "
                     << output.memory_budget);
        // The report and the paths of the frames take a few kilobytes besides. Frames at once
        // need not reach their most at the same time.
        CHECK(measured <= output.memory_budget + 65536);
        CHECK(static_cast<double>(measured) >= 0.6 * static_cast<double>(masters + frame));
    }
}

TEST_CASE("Dark optimisation holds no more than optimisation_frame_size besides the light",
          "[frame_memory]") {
    // A dark of many warm pixels of distinct dark current, so that the fit with the neighbours
    // measures about a third of the samples and its working memory outweighs the frame of the
    // result: the most held while calibrating is within the copy of the light,
    // optimisation_frame_size and a few kilobytes of text.
    namespace fs = std::filesystem;
    const fs::path directory = fs::path(STARBENCH_TEST_OUTPUT_DIR) / "frame_memory_dark_fit";
    fs::remove_all(directory);
    fs::create_directories(directory);
    Image bias(width, height, 1);
    Image dark(width, height, 1);
    Image light(width, height, 1);
    std::uint64_t state = 12345;
    const auto uniform = [&state] {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(state >> 11) * 0x1.0p-53;
    };
    for (std::size_t i = 0; i < width * height; ++i) {
        const double current = uniform() < 0.3 ? 0.01 + 0.2 * uniform() : 0.001 * uniform();
        bias.samples()[i] = 0.02F;
        dark.samples()[i] = static_cast<float>(0.02 + current);
        light.samples()[i] = static_cast<float>(0.02 + 0.1 + 0.8 * current + 0.0005 * uniform());
    }
    starbench::CalibrationOptions options;
    options.master_bias = starbench::test::save_frame(bias, directory / "bias.fits");
    options.master_dark = starbench::test::save_frame(dark, directory / "dark.fits");
    options.measure_noise = false;
    const starbench::CalibrationMasters masters(options);
    const std::size_t estimate = masters.optimisation_frame_size();
    REQUIRE(estimate > 8 * width * height);
    starbench::FrameCalibration report;
    const std::size_t measured = peak_of([&] {
        Image image = light;
        report = masters.calibrate(image, "light", on_threads(2));
    });
    const std::size_t frame = width * height * sizeof(float);
    INFO("measured " << measured << " bytes, estimate " << estimate << " and the frame " << frame);
    CHECK(report.dark_scaling == starbench::DarkScaling::optimise);
    CHECK(std::abs(report.dark_scale - 0.8) < 0.01);
    CHECK(measured <= estimate + frame + 65536);
}

TEST_CASE("A budget below the masters and one frame calibrates one frame at a time",
          "[frame_memory]") {
    using Catch::Matchers::ContainsSubstring;
    CHECK(starbench::detail::calibration_frames_at_once(100, 400, 50, 8, 10) == 1);
    CHECK(starbench::detail::calibration_frames_at_once(1000, 400, 200, 8, 10) == 3);
    CHECK(starbench::detail::calibration_frames_at_once(10000, 400, 200, 8, 10) == 8);
    CHECK(starbench::detail::calibration_frames_at_once(10000, 400, 200, 8, 5) == 5);
    CHECK(starbench::detail::calibration_frames_at_once(10000, 400, 0, 0, 0) == 1);

    namespace fs = std::filesystem;
    const fs::path directory = fs::path(STARBENCH_TEST_OUTPUT_DIR) / "frame_memory_small";
    fs::remove_all(directory);
    fs::create_directories(directory);
    starbench::test::SyntheticSensor sensor{.width = 67, .height = 41};
    const fs::path dark = starbench::test::save_frame(
        starbench::test::synthetic_frame(sensor, 120.0, 0.0, 3), directory / "dark.fits");
    std::vector<fs::path> lights;
    for (unsigned k = 0; k < 3; ++k) {
        lights.push_back(starbench::test::save_frame(
            starbench::test::synthetic_frame(sensor, 120.0, 0.1, 30 + k),
            directory / ("light_" + std::to_string(k) + ".fits")));
    }
    starbench::CalibrationOptions options;
    options.master_dark = dark;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    output.memory_budget = 1;
    const auto report = starbench::calibrate_frames(lights, options, output, on_threads(2));
    CHECK(report.calibrated == lights.size());
    REQUIRE(report.warnings.size() == 1);
    CHECK_THAT(report.warnings.front(),
               ContainsSubstring("the memory budget of 1 MiB is less than the masters and one "
                                 "frame need") &&
                   ContainsSubstring("the frames are calibrated one at a time"));
}

TEST_CASE("A drizzle at scale 4 holds no more than drizzle_memory gives besides what it reads",
          "[frame_memory]") {
    namespace fs = std::filesystem;
    const fs::path directory = fs::path(STARBENCH_TEST_OUTPUT_DIR) / "frame_memory_drizzle";
    fs::remove_all(directory);
    fs::create_directories(directory);
    // Three colour frames of a quarter of the size, shifted by fractions of a pixel: at scale 4
    // the output's planes are far larger than all the frames together, so that one more of them
    // than drizzle_memory counts shows beside what the reading of the frames takes.
    constexpr std::size_t side_x = width / 4;
    constexpr std::size_t side_y = height / 4;
    starbench::RegistrationRecord record;
    record.reference_width = side_x;
    record.reference_height = side_y;
    const std::array<std::array<double, 2>, 3> shifts{{{0.0, 0.0}, {0.3, 0.6}, {0.7, 0.2}}};
    for (std::size_t k = 0; k < shifts.size(); ++k) {
        Image frame(side_x, side_y, 3);
        for (std::size_t c = 0; c < 3; ++c) {
            auto plane = frame.plane(c);
            for (std::size_t i = 0; i < plane.size(); ++i) {
                plane[i] = 0.1F + 0.01F * static_cast<float>((i * 7 + c + k) % 13);
            }
        }
        const fs::path path = starbench::test::save_frame(
            frame, directory / ("frame_" + std::to_string(k) + ".fits"));
        starbench::RecordedFrame entry;
        entry.input = path;
        entry.status = starbench::RegisteredFrame::Status::registered;
        entry.is_reference = k == 0;
        entry.width = side_x;
        entry.height = side_y;
        entry.transform = starbench::FrameTransform::identity();
        entry.transform.matrix[2] = shifts[k][0];
        entry.transform.matrix[5] = shifts[k][1];
        record.frames.push_back(entry);
        if (k == 0) {
            record.reference = path;
        }
    }
    const fs::path record_path = directory / "registration.json";
    starbench::write_registration_record(record, record_path);
    starbench::DrizzleOptions options;
    options.scale = 4.0;
    options.weight_map = true;
    options.integration.rejection = starbench::IntegrationRejection::none;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    options.integration.memory_budget = 1U << 20U;
    const std::size_t estimate =
        starbench::drizzle_memory(side_x, side_y, side_x, side_y, 3, false, options);
    const std::size_t output = 4 * side_x * 4 * side_y * 3 * sizeof(float);
    const std::size_t measured = peak_of([&] {
        const starbench::Drizzle result =
            starbench::drizzle_frames(record_path, options, on_threads(2));
        CHECK(result.image.width() == 4 * side_x);
        CHECK(result.weight_map.has_value());
    });
    // What the reading of the frames and their statistics take: a few frames.
    const std::size_t reading = 6 * side_x * side_y * 3 * sizeof(float);
    INFO("measured " << measured << " bytes, estimated " << estimate << ", an output plane set "
                     << output);
    CHECK(measured <= estimate + reading);
    CHECK(estimate + reading < 3 * output);
    CHECK(measured >= 2 * output);
}
