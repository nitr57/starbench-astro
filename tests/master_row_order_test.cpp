// SPDX-License-Identifier: GPL-3.0-or-later

// Masters whose files do not say in which order their rows are stored: the hot pixels of the dark
// (engine/src/frames/master_row_order.h) and what calibrate_frames makes of them.

#include "frame_test_support.h"
#include "frames/master_row_order.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CalibrationReport;
using starbench::Image;
using starbench::RowOrder;
using starbench::detail::row_order_by_hot_pixels;

namespace {

constexpr std::size_t width = 160;
constexpr std::size_t height = 120;

bool hot(std::size_t x, std::size_t y) { return (x * 31 + y * 57 + x * y * 3) % 149 == 0; }

double bias(std::size_t x, std::size_t y) {
    return 0.03 + 0.0003 * static_cast<double>((x * 5 + y * 11) % 7);
}

double dark_current(std::size_t x, std::size_t y) {
    return hot(x, y) ? 0.05 + 0.001 * static_cast<double>((x + y) % 40) : 0.001;
}

/// Brighter at the top than at the bottom.
double flat(std::size_t x, std::size_t y) {
    return 1.0 - 0.3 * static_cast<double>(y) / height - 0.05 * static_cast<double>(x) / width;
}

constexpr double sky = 0.2;

template <typename Value> Image image_of(const Value& value, double noise = 0.0) {
    std::mt19937 random(3);
    Image image(width, height, 1);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            // Evenly spread noise, the same with every standard library.
            const double part = static_cast<double>(random()) / 4294967296.0 - 0.5;
            image.at(x, y) = static_cast<float>(value(x, y) + noise * part);
        }
    }
    return image;
}

Image turned(const Image& image) {
    Image result = image;
    for (std::size_t c = 0; c < image.channels(); ++c) {
        for (std::size_t y = 0; y < image.height(); ++y) {
            for (std::size_t x = 0; x < image.width(); ++x) {
                result.at(x, y, c) = image.at(x, image.height() - 1 - y, c);
            }
        }
    }
    return result;
}

/// What the file says of its rows.
enum class Record { top_down, bottom_up, none };

/// Writes an image, given with its top row first, with its rows stored in the order and the
/// record given.
std::filesystem::path write(const Image& image, const std::filesystem::path& path, RowOrder stored,
                            Record record) {
    starbench::save_image(stored == RowOrder::bottom_up ? turned(image) : image, path);
    if (record == Record::top_down) {
        return path;
    }
    std::string bytes = starbench::test::read_file(path);
    const std::size_t at = bytes.find("ROWORDER= 'TOP-DOWN'");
    REQUIRE(at != std::string::npos);
    if (record == Record::bottom_up) {
        std::string card = "ROWORDER= 'BOTTOM-UP'";
        card.resize(80, ' ');
        bytes.replace(at, 80, card);
    } else {
        bytes.replace(at, 8, "MADE-UP ");
    }
    starbench::test::write_file(path, bytes);
    return path;
}

Image light_frame() {
    return image_of(
        [](std::size_t x, std::size_t y) {
            return bias(x, y) + dark_current(x, y) + sky * flat(x, y);
        },
        0.002);
}

Image dark_frame() {
    return image_of([](std::size_t x, std::size_t y) { return bias(x, y) + dark_current(x, y); });
}

Image flat_frame() {
    return image_of([](std::size_t x, std::size_t y) { return 0.5 * flat(x, y); });
}

/// The largest distance of a calibrated frame from the sky it should show.
double largest_error(const Image& image) {
    const double level = [&] {
        std::vector<double> values(image.samples().begin(), image.samples().end());
        return starbench::test::median_of(values);
    }();
    double largest = 0.0;
    for (const float sample : image.samples()) {
        largest = std::max(largest, std::abs(static_cast<double>(sample) - level));
    }
    return largest;
}

CalibrationReport calibrate(const std::filesystem::path& light, const CalibrationOptions& options,
                            const std::filesystem::path& directory) {
    CalibrationOutput output;
    output.directory = directory / "results";
    output.existing = starbench::ExistingResults::replace;
    const std::vector<std::filesystem::path> lights{light};
    CalibrationReport report = starbench::calibrate_frames(lights, options, output);
    REQUIRE(report.frames.size() == 1);
    REQUIRE(report.frames[0].status == starbench::CalibratedFrame::Status::calibrated);
    return report;
}

std::size_t count_of(const std::vector<std::string>& messages, std::string_view text) {
    return static_cast<std::size_t>(
        std::count_if(messages.begin(), messages.end(), [&](const std::string& message) {
            return message.find(text) != std::string::npos;
        }));
}

bool history_contains(const Image& image, std::string_view text) {
    return std::any_of(image.metadata().keywords.begin(), image.metadata().keywords.end(),
                       [&](const starbench::HeaderKeyword& keyword) {
                           return keyword.name == "HISTORY" &&
                                  keyword.comment.find(text) != std::string::npos;
                       });
}

} // namespace

TEST_CASE("The hot pixels say which way up a master dark lies", "[calibration][row_order]") {
    const Image light = light_frame();
    const Image dark = dark_frame();
    CHECK(row_order_by_hot_pixels(dark, light, {}) == RowOrder::top_down);
    CHECK(row_order_by_hot_pixels(turned(dark), light, {}) == RowOrder::bottom_up);
    starbench::ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    CHECK(row_order_by_hot_pixels(turned(dark), light, one_thread) == RowOrder::bottom_up);

    SECTION("in data numbers and free of the bias as well") {
        const Image current = image_of(
            [](std::size_t x, std::size_t y) { return 65535.0 * (dark_current(x, y) - 0.001); });
        CHECK(row_order_by_hot_pixels(current, light, {}) == RowOrder::top_down);
        CHECK(row_order_by_hot_pixels(turned(current), light, {}) == RowOrder::bottom_up);
    }
    SECTION("not where the light shows none") {
        const Image calibrated =
            image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); }, 0.002);
        CHECK(row_order_by_hot_pixels(dark, calibrated, {}) == std::nullopt);
        CHECK(row_order_by_hot_pixels(turned(dark), calibrated, {}) == std::nullopt);
    }
    SECTION("not from hot columns, which lie the same in both orders") {
        const auto columns = [](std::size_t x, std::size_t y) {
            return bias(x, y) + (x % 40 == 7 ? 0.05 : 0.0);
        };
        CHECK(row_order_by_hot_pixels(image_of(columns), image_of(columns, 0.002), {}) ==
              std::nullopt);
    }
    SECTION("not from images of different sizes, or without samples") {
        CHECK(row_order_by_hot_pixels(dark, Image(width, height - 1, 1), {}) == std::nullopt);
        CHECK(row_order_by_hot_pixels(Image(), Image(), {}) == std::nullopt);
        const Image missing = image_of([](std::size_t, std::size_t) { return std::nan(""); });
        CHECK(row_order_by_hot_pixels(missing, light, {}) == std::nullopt);
        CHECK(row_order_by_hot_pixels(dark, missing, {}) == std::nullopt);
    }
}

TEST_CASE("Calibration turns masters whose files do not record the order of their rows",
          "[calibration][row_order]") {
    const auto directory = starbench::test::fresh_directory("calibration_row_order");
    // The light and the masters stored in either order; only the light says so.
    for (const RowOrder light_order : {RowOrder::top_down, RowOrder::bottom_up}) {
        for (const RowOrder master_order : {RowOrder::top_down, RowOrder::bottom_up}) {
            CAPTURE(light_order == RowOrder::bottom_up, master_order == RowOrder::bottom_up);
            const auto light =
                write(light_frame(), directory / "light.fits", light_order,
                      light_order == RowOrder::bottom_up ? Record::bottom_up : Record::top_down);
            CalibrationOptions options;
            options.master_dark =
                write(dark_frame(), directory / "dark.fits", master_order, Record::none);
            options.master_flat =
                write(flat_frame(), directory / "flat.fits", master_order, Record::none);
            const CalibrationReport report = calibrate(light, options, directory);
            const Image result = starbench::load_image(report.frames[0].output);
            CHECK(largest_error(result) < 0.003);
            const bool from_below = master_order == RowOrder::bottom_up;
            CHECK(count_of(report.warnings,
                           "are read from the bottom up, as the hot pixels of the master dark") ==
                  (from_below ? 2U : 0U));
            CHECK(count_of(report.warnings, "ROWORDER") == (from_below ? 2U : 0U));
            CHECK(history_contains(result, "rows read from the bottom up") == from_below);
        }
    }
}

TEST_CASE("Without hot pixels to tell, masters are taken to be stored as the lights are",
          "[calibration][row_order]") {
    const auto directory = starbench::test::fresh_directory("calibration_row_order_flat");
    Image light = image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); });
    Image master = flat_frame();
    for (Image* image : {&light, &master}) {
        image->metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
    }
    CalibrationOptions options;
    // The flat is scaled for each colour by itself, and the means of the colours differ by less
    // than a thousandth; upside down the flat would leave 0.06.
    SECTION("stored from the bottom up, as the light says of itself") {
        options.master_flat =
            write(master, directory / "flat.fits", RowOrder::bottom_up, Record::none);
        const CalibrationReport report = calibrate(
            write(light, directory / "light.fits", RowOrder::bottom_up, Record::bottom_up), options,
            directory);
        CHECK(largest_error(starbench::load_image(report.frames[0].output)) < 1e-3);
        CHECK(count_of(report.warnings, "as those of the lights are stored") == 1);
        // The colours of the flat are read by the same order.
        CHECK(count_of(report.frames[0].calibration.warnings, "CFA pattern") == 0);
    }
    SECTION("a master that records its order is read as it says") {
        options.master_flat =
            write(master, directory / "flat.fits", RowOrder::top_down, Record::top_down);
        const CalibrationReport report = calibrate(
            write(light, directory / "light.fits", RowOrder::bottom_up, Record::bottom_up), options,
            directory);
        CHECK(largest_error(starbench::load_image(report.frames[0].output)) < 1e-3);
        CHECK(count_of(report.warnings, "ROWORDER") == 0);
    }
    SECTION("from the top where the light does not say it either") {
        options.master_flat =
            write(master, directory / "flat.fits", RowOrder::top_down, Record::none);
        const CalibrationReport report =
            calibrate(write(light, directory / "light.fits", RowOrder::top_down, Record::none),
                      options, directory);
        CHECK(largest_error(starbench::load_image(report.frames[0].output)) < 1e-3);
        CHECK(count_of(report.warnings, "ROWORDER") == 0);
    }
}

TEST_CASE("An order given for a master is kept", "[calibration][row_order]") {
    const auto directory = starbench::test::fresh_directory("calibration_row_order_given");
    const auto path =
        write(dark_frame(), directory / "dark.fits", RowOrder::bottom_up, Record::none);
    starbench::FrameIO io;
    CHECK(io.inspect(path).row_order == std::nullopt);
    io.row_orders[path] = RowOrder::bottom_up;
    CHECK(io.inspect(path).row_order == RowOrder::bottom_up);
    const Image upright = dark_frame();
    CHECK(std::ranges::equal(io.load(path).samples(), upright.samples()));
    Image storage;
    CHECK(std::ranges::equal(io.read(path, storage).samples(), upright.samples()));
    // A file that records its order is read as it says.
    const auto recorded =
        write(dark_frame(), directory / "recorded.fits", RowOrder::top_down, Record::top_down);
    io.row_orders[recorded] = RowOrder::bottom_up;
    CHECK(io.inspect(recorded).row_order == RowOrder::top_down);
    CHECK(std::ranges::equal(io.load(recorded).samples(), upright.samples()));

    CalibrationOptions options;
    options.master_dark = path;
    options.io.row_orders[path] = RowOrder::top_down;
    const auto light =
        write(light_frame(), directory / "light.fits", RowOrder::top_down, Record::top_down);
    const CalibrationReport report = calibrate(light, options, directory);
    CHECK(largest_error(starbench::load_image(report.frames[0].output)) > 0.03);
    CHECK(count_of(report.warnings, "ROWORDER") == 0);
}
