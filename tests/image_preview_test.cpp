// SPDX-License-Identifier: GPL-3.0-or-later

// ImagePreviewReader (starbench/image_preview.h): the reduced copy of an image file takes the
// middle pixel of every block of step x step pixels, a mosaic the mean of a cell of 2 x 2 at the
// start of every block, with the samples of load_image; only the rows taken are read where the
// file allows it, and a read can be stopped between rows.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/image_preview.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>

using starbench::FileFormat;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImagePreviewReader;
using starbench::PreviewOptions;
using starbench::SampleFormat;
using starbench::SaveOptions;

namespace {

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

/// An image whose every sample says where it is: (x + 1000 y + 100000 c) / 1e9, so that a
/// sample of the copy names the pixel it came from.
Image addressed(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    for (std::size_t c = 0; c < channels; ++c) {
        for (std::size_t y = 0; y < height; ++y) {
            for (std::size_t x = 0; x < width; ++x) {
                image.at(x, y, c) =
                    static_cast<float>(static_cast<double>(x + 1000 * y + 100000 * c) / 1e9);
            }
        }
    }
    return image;
}

/// Checks that the copy holds pixel (i * step + offset, j * step + offset) of the whole image.
void check_taken(const Image& copy, const Image& whole, std::size_t step, std::size_t offset) {
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < whole.channels(); ++c) {
        for (std::size_t j = 0; j < copy.height(); ++j) {
            for (std::size_t i = 0; i < copy.width(); ++i) {
                const std::size_t x = std::min(i * step + offset, whole.width() - 1);
                const std::size_t y = std::min(j * step + offset, whole.height() - 1);
                mismatches += same_bits(copy.at(i, j, c), whole.at(x, y, c)) ? 0U : 1U;
            }
        }
    }
    CHECK(mismatches == 0);
}

} // namespace

TEST_CASE("a preview takes the middle of every block from the rows it reads", "[image_preview]") {
    const auto directory = starbench::test::fresh_directory("image_preview_blocks");
    const auto path = directory / "frame.fits";
    Image image = addressed(1000, 601, 1);
    image.metadata().keywords.push_back(HeaderKeyword{"OBJECT", std::string("M 31"), ""});
    starbench::save_image(image, path, SaveOptions{FileFormat::fits, SampleFormat::float32});
    const Image whole = starbench::load_image(path);

    const ImagePreviewReader reader(path, PreviewOptions{100});
    CHECK(reader.direct());
    CHECK_FALSE(reader.mosaic());
    CHECK(reader.step() == 10);
    CHECK(reader.width() == 100);
    CHECK(reader.height() == 60);
    // Only the 60 rows taken are read, not the 601 of the file.
    CHECK(reader.bytes_to_read() == 60U * 1000U * 4U);
    CHECK(reader.memory() < 1000U * 601U * 4U);
    const Image copy = reader.read();
    REQUIRE(copy.width() == 100);
    REQUIRE(copy.height() == 60);
    check_taken(copy, whole, 10, 4);
    CHECK(copy.metadata() == whole.metadata());

    // An image within the longest side is taken whole.
    const ImagePreviewReader all(path, PreviewOptions{1000});
    CHECK(all.step() == 1);
    CHECK(starbench::test::identical(all.read(), whole));

    // A longest side of 0 is refused.
    CHECK_THROWS_AS(ImagePreviewReader(path, PreviewOptions{0}), std::invalid_argument);
}

TEST_CASE("a preview keeps the channels, integers scaled and odd samples as they are",
          "[image_preview]") {
    const auto directory = starbench::test::fresh_directory("image_preview_samples");
    Image image = addressed(90, 50, 3);
    // Data numbers, values outside 0..1 and NaN stay as stored in floating point files.
    image.at(4, 4, 0) = 30000.0F;
    image.at(13, 4, 1) = -0.5F;
    image.at(22, 4, 2) = std::numeric_limits<float>::quiet_NaN();
    const auto floats = directory / "colour.fits";
    starbench::save_image(image, floats, SaveOptions{FileFormat::fits, SampleFormat::float32});
    const ImagePreviewReader reader(floats, PreviewOptions{10});
    CHECK(reader.step() == 9);
    const Image copy = reader.read();
    CHECK(copy.channels() == 3);
    check_taken(copy, starbench::load_image(floats), 9, 4);
    CHECK(copy.at(0, 0, 0) == 30000.0F);
    CHECK(copy.at(1, 0, 1) == -0.5F);
    CHECK(std::isnan(copy.at(2, 0, 2)));

    // 16-bit integers come as load_image gives them: scaled to 0..1.
    const auto integers = directory / "colour16.fits";
    starbench::save_image(addressed(90, 50, 3), integers,
                          SaveOptions{FileFormat::fits, SampleFormat::uint16});
    const ImagePreviewReader sixteen(integers, PreviewOptions{10});
    CHECK(sixteen.bytes_to_read() == 6U * 3U * 90U * 2U);
    check_taken(sixteen.read(), starbench::load_image(integers), 9, 4);
}

TEST_CASE("a preview of a mosaic is the mean of a cell of 2 x 2 at every block",
          "[image_preview]") {
    const auto directory = starbench::test::fresh_directory("image_preview_mosaic");
    const auto path = directory / "raw.fits";
    Image image = addressed(120, 80, 1);
    image.metadata().keywords.push_back(HeaderKeyword{"BAYERPAT", std::string("RGGB"), ""});
    starbench::save_image(image, path, SaveOptions{FileFormat::fits, SampleFormat::float32});
    const Image whole = starbench::load_image(path);
    // A step of 3 would be odd: it becomes 4, so that every cell starts on the pattern's start.
    const ImagePreviewReader reader(path, PreviewOptions{40});
    CHECK(reader.mosaic());
    CHECK(reader.step() == 4);
    CHECK(reader.bytes_to_read() == std::uint64_t{reader.height()} * 2U * 120U * 4U);
    const Image copy = reader.read();
    std::size_t mismatches = 0;
    for (std::size_t j = 0; j < copy.height(); ++j) {
        for (std::size_t i = 0; i < copy.width(); ++i) {
            const std::size_t x = i * 4;
            const std::size_t y = j * 4;
            const double mean = (static_cast<double>(whole.at(x, y, 0)) + whole.at(x + 1, y, 0) +
                                 whole.at(x, y + 1, 0) + whole.at(x + 1, y + 1, 0)) /
                                4.0;
            mismatches += copy.at(i, j, 0) == static_cast<float>(mean) ? 0U : 1U;
        }
    }
    CHECK(mismatches == 0);
    CHECK(copy.width() == 30);
    CHECK(copy.height() == 20);
}

TEST_CASE("a preview read stops between rows", "[image_preview]") {
    const auto directory = starbench::test::fresh_directory("image_preview_stop");
    const auto path = directory / "frame.fits";
    starbench::save_image(addressed(200, 200, 1), path);
    const ImagePreviewReader reader(path, PreviewOptions{50});
    const std::atomic<bool> stop{true};
    CHECK_THROWS_AS(reader.read(&stop), starbench::ProcessCancelled);
    const std::atomic<bool> go{false};
    CHECK(reader.read(&go).width() == 50);

    // A file that is no image is refused when the reader is made.
    const auto text = directory / "notes.fits";
    starbench::test::write_file(text, "not an image");
    CHECK_THROWS_AS(ImagePreviewReader(text), starbench::ImageIoError);
}

TEST_CASE("a preview reads the rows of TIFF strips and XISF blocks", "[image_preview]") {
    const auto directory = starbench::test::fresh_directory("image_preview_formats");
    const Image image = addressed(300, 200, 3);
    for (const FileFormat format : {FileFormat::tiff, FileFormat::xisf}) {
        if (!starbench::format_available(format)) {
            continue;
        }
        const auto path = directory / (format == FileFormat::tiff ? "colour.tif" : "colour.xisf");
        starbench::save_image(image, path, SaveOptions{format, SampleFormat::float32});
        const ImagePreviewReader reader(path, PreviewOptions{100});
        CAPTURE(path.string());
        // The engine writes uncompressed strips and attached blocks: their rows are read alone.
        CHECK(reader.direct());
        CHECK(reader.step() == 3);
        check_taken(reader.read(), starbench::load_image(path), 3, 1);
    }
}
