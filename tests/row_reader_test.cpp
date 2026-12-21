// SPDX-License-Identifier: GPL-3.0-or-later

// ImageRowReader on FITS files: every range of rows equals the same rows of load_image, bit for
// bit, for every BITPIX, with BSCALE, BZERO and BLANK, in both row orders and with several
// channels. XISF files are covered in tests/xisf_test.cpp.

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using starbench::Image;
using starbench::ImageIoError;
using starbench::ImageRowReader;
using starbench::LoadOptions;
using starbench::RowOrder;
using starbench::SampleFormat;
using starbench::test::FitsBuilder;

namespace {

bool same_bits(float a, float b) {
    return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b);
}

// Checks that every range of rows (all single rows, the whole image and a selection of others)
// equals the rows of the whole image.
void check_every_range(const ImageRowReader& reader, const Image& whole) {
    const std::size_t width = whole.width();
    const std::size_t height = whole.height();
    const std::size_t channels = whole.channels();
    std::vector<std::pair<std::size_t, std::size_t>> ranges{{0, height}};
    for (std::size_t row = 0; row < height; ++row) {
        ranges.emplace_back(row, 1);
    }
    for (std::size_t first = 0; first < height; first += 3) {
        ranges.emplace_back(first, height - first);
        ranges.emplace_back(first, std::min<std::size_t>(4, height - first));
    }
    for (const auto& [first, count] : ranges) {
        CAPTURE(first, count);
        std::vector<float> rows(channels * count * width);
        reader.read_rows(first, count, rows);
        std::size_t mismatches = 0;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            for (std::size_t row = 0; row < count; ++row) {
                for (std::size_t x = 0; x < width; ++x) {
                    const float expected = whole.at(x, first + row, channel);
                    const float actual = rows[(channel * count + row) * width + x];
                    if (!same_bits(expected, actual)) {
                        ++mismatches;
                    }
                }
            }
        }
        CHECK(mismatches == 0);
    }
    const Image as_image = reader.read_rows(1, 2);
    CHECK(as_image.width() == width);
    CHECK(as_image.height() == 2);
    CHECK(as_image.channels() == channels);
    CHECK(as_image.metadata() == whole.metadata());
    CHECK(same_bits(as_image.at(0, 0, channels - 1), whole.at(0, 1, channels - 1)));
}

void primary_header(FitsBuilder& fits, int bitpix, std::size_t width, std::size_t height,
                    std::size_t channels) {
    const auto number = [](const std::string& name, const std::string& value) {
        std::string record = name;
        record.resize(8, ' ');
        return record + "= " + std::string(20 - value.size(), ' ') + value;
    };
    fits.record("SIMPLE  =                    T");
    fits.record(number("BITPIX", std::to_string(bitpix)));
    fits.record(number("NAXIS", channels > 1 ? "3" : "2"));
    fits.record(number("NAXIS1", std::to_string(width)));
    fits.record(number("NAXIS2", std::to_string(height)));
    if (channels > 1) {
        fits.record(number("NAXIS3", std::to_string(channels)));
    }
}

struct FitsVariant {
    int bitpix = 16;
    std::string scaling;    // BSCALE and BZERO records, or empty
    bool blank = false;     // a BLANK record and blank samples (integers only)
    bool bottom_up = false; // ROWORDER = 'BOTTOM-UP'
    std::size_t channels = 1;
};

// A FITS file of 13 x 11 pixels with random samples of the variant's BITPIX.
std::filesystem::path write_fits(const std::filesystem::path& path, const FitsVariant& variant) {
    constexpr std::size_t width = 13;
    constexpr std::size_t height = 11;
    FitsBuilder fits;
    primary_header(fits, variant.bitpix, width, height, variant.channels);
    if (!variant.scaling.empty()) {
        fits.record("BSCALE  =                 0.75");
        fits.record("BZERO   =                " + variant.scaling);
    }
    if (variant.blank) {
        fits.record("BLANK   =                    7");
    }
    if (variant.bottom_up) {
        fits.record("ROWORDER= 'BOTTOM-UP'");
    }
    fits.record("OBJECT  = 'rows'");
    fits.end_header();
    std::mt19937_64 generator(17U + static_cast<unsigned>(variant.bitpix + 100));
    const std::size_t count = width * height * variant.channels;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint64_t bits = generator();
        const bool blank = variant.blank && i % 9 == 4;
        switch (variant.bitpix) {
        case 8:
            fits.u8(blank ? 7 : static_cast<std::uint8_t>(bits));
            break;
        case 16:
            fits.i16(blank ? 7 : static_cast<std::int16_t>(bits));
            break;
        case 32:
            fits.i32(blank ? 7 : static_cast<std::int32_t>(bits));
            break;
        case 64:
            fits.i64(blank ? 7 : static_cast<std::int64_t>(bits >> 1U));
            break;
        case -32:
            fits.f32(i % 17 == 3 ? std::nanf("")
                                 : static_cast<float>(bits % 100000U) / 50000.0F - 0.5F);
            break;
        default:
            fits.f64(i % 17 == 3 ? std::nan("") : static_cast<double>(bits % 100000U) / 3e4);
            break;
        }
    }
    fits.end_data();
    fits.write(path);
    return path;
}

} // namespace

TEST_CASE("Row reads of FITS files equal whole-file reads", "[fits][rows]") {
    const auto directory = starbench::test::fresh_directory("rows_fits");
    const int bitpix = GENERATE(8, 16, 32, 64, -32, -64);
    const bool scaled = GENERATE(false, true);
    const bool bottom_up = GENERATE(false, true);
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    FitsVariant variant;
    variant.bitpix = bitpix;
    variant.scaling = scaled ? "32768.0" : "";
    variant.blank = bitpix > 0 && scaled;
    variant.bottom_up = bottom_up;
    variant.channels = channels;
    CAPTURE(bitpix, scaled, bottom_up, channels);

    const auto path = write_fits(directory / "image.fits", variant);
    const ImageRowReader reader(path);
    CHECK(reader.direct());
    CHECK(reader.info().width == 13);
    CHECK(reader.info().height == 11);
    CHECK(reader.info().channels == channels);
    check_every_range(reader, starbench::load_image(path));
}

TEST_CASE("Row reads of FITS files follow the default row order", "[fits][rows]") {
    const auto directory = starbench::test::fresh_directory("rows_fits_default_order");
    FitsVariant variant;
    variant.bitpix = 16;
    const auto path = write_fits(directory / "image.fits", variant);
    LoadOptions options;
    options.default_row_order = RowOrder::bottom_up;
    const ImageRowReader reader(path, options);
    const Image whole = starbench::load_image(path, options);
    check_every_range(reader, whole);
    // The file's first stored row is the bottom row.
    CHECK(same_bits(reader.read_rows(10, 1).at(0, 0), starbench::load_image(path).at(0, 0)));
}

TEST_CASE("Row reads of files written by the engine", "[fits][rows]") {
    const auto directory = starbench::test::fresh_directory("rows_fits_engine");
    const auto format = GENERATE(SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32,
                                 SampleFormat::float32);
    CAPTURE(static_cast<int>(format));
    const Image original = starbench::test::varied_image(37, 23, 3, 5);
    starbench::SaveOptions options;
    options.sample_format = format;
    const auto path = directory / "image.fits";
    starbench::save_image(original, path, options);
    const ImageRowReader reader(path);
    CHECK(reader.direct());
    check_every_range(reader, starbench::load_image(path));
}

TEST_CASE("Row reads check their arguments and the file", "[fits][rows]") {
    const auto directory = starbench::test::fresh_directory("rows_fits_errors");
    FitsVariant variant;
    variant.channels = 3;
    const auto path = write_fits(directory / "image.fits", variant);
    const ImageRowReader reader(path);

    std::vector<float> rows(3 * 2 * 13);
    CHECK_THROWS_AS(reader.read_rows(10, 2, rows), std::out_of_range);
    CHECK_THROWS_AS(reader.read_rows(12, 0, std::span<float>{}), std::out_of_range);
    CHECK_NOTHROW(reader.read_rows(11, 0, std::span<float>{}));
    CHECK_THROWS_AS(reader.read_rows(0, 3, rows), std::invalid_argument);
    CHECK_NOTHROW(reader.read_rows(9, 2, rows));
    CHECK_NOTHROW(reader.read_rows(3, 0, std::span<float>{}));

    // A reader stays usable after a move.
    ImageRowReader moved = ImageRowReader(path);
    CHECK_NOTHROW(moved.read_rows(0, 2, rows));

    // A file that became shorter than its header says.
    const std::string bytes = starbench::test::read_file(path);
    starbench::test::write_file(path, bytes.substr(0, 2880 + 100));
    CHECK_THROWS_AS(reader.read_rows(9, 2, rows), ImageIoError);

    CHECK_THROWS_AS(ImageRowReader(directory / "missing.fits"), ImageIoError);
    starbench::test::write_file(directory / "text.fits", "not an image");
    CHECK_THROWS_AS(ImageRowReader(directory / "text.fits"), ImageIoError);
}

TEST_CASE("Row reads work with non-ASCII file names", "[fits][rows]") {
    const auto directory = starbench::test::fresh_directory("rows_fits_unicode");
    FitsVariant variant;
    const auto path = write_fits(directory / std::filesystem::path(u8"Bild äΩ.fits"), variant);
    const ImageRowReader reader(path);
    check_every_range(reader, starbench::load_image(path));
}
