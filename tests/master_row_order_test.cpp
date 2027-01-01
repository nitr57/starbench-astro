// SPDX-License-Identifier: GPL-3.0-or-later

// Masters whose files do not say in which order their rows are stored: the hot pixels of the dark
// (engine/src/frames/master_row_order.h) and what calibrate_frames, combine_frames and
// cosmetic_correct_frames make of them.

#include "frame_test_support.h"
#include "frames/master_row_order.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/frame_combination.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using starbench::CalibrationOptions;
using starbench::CalibrationOutput;
using starbench::CalibrationReport;
using starbench::Image;
using starbench::RowOrder;
using starbench::detail::HotPixelsIn;

namespace {

std::optional<RowOrder> row_order_by_hot_pixels(const Image& dark, const Image& light,
                                                HotPixelsIn kind,
                                                const starbench::ExecutionContext& context) {
    return starbench::detail::row_order_by_hot_pixels(dark, std::span(&light, 1), kind, context);
}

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

double largest_difference(const Image& a, const Image& b) {
    REQUIRE(a.sample_count() == b.sample_count());
    double largest = 0.0;
    for (std::size_t i = 0; i < a.sample_count(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(a.samples()[i]) -
                                             static_cast<double>(b.samples()[i])));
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
    CHECK(row_order_by_hot_pixels(dark, light, HotPixelsIn::raw_frames, {}) == RowOrder::top_down);
    CHECK(row_order_by_hot_pixels(turned(dark), light, HotPixelsIn::raw_frames, {}) ==
          RowOrder::bottom_up);
    starbench::ExecutionContext one_thread;
    one_thread.thread_limit = 1;
    CHECK(row_order_by_hot_pixels(turned(dark), light, HotPixelsIn::raw_frames, one_thread) ==
          RowOrder::bottom_up);

    SECTION("in data numbers and free of the bias as well") {
        const Image current = image_of(
            [](std::size_t x, std::size_t y) { return 65535.0 * (dark_current(x, y) - 0.001); });
        CHECK(row_order_by_hot_pixels(current, light, HotPixelsIn::raw_frames, {}) ==
              RowOrder::top_down);
        CHECK(row_order_by_hot_pixels(turned(current), light, HotPixelsIn::raw_frames, {}) ==
              RowOrder::bottom_up);
    }
    SECTION("in a calibrated light, where too much was subtracted or only the noise is left") {
        const Image holes =
            image_of([](std::size_t x,
                        std::size_t y) { return sky * flat(x, y) - (hot(x, y) ? 0.01 : 0.0); },
                     0.002);
        std::mt19937 random(8);
        const Image noisy = image_of(
            [&](std::size_t x, std::size_t y) {
                const double part = static_cast<double>(random()) / 4294967296.0 - 0.5;
                return sky * flat(x, y) + (hot(x, y) ? 0.03 * part : 0.0);
            },
            0.002);
        // Repaired: the pixel has the median of its neighbours.
        Image repaired =
            image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); }, 0.002);
        for (std::size_t y = 2; y + 2 < height; ++y) {
            for (std::size_t x = 2; x + 2 < width; ++x) {
                if (hot(x, y)) {
                    std::vector<double> ring;
                    for (const std::size_t ny : {y - 2, y, y + 2}) {
                        for (const std::size_t nx : {x - 2, x, x + 2}) {
                            if (nx != x || ny != y) {
                                ring.push_back(repaired.at(nx, ny));
                            }
                        }
                    }
                    repaired.at(x, y) = static_cast<float>(starbench::test::median_of(ring));
                }
            }
        }
        for (const Image& calibrated : {holes, noisy, repaired}) {
            constexpr auto kind = HotPixelsIn::calibrated_frames;
            CHECK(row_order_by_hot_pixels(dark, calibrated, kind, {}) == RowOrder::top_down);
            CHECK(row_order_by_hot_pixels(turned(dark), calibrated, kind, {}) ==
                  RowOrder::bottom_up);
        }
        CHECK(row_order_by_hot_pixels(dark, light, HotPixelsIn::calibrated_frames, {}) ==
              RowOrder::top_down);

        // Repaired with the master the wrong way up: the real hot pixels are still there.
        const auto smooth = [](std::size_t x, std::size_t y) { return sky * flat(x, y); };
        Image repaired_elsewhere = noisy;
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                if (hot(x, height - 1 - y) && !hot(x, y)) {
                    repaired_elsewhere.at(x, y) = static_cast<float>(smooth(x, y));
                }
            }
        }
        CHECK(row_order_by_hot_pixels(dark, repaired_elsewhere, HotPixelsIn::calibrated_frames,
                                      {}) == RowOrder::top_down);
        CHECK(row_order_by_hot_pixels(turned(dark), repaired_elsewhere,
                                      HotPixelsIn::calibrated_frames, {}) == RowOrder::bottom_up);
    }
    SECTION("not where the light shows none") {
        const Image calibrated =
            image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); }, 0.002);
        CHECK(row_order_by_hot_pixels(dark, calibrated, HotPixelsIn::raw_frames, {}) ==
              std::nullopt);
        CHECK(row_order_by_hot_pixels(turned(dark), calibrated, HotPixelsIn::raw_frames, {}) ==
              std::nullopt);
    }
    SECTION("not from hot columns, which lie the same in both orders") {
        const auto columns = [](std::size_t x, std::size_t y) {
            return bias(x, y) + (x % 40 == 7 ? 0.05 : 0.0);
        };
        CHECK(row_order_by_hot_pixels(image_of(columns), image_of(columns, 0.002),
                                      HotPixelsIn::raw_frames, {}) == std::nullopt);
    }
    SECTION("not from images of different sizes, or without samples") {
        CHECK(row_order_by_hot_pixels(dark, Image(width, height - 1, 1), HotPixelsIn::raw_frames,
                                      {}) == std::nullopt);
        CHECK(row_order_by_hot_pixels(Image(), Image(), HotPixelsIn::raw_frames, {}) ==
              std::nullopt);
        const Image missing = image_of([](std::size_t, std::size_t) { return std::nan(""); });
        CHECK(row_order_by_hot_pixels(missing, light, HotPixelsIn::raw_frames, {}) == std::nullopt);
        CHECK(row_order_by_hot_pixels(dark, missing, HotPixelsIn::raw_frames, {}) == std::nullopt);
    }
}

TEST_CASE("Uneven noise does not say which way up a master lies", "[calibration][row_order]") {
    // 2,000 to 15,000 defects, and lights that show none of them but have more noise at the top or
    // in every second row, as towards a bright horizon and in the colours of a raw frame.
    constexpr std::size_t side = 400;
    std::mt19937 random(12);
    const auto part = [&] { return static_cast<double>(random()) / 4294967296.0 - 0.5; };
    const auto make = [&](const auto& value) {
        Image image(side, side, 1);
        for (std::size_t y = 0; y < side; ++y) {
            for (std::size_t x = 0; x < side; ++x) {
                image.at(x, y) = static_cast<float>(value(x, y));
            }
        }
        return image;
    };
    // A dark whose hot pixels lie in the lower half, where the amplifier glows, and a defect map,
    // whose defects are all of one strength.
    const Image glowing = make([&](std::size_t, std::size_t y) {
        return 0.02 + 0.0001 * part() +
               (y > side / 2 && random() % 40 == 0 ? 0.01 + 0.01 * part() : 0.0);
    });
    const Image even_rows = make([&](std::size_t, std::size_t y) {
        return 0.02 + 0.0001 * part() + (y % 2 == 0 && random() % 40 == 0 ? 0.01 : 0.0);
    });
    const Image map =
        make([&](std::size_t, std::size_t) { return random() % 11 == 0 ? 1.0 : 0.0; });
    const Image towards_horizon = make([&](std::size_t, std::size_t y) {
        return 0.1 + (0.02 - 0.015 * static_cast<double>(y) / side) * part();
    });
    const Image two_colours = make([&](std::size_t, std::size_t y) {
        return (y % 2 == 0 ? 0.1 : 0.3) + (y % 2 == 0 ? 0.01 : 0.03) * part();
    });
    for (const HotPixelsIn kind : {HotPixelsIn::raw_frames, HotPixelsIn::calibrated_frames}) {
        CAPTURE(kind == HotPixelsIn::raw_frames);
        for (const Image* master : {&glowing, &even_rows, &map}) {
            for (const Image* light : {&towards_horizon, &two_colours}) {
                CHECK(row_order_by_hot_pixels(*master, *light, kind, {}) == std::nullopt);
                CHECK(row_order_by_hot_pixels(turned(*master), *light, kind, {}) == std::nullopt);
            }
        }
    }
    // Holes show all the same, also if only the lower half of the image has them: the defects of a
    // map are taken from the whole image.
    Image holes = towards_horizon;
    for (std::size_t y = side / 2; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            holes.at(x, y) -= 0.05F * map.at(x, y);
        }
    }
    CHECK(row_order_by_hot_pixels(map, holes, HotPixelsIn::calibrated_frames, {}) ==
          RowOrder::top_down);
    CHECK(row_order_by_hot_pixels(turned(map), holes, HotPixelsIn::calibrated_frames, {}) ==
          RowOrder::bottom_up);
}

TEST_CASE("The cold pixels of a defect map tell as well as hot ones", "[calibration][row_order]") {
    const Image map = image_of([](std::size_t x, std::size_t y) { return hot(x, y) ? 1.0 : 0.0; });
    const Image light = image_of(
        [](std::size_t x, std::size_t y) { return sky * flat(x, y) * (hot(x, y) ? 0.9 : 1.0); },
        0.002);
    // Half of them hot, half cold: the signs cancel.
    const Image both = image_of(
        [](std::size_t x, std::size_t y) {
            return sky * flat(x, y) * (hot(x, y) ? (x % 2 == 0 ? 0.9 : 1.1) : 1.0);
        },
        0.002);
    for (const HotPixelsIn kind : {HotPixelsIn::raw_frames, HotPixelsIn::calibrated_frames}) {
        for (const Image& frame : {light, both}) {
            CHECK(row_order_by_hot_pixels(map, frame, kind, {}) == RowOrder::top_down);
            CHECK(row_order_by_hot_pixels(turned(map), frame, kind, {}) == RowOrder::bottom_up);
        }
    }
}

TEST_CASE("Hot pixels weaker than the noise of a raw light still decide",
          "[calibration][row_order]") {
    constexpr std::size_t side = 400;
    std::mt19937 random(4);
    const auto part = [&] { return static_cast<double>(random()) / 4294967296.0 - 0.5; };
    Image dark(side, side, 1);
    Image light(side, side, 1);
    for (std::size_t i = 0; i < dark.sample_count(); ++i) {
        const bool is_hot = random() % 50 == 0;
        dark.samples()[i] = static_cast<float>(0.02 + 0.0001 * part() + (is_hot ? 0.005 : 0.0));
        // The noise has a standard deviation of 0.01 / sqrt(12) = 0.0029.
        light.samples()[i] = static_cast<float>(0.1 + 0.01 * part() + (is_hot ? 0.0014 : 0.0));
    }
    CHECK(row_order_by_hot_pixels(dark, light, HotPixelsIn::raw_frames, {}) == RowOrder::top_down);
    CHECK(row_order_by_hot_pixels(turned(dark), light, HotPixelsIn::raw_frames, {}) ==
          RowOrder::bottom_up);
}

TEST_CASE("Calibrated frames tell together which way up a master lies",
          "[calibration][row_order]") {
    // Calibrated under a bright sky: a little more noise is all that is left of the hot pixels.
    constexpr std::size_t side = 400;
    std::mt19937 random(6);
    const auto part = [&] { return static_cast<double>(random()) / 4294967296.0 - 0.5; };
    Image dark(side, side, 1);
    for (float& sample : dark.samples()) {
        sample = static_cast<float>(0.02 + 0.0001 * part() + (random() % 50 == 0 ? 0.01 : 0.0));
    }
    // What the frames have in common beside the hot pixels, such as the pattern of the sensor.
    Image pattern(side, side, 1);
    for (float& sample : pattern.samples()) {
        sample = static_cast<float>(0.02 * part());
    }
    const auto frames = [&](double more_noise) {
        std::vector<Image> made;
        for (int k = 0; k < 12; ++k) {
            Image frame(side, side, 1);
            for (std::size_t i = 0; i < frame.sample_count(); ++i) {
                const double noise = dark.samples()[i] > 0.025F ? more_noise : 1.0;
                frame.samples()[i] =
                    static_cast<float>(0.1 + pattern.samples()[i] + 0.02 * noise * part());
            }
            made.push_back(std::move(frame));
        }
        return made;
    };
    constexpr auto kind = HotPixelsIn::calibrated_frames;
    const std::vector<Image> noisier = frames(1.25);
    CHECK(row_order_by_hot_pixels(dark, noisier[0], kind, {}) == std::nullopt);
    CHECK(starbench::detail::row_order_by_hot_pixels(dark, noisier, kind, {}) ==
          RowOrder::top_down);
    CHECK(starbench::detail::row_order_by_hot_pixels(turned(dark), noisier, kind, {}) ==
          RowOrder::bottom_up);
    // The same pattern in every frame does not count for more.
    const std::vector<Image> even = frames(1.0);
    CHECK(starbench::detail::row_order_by_hot_pixels(dark, even, kind, {}) == std::nullopt);
    CHECK(starbench::detail::row_order_by_hot_pixels(dark, std::vector<Image>(12, even[0]), kind,
                                                     {}) == std::nullopt);

    // A dark of one channel in frames of three.
    Image colour(side, side, 3);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < side * side; ++i) {
            colour.plane(c)[i] = noisier[c].samples()[i] + 0.5F * (dark.samples()[i] - 0.02F);
        }
    }
    CHECK(row_order_by_hot_pixels(turned(dark), colour, kind, {}) == RowOrder::bottom_up);
}

TEST_CASE("Cosmetic correction says if the order of a dark stays open",
          "[cosmetic_correction][row_order]") {
    const auto directory = starbench::test::fresh_directory("row_order_open");
    const std::vector<std::filesystem::path> frames{
        write(image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); }, 0.002),
              directory / "clean.fits", RowOrder::top_down, Record::top_down)};
    starbench::CosmeticOutput output;
    output.directory = directory / "results";
    output.overwrite = true;
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    constexpr const char* open = "its hot pixels do not show in the frames: its rows are read from "
                                 "the top down, which may be the wrong way up";
    options.master_dark =
        write(dark_frame(), directory / "dark.fits", RowOrder::bottom_up, Record::none);
    CHECK(count_of(starbench::cosmetic_correct_frames(frames, options, output).sources.warnings,
                   open) == 1);
    options.master_dark =
        write(dark_frame(), directory / "recorded.fits", RowOrder::top_down, Record::top_down);
    CHECK(count_of(starbench::cosmetic_correct_frames(frames, options, output).sources.warnings,
                   open) == 0);
}

TEST_CASE("Repaired pixels tell the order only with a warning",
          "[cosmetic_correction][row_order]") {
    // Corrected before with the same dark: the pixels are smoother than their neighbours.
    const auto directory = starbench::test::fresh_directory("row_order_repaired");
    Image frame = image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); }, 0.002);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            if (hot(x, y)) {
                frame.at(x, y) = static_cast<float>(sky * flat(x, y));
            }
        }
    }
    starbench::CosmeticCorrectionOptions options;
    options.detect = false;
    options.master_dark =
        write(dark_frame(), directory / "dark.fits", RowOrder::bottom_up, Record::none);
    const auto sources = starbench::cosmetic_defects(options, frame);
    CHECK(options.io.row_orders.at(*options.master_dark) == RowOrder::bottom_up);
    CHECK(count_of(sources.warnings,
                   "only pixels repaired before show it in the image: its rows are "
                   "read from the bottom up, which may be the wrong way up") == 1);
}

TEST_CASE("Partly hot columns do not outvote single hot pixels", "[calibration][row_order]") {
    // 60 hot pixels, and 3 columns whose upper half is hot. In the light the columns have a pattern
    // of their own, by which the mirrored half stands out as well.
    constexpr std::size_t side = 400;
    std::mt19937 random(3);
    const auto part = [&] { return static_cast<double>(random()) / 4294967296.0 - 0.5; };
    Image dark(side, side, 1);
    Image light(side, side, 1);
    for (std::size_t y = 0; y < side; ++y) {
        for (std::size_t x = 0; x < side; ++x) {
            const bool column = x == 61 || x == 200 || x == 333;
            const bool single = random() % 2600 == 0;
            const double current = single || (column && y < side / 2) ? 0.01 : 0.0;
            dark.at(x, y) = static_cast<float>(0.02 + 0.0001 * part() + current);
            light.at(x, y) = static_cast<float>(0.2 + 0.01 * part() + (single ? 0.02 : 0.0) -
                                                (column && y >= side / 2 ? 0.02 : 0.0));
        }
    }
    CHECK(row_order_by_hot_pixels(dark, light, HotPixelsIn::raw_frames, {}) != RowOrder::bottom_up);
    CHECK(row_order_by_hot_pixels(turned(dark), light, HotPixelsIn::raw_frames, {}) !=
          RowOrder::top_down);
}

TEST_CASE("A TIFF master is not turned, and nothing says it is", "[calibration][row_order]") {
    if (!starbench::format_writable(starbench::FileFormat::tiff)) {
        SKIP("this build has no TIFF support");
    }
    const auto directory = starbench::test::fresh_directory("row_order_tiff");
    const std::vector<std::filesystem::path> lights{
        write(light_frame(), directory / "light.fits", RowOrder::bottom_up, Record::bottom_up)};
    CalibrationOptions options;
    options.master_dark = directory / "dark.tif";
    starbench::SaveOptions save;
    save.sample_format = starbench::SampleFormat::float32;
    starbench::save_image(dark_frame(), *options.master_dark, save);
    const CalibrationReport report = calibrate(lights[0], options, directory);
    CHECK(count_of(report.warnings, "are read from the bottom up") == 0);
    const Image result = starbench::load_image(report.frames[0].output);
    CHECK_FALSE(history_contains(result, "rows read from the bottom up"));
    CHECK(largest_error(result) < 0.1);
}

TEST_CASE("A light that does not tell is passed over, and a defect map tells without a dark",
          "[calibration][row_order]") {
    const auto directory = starbench::test::fresh_directory("row_order_probes");
    const std::vector<std::filesystem::path> lights{
        write(image_of([](std::size_t, std::size_t) { return 0.1; }), directory / "empty.fits",
              RowOrder::top_down, Record::top_down),
        write(light_frame(), directory / "light.fits", RowOrder::top_down, Record::top_down)};
    CalibrationOutput output;
    output.directory = directory / "results";
    output.existing = starbench::ExistingResults::replace;

    CalibrationOptions options;
    options.master_dark =
        write(dark_frame(), directory / "dark.fits", RowOrder::bottom_up, Record::none);
    CHECK(count_of(starbench::calibrate_frames(lights, options, output).warnings,
                   "as the hot pixels of the master dark lie in the lights") == 1);

    // The dark records its order; the map does not.
    options.master_dark =
        write(dark_frame(), directory / "recorded.fits", RowOrder::top_down, Record::top_down);
    options.defect_map =
        write(image_of([](std::size_t x, std::size_t y) { return hot(x, y) ? 1.0 : 0.0; }),
              directory / "map.fits", RowOrder::bottom_up, Record::none);
    const auto warnings = starbench::calibrate_frames(lights, options, output).warnings;
    CHECK(count_of(warnings,
                   "map.fits are read from the bottom up, as the hot pixels of the defect "
                   "map lie in the lights") == 1);
    CHECK(count_of(warnings, "recorded.fits are read") == 0);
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

TEST_CASE("Combining frames turns a master to subtract that does not record its order",
          "[frame_combination][row_order]") {
    const auto directory = starbench::test::fresh_directory("combine_row_order");
    const Image light = light_frame();
    Image expected = light;
    const Image dark = dark_frame();
    for (std::size_t i = 0; i < expected.sample_count(); ++i) {
        expected.samples()[i] -= dark.samples()[i];
    }
    for (const RowOrder frame_order : {RowOrder::top_down, RowOrder::bottom_up}) {
        const Record record =
            frame_order == RowOrder::bottom_up ? Record::bottom_up : Record::top_down;
        std::vector<std::filesystem::path> frames;
        for (const char* name : {"a.fits", "b.fits", "c.fits"}) {
            frames.push_back(write(light, directory / name, frame_order, record));
        }
        for (const RowOrder master_order : {RowOrder::top_down, RowOrder::bottom_up}) {
            CAPTURE(frame_order == RowOrder::bottom_up, master_order == RowOrder::bottom_up);
            const bool from_below = master_order == RowOrder::bottom_up;
            starbench::FrameCombinationOptions options;
            options.rejection = starbench::FrameRejection::none;
            options.subtract = write(dark, directory / "dark.fits", master_order, Record::none);
            const auto combined = starbench::combine_frames(frames, options);
            CHECK(largest_difference(combined.image, expected) < 1e-6);
            CHECK(count_of(combined.report.warnings,
                           "are read from the bottom up, as the hot pixels of the master to "
                           "subtract lie in the frames") == (from_below ? 1U : 0U));
            CHECK(history_contains(combined.image, "rows read from the bottom up") == from_below);
        }
        // A bias has no hot pixels to tell: it is stored as the frames are.
        starbench::FrameCombinationOptions options;
        options.rejection = starbench::FrameRejection::none;
        const Image level = image_of(bias);
        options.subtract = write(level, directory / "bias.fits", frame_order, Record::none);
        const auto combined = starbench::combine_frames(frames, options);
        Image less = light;
        for (std::size_t i = 0; i < less.sample_count(); ++i) {
            less.samples()[i] -= level.samples()[i];
        }
        CHECK(largest_difference(combined.image, less) < 1e-6);
        CHECK(count_of(combined.report.warnings, "as those of the frames are stored") ==
              (frame_order == RowOrder::bottom_up ? 1U : 0U));
    }
}

TEST_CASE("Cosmetic correction turns a dark or a map that does not record its order",
          "[cosmetic_correction][row_order]") {
    const auto directory = starbench::test::fresh_directory("cosmetic_row_order");
    // A calibrated light whose dark fitted badly: what is left of the hot pixels.
    const Image light = image_of(
        [](std::size_t x, std::size_t y) { return sky * flat(x, y) + (hot(x, y) ? 0.02 : 0.0); },
        0.002);
    const Image clean = image_of([](std::size_t x, std::size_t y) { return sky * flat(x, y); });
    const Image map = image_of([](std::size_t x, std::size_t y) { return hot(x, y) ? 1.0 : 0.0; });
    const std::vector<std::filesystem::path> frames{
        write(light, directory / "light.fits", RowOrder::top_down, Record::top_down)};
    starbench::CosmeticOutput output;
    output.directory = directory / "results";
    output.overwrite = true;
    for (const bool from_map : {false, true}) {
        for (const RowOrder order : {RowOrder::top_down, RowOrder::bottom_up}) {
            CAPTURE(from_map, order == RowOrder::bottom_up);
            const bool from_below = order == RowOrder::bottom_up;
            starbench::CosmeticCorrectionOptions options;
            options.detect = false;
            const auto source = write(from_map ? map : dark_frame(), directory / "source.fits",
                                      order, Record::none);
            (from_map ? options.defect_map : options.master_dark) = source;
            const auto report = starbench::cosmetic_correct_frames(frames, options, output);
            REQUIRE(report.corrected == 1);
            const Image result = starbench::load_image(report.frames[0].output);
            CHECK(largest_difference(result, clean) < 0.01);
            CHECK(count_of(report.sources.warnings,
                           from_map ? "as the hot pixels of the defect map lie in the frames"
                                    : "as the hot pixels of the master dark lie in the frames") ==
                  (from_below ? 1U : 0U));
            CHECK(history_contains(result, "rows read from the bottom up") == from_below);

            // The same for an image in memory.
            Image image = light;
            const auto sources = starbench::cosmetic_defects(options, image);
            CHECK(options.io.row_orders.at(source) == order);
            CHECK(count_of(sources.warnings, " lie in the image: the file does not record") ==
                  (from_below ? 1U : 0U));
            starbench::cosmetic_correct_image(image, &sources.map, options);
            CHECK(largest_difference(image, clean) < 0.01);
            CHECK(history_contains(image, "rows read from the bottom up") == from_below);
        }
    }
}
