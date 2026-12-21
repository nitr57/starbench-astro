// SPDX-License-Identifier: GPL-3.0-or-later

// Reading of the raw files of cameras: DNG files built byte by byte (raw_test_support.h), read
// back with their samples, colour pattern and capture data, and the steps that take them as
// frames. The decoder of their lossless JPEG data (io/lossless_jpeg.h) is tested beside them.

#include "drizzle_support.h"
#include "io/dng_mosaic.h"
#include "io/format.h"
#include "io/lossless_jpeg.h"
#include "preprocessing_test_frames.h"
#include "raw_test_support.h"
#include "test_support.h"

#include <starbench/calibration.h>
#include <starbench/colour_filter_array.h>
#include <starbench/cosmetic_correction.h>
#include <starbench/debayer.h>
#include <starbench/drizzle.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_io.h>
#include <starbench/frame_weight.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/image_preview.h>
#include <starbench/local_normalisation.h>
#include <starbench/preprocessing_arrangement.h>
#include <starbench/preprocessing_frames.h>
#include <starbench/preprocessing_plan.h>
#include <starbench/preprocessing_report.h>
#include <starbench/preprocessing_run.h>
#include <starbench/registration.h>
#include <starbench/registration_record.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <libraw/libraw_version.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FileFormat;
using starbench::HeaderKeyword;
using starbench::Image;
using starbench::ImageFileInfo;
using starbench::ImageIoError;
using starbench::ImageMetadata;
using starbench::SampleFormat;
using starbench::test::as_read;
using starbench::test::fresh_directory;
using starbench::test::JpegOptions;
using starbench::test::lossless_jpeg;
using starbench::test::raw_bytes;
using starbench::test::raw_sample;
using starbench::test::RawFile;
using starbench::test::write_file;
using starbench::test::write_raw;

namespace {

std::optional<std::string> text_of(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return std::get<std::string>(keyword.value);
        }
    }
    return std::nullopt;
}

std::optional<double> number_of(const ImageMetadata& metadata, std::string_view name) {
    for (const HeaderKeyword& keyword : metadata.keywords) {
        if (keyword.name == name) {
            return std::get<double>(keyword.value);
        }
    }
    return std::nullopt;
}

/// The samples of the visible area, as the reader must give them.
bool holds_visible_area(const Image& image, const RawFile& raw, std::uint32_t number = 0) {
    if (image.width() != raw.right - raw.left || image.height() != raw.bottom - raw.top ||
        image.channels() != 1) {
        return false;
    }
    const auto samples = image.plane(0);
    for (std::uint32_t row = raw.top; row < raw.bottom; ++row) {
        for (std::uint32_t column = raw.left; column < raw.right; ++column) {
            const auto expected = static_cast<float>(
                static_cast<double>(raw_sample(raw, row, column, number)) / 65535.0);
            if (samples[(row - raw.top) * image.width() + (column - raw.left)] != expected) {
                return false;
            }
        }
    }
    return true;
}

std::span<const std::byte> bytes_of(const std::string& text) {
    return std::as_bytes(std::span(text));
}

/// The samples a decoder gives.
std::vector<std::uint16_t> decoded(const std::string& data) {
    std::vector<std::uint16_t> samples;
    const starbench::detail::LosslessJpeg image(bytes_of(data));
    image.decode({}, [&](std::span<const std::uint16_t> row) {
        samples.insert(samples.end(), row.begin(), row.end());
    });
    return samples;
}

/// A plan of the lights in a folder alone: no masters, no calibration.
starbench::preprocessing::Plan plan_of_lights(const std::filesystem::path& lights,
                                              const std::filesystem::path& output, bool debayer) {
    namespace pre = starbench::preprocessing;
    pre::Arrangement arrangement;
    arrangement.output_folder = output.generic_string();
    for (const std::string& path : pre::frame_files(lights)) {
        arrangement.frames.push_back({path, std::nullopt, std::nullopt});
    }
    arrangement.settings.of(pre::ProcessId::calibration).on = false;
    arrangement.settings.of(pre::ProcessId::cosmetic_correction).on = false;
    arrangement.settings.of(pre::ProcessId::debayer).on = debayer;
    return pre::make_plan(arrangement, pre::read_frames(arrangement));
}

bool has_finding(const starbench::preprocessing::Plan& plan,
                 starbench::preprocessing::Severity severity, std::string_view part) {
    return std::any_of(plan.findings.begin(), plan.findings.end(), [&](const auto& finding) {
        return finding.severity == severity && finding.form.find(part) != std::string::npos;
    });
}

} // namespace

TEST_CASE("lossless JPEG data give their samples back", "[raw]") {
    // Every kind of difference, up to the largest, in rows of 24.
    std::vector<std::uint16_t> samples;
    for (std::uint32_t i = 0; i < 24U * 40U; ++i) {
        const std::uint32_t noise = (i * 2654435761U) >> 16U;
        const std::array<std::uint32_t, 4> kinds{noise, i % 2 == 0 ? 0U : 32768U, 5000 + i,
                                                 i % 3 == 0 ? 65535U : 0U};
        samples.push_back(static_cast<std::uint16_t>(kinds[i / 240]));
    }
    JpegOptions options;
    options.components = GENERATE(1U, 2U, 3U, 4U);
    options.predictor = GENERATE(1U, 2U, 3U, 4U, 5U, 6U, 7U);
    options.restart_rows = GENERATE(0U, 3U);
    CAPTURE(options.components, options.predictor, options.restart_rows);
    const std::string data = lossless_jpeg(samples, 24, options);
    CHECK_NOTHROW(starbench::detail::check_libraw_jpeg(bytes_of(data)));
    CHECK(decoded(data) == samples);
}

TEST_CASE("damaged lossless JPEG data are refused wherever they end", "[raw]") {
    std::vector<std::uint16_t> samples(16 * 16);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<std::uint16_t>(i * 977);
    }
    JpegOptions options;
    options.restart_rows = 4;
    const std::string data = lossless_jpeg(samples, 16, options);
    REQUIRE(decoded(data) == samples);
    for (std::size_t size = 0; size < data.size(); ++size) {
        CAPTURE(size);
        CHECK_THROWS_AS(decoded(data.substr(0, size)), starbench::detail::FormatError);
    }
    // Any changed byte gives samples or an error, never a read outside the data.
    for (std::size_t at = 0; at < data.size(); ++at) {
        std::string changed = data;
        changed[at] = static_cast<char>(changed[at] ^ 0x5A);
        try {
            static_cast<void>(decoded(changed));
        } catch (const starbench::detail::FormatError&) {
            continue;
        }
    }
    SUCCEED();
}

TEST_CASE("lossless JPEG reads distinct component tables and checks the precision", "[raw]") {
    // Two pixels at 12 bits. Code 0 in table 0 means no change. In table 1 it means a
    // one-bit difference. Thus 0 01 0 00 gives (2048,2049) then (2048,2048).
    constexpr unsigned char bytes[]{
        0xff, 0xd8, 0xff, 0xc4, 0,    38,   0, 1,  0,  0,    0, 0, 0, 0,    0,    0,    0, 0, 0,
        0,    0,    0,    0,    0,    1,    1, 0,  0,  0,    0, 0, 0, 0,    0,    0,    0, 0, 0,
        0,    0,    0,    1,    0xff, 0xc3, 0, 14, 12, 0,    1, 0, 2, 2,    1,    0x11, 0, 2, 0x11,
        0,    0xff, 0xda, 0,    10,   2,    1, 0,  2,  0x10, 1, 0, 0, 0x23, 0xff, 0xd9};
    std::string data(std::begin(bytes), std::end(bytes));
    const std::vector<std::uint16_t> expected{2048, 2049, 2048, 2048};
    CHECK(decoded(data) == expected);
    data[data.size() - 3] = 0x20; // Zero padding bits.
    data.insert(data.size() - 2, 1, '\xFF');
    CHECK(decoded(data) == expected);
    // Filled up to a word, as some encoders do, but not with more.
    data.insert(data.size() - 3, 7, '\0');
    CHECK(decoded(data) == expected);
    data.insert(data.size() - 3, 2, '\0');
    CHECK_THROWS_AS(decoded(data), starbench::detail::FormatError);

    // In a 12-bit scan the first difference of +2048 would give 4096.
    data = lossless_jpeg({34816, 32768}, 2);
    data[data.find("\xFF\xC3") + 4] = 12;
    CHECK_THROWS_AS(decoded(data), starbench::detail::FormatError);
}

TEST_CASE("a camera raw file gives the mosaic of the visible sensor", "[raw]") {
    const auto directory = fresh_directory("raw_mosaic");
    const auto path = directory / "IMG_0001.DNG";
    RawFile raw;
    // The pattern is that of the visible area, wherever it begins on the sensor, and the samples
    // stay as the sensor has them when the camera was held upright.
    raw.pattern = GENERATE("RGGB", "BGGR", "GRBG", "GBRG");
    raw.top = GENERATE(0U, 3U);
    raw.left = GENERATE(4U, 5U);
    raw.orientation = GENERATE(std::uint16_t{1}, std::uint16_t{6});
    CAPTURE(raw.pattern, raw.top, raw.left, raw.orientation);
    write_raw(path, raw);
    const RawFile read = as_read(raw);

    const Image image = starbench::load_image(path);
    CHECK(holds_visible_area(image, read));
    CHECK(text_of(image.metadata(), "BAYERPAT") == read.pattern);

    const ImageFileInfo info = starbench::inspect_image(path);
    CHECK(info.format == FileFormat::raw);
    CHECK(info.width == image.width());
    CHECK(info.height == image.height());
    CHECK(info.channels == 1);
    CHECK(info.sample_format == SampleFormat::uint16);
    CHECK(info.metadata == image.metadata());

    const auto cfa = starbench::read_cfa_pattern(info.metadata, info.channels, info.height, &info);
    REQUIRE(cfa.pattern);
    CHECK(cfa.pattern->text() == read.pattern);
}

TEST_CASE("a DNG file of lossless tiles gives the same mosaic as an uncompressed one", "[raw]") {
    const auto directory = fresh_directory("raw_tiles");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.tile_height = 32;
    // As many tiles across as each has components, among others, and tiles wider than the image.
    raw.tile_width = GENERATE(40U, 32U, 16U, 96U);
    raw.jpeg.components = GENERATE(1U, 2U, 4U);
    raw.jpeg.predictor = GENERATE(1U, 7U);
    CAPTURE(raw.tile_width, raw.jpeg.components, raw.jpeg.predictor);
    write_raw(path, raw);
    const Image image = starbench::load_image(path);
    CHECK(holds_visible_area(image, raw));
    CHECK(starbench::inspect_image(path).image_count == 1);

    starbench::ExecutionContext one;
    one.thread_limit = 1;
    CHECK(starbench::test::identical(starbench::load_image(path, {}, one), image));
}

TEST_CASE("lossless JPEG tiles have an exact sample count, independent of shape", "[raw]") {
    const auto path = fresh_directory("raw_shape") / "frame.dng";
    RawFile raw;
    raw.tile_width = 32;
    raw.tile_height = 48;
    raw.jpeg.components = 1;
    SECTION("a 48 by 32 JPEG fills a 32 by 48 tile") { raw.jpeg_row_samples = 48; }
    SECTION("the JPEG rows follow the unpadded edges") { raw.pad_tiles = false; }
    SECTION("the right edge cannot be half as many full-width rows") {
        raw.pad_tiles = false;
        raw.jpeg_row_samples = 32;
        write_raw(path, raw);
        CHECK_THROWS_AS(starbench::load_image(path), ImageIoError);
        return;
    }
    SECTION("a tile cannot hold an extra row") {
        raw.tile_height = 33;
        auto bytes = raw_bytes(raw);
        const auto at = bytes.find(std::string("\x43\x01\x04\0\x01\0\0\0\x21", 9));
        REQUIRE(at != std::string::npos);
        bytes[at + 8] = 32;
        write_file(path, bytes);
        CHECK_THROWS_AS(starbench::load_image(path), ImageIoError);
        return;
    }
    write_raw(path, raw);
    CHECK(holds_visible_area(starbench::load_image(path), raw));
}

TEST_CASE("lossless JPEG accepts restart fill and reports unsupported scans", "[raw]") {
    JpegOptions options;
    options.restart_rows = 1;
    const std::vector<std::uint16_t> samples{1000, 1002, 1004, 1006};
    auto data = lossless_jpeg(samples, 2, options);
    data.insert(data.find("\xFF\xD0"), 1, '\xFF');
    CHECK(decoded(data) == samples);
    const auto scan = data.find("\xFF\xDA");
    data[scan + GENERATE(4U, 11U)] = 1; // One component in this scan, or point transform 1.
    CHECK_THROWS_WITH(decoded(data), ContainsSubstring("not supported"));
}

TEST_CASE("a DNG file with a damaged or missing tile is refused", "[raw]") {
    const auto directory = fresh_directory("raw_damaged_tiles");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.tile_width = 32;
    raw.tile_height = 32;
    const std::string whole = raw_bytes(raw);
    std::vector<std::size_t> tiles;
    for (std::size_t at = whole.find("\xFF\xD8\xFF\xC4"); at != std::string::npos;
         at = whole.find("\xFF\xD8\xFF\xC4", at + 1)) {
        tiles.push_back(at);
    }
    REQUIRE(tiles.size() == 6);

    SECTION("a different process in the first tile") {
        std::string bytes = whole;
        bytes[bytes.find("\xFF\xC3") + 1] = static_cast<char>(GENERATE(0xC0, 0xC1));
        write_file(path, bytes);
        CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("not supported"));
        return;
    }
    SECTION("a tile that does not begin as one") {
        const std::size_t tile = GENERATE(std::size_t{0}, std::size_t{3}, std::size_t{5});
        std::string bytes = whole;
        bytes.replace(tiles[tile], 4, 4, '\0');
        write_file(path, bytes);
    }
    SECTION("cut short between two tiles") {
        write_file(path, std::string_view(whole).substr(0, tiles[4]));
    }
    SECTION("cut short within a tile") {
        write_file(path, std::string_view(whole).substr(0, tiles[4] + 300));
    }
    SECTION("zeros in place of the end of a tile, as after an interrupted copy") {
        std::string bytes = whole;
        bytes.replace(tiles[3] - 200, 200, 200, '\0');
        write_file(path, bytes);
    }
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("damaged or cut short"));
}

TEST_CASE("uncompressed strips are read from where the file says they are", "[raw]") {
    const auto directory = fresh_directory("raw_strips");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.rows_per_strip = GENERATE(8U, 24U, 64U);
    raw.strip_gap = GENERATE(0U, 100U);
    raw.omit_compression = GENERATE(false, true);
    CAPTURE(raw.rows_per_strip, raw.strip_gap);
    write_raw(path, raw);
    CHECK(holds_visible_area(starbench::load_image(path), raw));
}

TEST_CASE("uncompressed tiles keep their padding and short strips are refused", "[raw]") {
    const auto path = fresh_directory("raw_blocks") / "frame.dng";
    RawFile raw;
    SECTION("the right edge of a tile") {
        raw.tile_width = GENERATE(32U, 96U);
        raw.tile_height = 64;
        raw.compression = 1;
        write_raw(path, raw);
        CHECK(holds_visible_area(starbench::load_image(path), raw));
    }
    SECTION("consecutive strips with unrelated bytes at the end") {
        raw.rows_per_strip = 32;
        auto bytes = raw_bytes(raw);
        const auto at = bytes.find(std::string("\0\x14\0\0\0\x14\0\0", 8));
        REQUIRE(at != std::string::npos);
        bytes[at + 1] = '\x13';
        write_file(path, bytes);
        CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("damaged or cut short"));
    }
}

TEST_CASE("inspection rejects non-raster DNG layouts", "[raw]") {
    const auto path = fresh_directory("raw_layout") / "frame.dng";
    RawFile raw;
    const auto tag = static_cast<std::uint16_t>(GENERATE(50974, 50975, 52547));
    raw.extra_tags.push_back({tag, std::vector<std::uint32_t>(tag == 50974 ? 2 : 1, 1)});
    write_raw(path, raw);
    CHECK(holds_visible_area(starbench::load_image(path), raw));
    raw.extra_tags.front().second.back() = 2;
    write_raw(path, raw);
    CHECK_THROWS_WITH(starbench::inspect_image_header(path), ContainsSubstring("interleaved"));
}

TEST_CASE("a DNG exposure uses its own table or that of the first directory", "[raw]") {
    const auto path = fresh_directory("raw_curve") / "frame.dng";
    RawFile first;
    first.tile_width = GENERATE(0U, 32U);
    first.tile_height = 32;
    RawFile second = first;
    const bool inherit = GENERATE(false, true);
    auto& curve = inherit ? first.curve : second.curve;
    for (std::uint16_t i = 0; i < 16384; ++i) {
        curve.push_back(static_cast<std::uint16_t>(i * 2));
    }
    write_file(path, raw_bytes(first, {second}));
    for (std::uint32_t i = 0; i < 2; ++i) {
        starbench::LoadOptions options;
        options.image = i;
        const auto image = starbench::load_image(path, options);
        const auto sample = raw_sample(first, first.top, first.left, i);
        CHECK(image.samples()[0] == static_cast<float>(sample * (inherit || i ? 2 : 1) / 65535.0));
    }
}

TEST_CASE("LibRaw cannot skip a lossless scan without a Huffman table", "[raw]") {
    auto data = lossless_jpeg({1024, 2048}, 2);
    data.erase(2, data.find("\xFF\xC3") - 2);
    CHECK_THROWS_AS(starbench::detail::check_libraw_jpeg(bytes_of(data)),
                    starbench::detail::FormatError);
}

TEST_CASE("a damaged later Sony lossless tile is refused", "[raw]") {
    const auto path = fresh_directory("raw_sony_tiles") / "frame.arw";
    RawFile raw;
    raw.make = "SONY";
    raw.model = "ILCE-1";
    raw.dng = false;
    raw.bits = 14;
    raw.compression = 6;
    raw.tile_width = 40;
    raw.tile_height = 64;
    raw.jpeg.components = 4;
    raw.jpeg_row_samples = 80;
    auto bytes = raw_bytes(raw);
    write_file(path, bytes);
    CHECK_NOTHROW(starbench::load_image(path));
    const auto last = bytes.rfind("\xFF\xD8\xFF\xC4");
    REQUIRE(last != std::string::npos);
    bytes[last + 1] = 0;
    write_file(path, bytes);
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("damaged or cut short"));
}

TEST_CASE("inspection requires a decoder for the camera's compression", "[raw]") {
    const auto directory = fresh_directory("raw_compression");
    RawFile raw;
    raw.dng = false;
    raw.bits = 14;
    const auto unsupported = ContainsSubstring("cannot decode the compression");

    SECTION("integer Deflate DNG") {
        const auto path = directory / "integer.dng";
        raw.dng = true;
        raw.bits = GENERATE(std::uint16_t{14}, std::uint16_t{16});
        CAPTURE(raw.bits);
        raw.compression = 8;
        if (GENERATE(false, true)) {
            raw.extra_tags.push_back({339, {1}}); // Explicit unsigned integer SampleFormat.
        }
        write_raw(path, raw);
        CHECK_THROWS_WITH(starbench::inspect_image(path), unsupported);
    }
    SECTION("Sony lossless JPEG in cells of two rows and two columns") {
        const auto path = directory / "tiled.arw";
        raw.make = "SONY";
        raw.model = "ILCE-1";
        raw.compression = 7;
        raw.tile_width = GENERATE(20U, 40U, 80U);
        CAPTURE(raw.tile_width);
        raw.tile_height = raw.height;
        raw.jpeg.components = 4;
        raw.jpeg_row_samples = 2 * raw.tile_width;
        write_raw(path, raw);
#if LIBRAW_COMPILE_CHECK_VERSION_NOTLESS(0, 22)
        // LibRaw takes four tile offsets for the exposures of a Sinar camera.
        if (raw.tile_width != 20) {
            CHECK_NOTHROW(starbench::load_image(path));
            return;
        }
#endif
        CHECK_THROWS_WITH(starbench::inspect_image(path), unsupported);
    }
    SECTION("one Sony tile with the samples in row order") {
        const auto path = directory / "one.arw";
        raw.make = "SONY";
        raw.compression = 7;
        raw.tile_width = raw.width;
        raw.tile_height = raw.height;
        raw.top = raw.left = 0;
        raw.right = raw.width;
        raw.bottom = raw.height;
        write_raw(path, raw);
        CHECK(holds_visible_area(starbench::load_image(path), raw));
    }
    SECTION("Panasonic RawFormat 8") {
        const auto path = directory / "frame.rw2";
        raw.make = "Panasonic";
        raw.model = "DC-GH6";
        raw.rw2_format = 4;
        write_raw(path, raw);
        CHECK_NOTHROW(starbench::inspect_image(path));
        raw.rw2_format = 8;
        write_raw(path, raw);
#if LIBRAW_COMPILE_CHECK_VERSION_NOTLESS(0, 22)
        CHECK_NOTHROW(starbench::inspect_image(path));
#else
        CHECK_THROWS_WITH(starbench::inspect_image(path), unsupported);
#endif
    }
}

TEST_CASE("a raw file of several exposures gives each as an image", "[raw]") {
    const auto directory = fresh_directory("raw_series") / "lights";
    std::filesystem::create_directories(directory);
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.images = 4;
    raw.tile_width = GENERATE(0U, 32U);
    raw.tile_height = 32;
    write_raw(path, raw);
    CHECK(starbench::inspect_image(path).image_count == 4);
    const auto images = starbench::list_images(path);
    REQUIRE(images.size() == 4);
    for (std::uint32_t i = 0; i < 4; ++i) {
        CAPTURE(i);
        CHECK(images[i].index == i);
        CHECK(images[i].problem.empty());
        starbench::LoadOptions options;
        options.image = i;
        CHECK(holds_visible_area(starbench::load_image(path, options), raw, i));
    }
    starbench::LoadOptions beyond;
    beyond.image = 4;
    CHECK_THROWS_WITH(starbench::load_image(path, beyond),
                      ContainsSubstring("the file holds 4 images; there is no image 4"));

    // Preprocessing takes the first, and says so.
    const auto plan = plan_of_lights(directory, directory.parent_path() / "out", true);
    CHECK(has_finding(plan, starbench::preprocessing::Severity::warning,
                      "only the first image of each is used"));
}

TEST_CASE("the exposures of a raw file are found between images of other sizes", "[raw]") {
    const auto path = fresh_directory("raw_series_order") / "frame.dng";
    RawFile first;
    RawFile small;
    small.width = 48;
    small.height = 32;
    small.top = 0;
    small.left = 0;
    small.bottom = 32;
    small.right = 48;
    RawFile third = first;
    third.right -= 6;
    RawFile fourth = first;
    fourth.extra_tags.push_back({50975, {2}});
    write_file(path, raw_bytes(first, {small, third, fourth}));

    const auto images = starbench::list_images(path);
    REQUIRE(images.size() == 3);
    CHECK(images[0].width == first.right - first.left);
    CHECK(images[1].width == third.right - third.left);
    CHECK(images[1].problem.empty());
    CHECK_THAT(images[2].problem, ContainsSubstring("interleaved"));
    starbench::LoadOptions options;
    options.image = 1;
    CHECK(holds_visible_area(starbench::load_image(path, options), third, 2));
    const auto info = starbench::inspect_image(path, 1);
    CHECK(info.image_index == 1);
    CHECK(info.image_count == 3);
    CHECK_THROWS_WITH(starbench::inspect_image(path, std::numeric_limits<std::size_t>::max()),
                      ContainsSubstring("the file holds 3 images"));
}

TEST_CASE("a raw file that LibRaw cannot decode is refused before it is loaded", "[raw]") {
    const auto directory = fresh_directory("raw_decoder");
    const auto path = directory / "frame.dng";
    RawFile raw;
    // VC-5, as GoPro cameras write it: LibRaw knows it at most by name.
    raw.compression = 9;
    write_raw(path, raw);
    CHECK_THROWS_WITH(starbench::inspect_image(path), ContainsSubstring("LibRaw"));
    const auto frame = starbench::preprocessing::read_frame(path.generic_string());
    CHECK_FALSE(frame.facts);
    CHECK_THAT(frame.problem, ContainsSubstring("LibRaw"));
}

TEST_CASE("a camera raw file gives the capture data as keywords", "[raw]") {
    const auto directory = fresh_directory("raw_keywords");
    const auto path = directory / "frame.dng";
    RawFile raw;

    SECTION("with a lens and a time zone") {
        write_raw(path, raw);
        const ImageMetadata metadata = starbench::inspect_image_header(path).metadata;
        CHECK(text_of(metadata, "INSTRUME") == "Teststar Mosaic 14");
        CHECK(number_of(metadata, "EXPTIME") == 120.0);
        CHECK(number_of(metadata, "GAIN") == 1600.0);
        CHECK(number_of(metadata, "ISOSPEED") == 1600.0);
        CHECK(number_of(metadata, "FOCALLEN") == 135.0);
        CHECK(number_of(metadata, "FOCRATIO") == 2.8);
        CHECK(text_of(metadata, "DATE-LOC") == "2026-12-19T23:17:47");
        CHECK(text_of(metadata, "DATE-OBS") == "2026-12-19T22:17:47");
    }
    SECTION("at a telescope, with a clock without time zone") {
        // Some cameras give a focal length even without a lens, but then no aperture.
        raw.f_number_tenths = 0;
        raw.focal_length = 50;
        raw.offset.clear();
        raw.exposure = 1;
        raw.exposure_divisor = 100;
        write_raw(path, raw);
        const ImageMetadata metadata = starbench::inspect_image_header(path).metadata;
        CHECK(number_of(metadata, "EXPTIME") == 0.01);
        CHECK_FALSE(number_of(metadata, "FOCALLEN"));
        CHECK_FALSE(number_of(metadata, "FOCRATIO"));
        CHECK(text_of(metadata, "DATE-LOC") == "2026-12-19T23:17:47");
        CHECK_FALSE(text_of(metadata, "DATE-OBS"));
    }
    SECTION("the offset moves the date across midnight") {
        raw.taken = "2026:12:31 22:30:00";
        raw.offset = "-03:30";
        write_raw(path, raw);
        const ImageMetadata metadata = starbench::inspect_image_header(path).metadata;
        CHECK(text_of(metadata, "DATE-LOC") == "2026-12-31T22:30:00");
        CHECK(text_of(metadata, "DATE-OBS") == "2027-01-01T02:00:00");
    }
    SECTION("a clock that was never set") {
        raw.taken = "0000:00:00 00:00:00";
        write_raw(path, raw);
        const ImageMetadata metadata = starbench::inspect_image_header(path).metadata;
        CHECK_FALSE(text_of(metadata, "DATE-LOC"));
        CHECK_FALSE(text_of(metadata, "DATE-OBS"));
    }
    SECTION("the date of a DNG file itself is not that of the exposure") {
        raw.taken.clear();
        raw.offset.clear();
        raw.changed = "2027:01:05 10:00:00";
        write_raw(path, raw);
        CHECK_FALSE(text_of(starbench::inspect_image_header(path).metadata, "DATE-LOC"));
        raw.digitized = "2026:12:19 23:17:48";
        write_raw(path, raw);
        CHECK(text_of(starbench::inspect_image_header(path).metadata, "DATE-LOC") ==
              "2026-12-19T23:17:48");
    }
    SECTION("an ISO speed that does not fit into its entry") {
        raw.iso = 65535;
        write_raw(path, raw);
        const ImageMetadata metadata = starbench::inspect_image_header(path).metadata;
        CHECK_FALSE(number_of(metadata, "GAIN"));
        CHECK_FALSE(number_of(metadata, "ISOSPEED"));
        CHECK(number_of(metadata, "EXPTIME") == 120.0);
    }
    SECTION("the bit depth, which keeps frames of another one apart") {
        write_raw(path, raw);
        CHECK(text_of(starbench::inspect_image_header(path).metadata, "READOUTM") == "14 bit");
        raw.white = 4095;
        raw.level = 128;
        write_raw(path, raw);
        const auto facts = starbench::preprocessing::recognise(
            starbench::inspect_image_header(path), "/night/lights/frame.dng");
        CHECK(facts.readout_mode == "12 bit");
    }
    SECTION("as the facts by which frames are grouped") {
        write_raw(path, raw);
        const auto facts = starbench::preprocessing::recognise(
            starbench::inspect_image_header(path), "/night/lights/frame.dng");
        CHECK(facts.exposure.value == 120.0);
        CHECK(facts.gain.value == 1600.0);
        REQUIRE(facts.night);
        CHECK(facts.night->day == 19);
        CHECK(facts.cfa_pattern == "RGGB");
    }
}

TEST_CASE("Sony camera crops stay within the DNG active area", "[raw]") {
    const auto path = fresh_directory("raw_sony_area") / "frame.dng";
    RawFile raw;
    raw.make = "SONY";
    raw.width = GENERATE(3984U, 4288U, 4928U, 5504U);
    raw.left = GENERATE(0U, 201U);
    raw.right = raw.left == 0 ? raw.width - 80 : raw.width;
    write_raw(path, raw);
    const auto expected = as_read(raw);
    const auto info = starbench::inspect_image_header(path);
    CHECK(info.width == expected.right - expected.left);
    CHECK(text_of(info.metadata, "BAYERPAT") == expected.pattern);
    CHECK(holds_visible_area(starbench::load_image(path), expected));
}

TEST_CASE("a sensor with the 6 x 6 pattern of X-Trans is a mosaic of a pattern not known",
          "[raw]") {
    const auto directory = fresh_directory("raw_x_trans");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.pattern = "GBGGRGRGRBGBGBGGRGGRGGBGBGBRGRGRGGBG";
    raw.pattern_rows = 6;
    raw.pattern_columns = 6;
    // LibRaw takes the pattern of a file that names Fujifilm from elsewhere.
    raw.make = GENERATE("Teststar", "FUJIFILM");
    // Cut off a row and two columns: the pattern is that of the visible area here as well.
    raw.top = GENERATE(0U, 1U);
    raw.left = GENERATE(0U, 2U);
    CAPTURE(raw.make, raw.top, raw.left);
    write_raw(path, raw);
    const Image image = starbench::load_image(path);
    // For a camera of Fujifilm LibRaw begins the area at a whole pattern of the sensor.
    const std::size_t top = raw.bottom - raw.top - image.height();
    const std::size_t left = raw.right - raw.left - image.width();
    REQUIRE(top < 6);
    REQUIRE(left < 6);
    std::string pattern;
    for (std::size_t y = 0; y < 6; ++y) {
        for (std::size_t x = 0; x < 6; ++x) {
            pattern.push_back(raw.pattern[(top + y) % 6 * 6 + (left + x) % 6]);
        }
    }
    raw.top += static_cast<std::uint32_t>(top);
    raw.left += static_cast<std::uint32_t>(left);
    CHECK(holds_visible_area(image, raw));
    CHECK(text_of(image.metadata(), "BAYERPAT") == pattern);
    const auto cfa = starbench::read_cfa_pattern(image.metadata(), 1, image.height());
    CHECK(cfa.unrecognised);
    CHECK_FALSE(cfa.pattern);
}

TEST_CASE("preprocessing does not stack lights of an unknown colour pattern by mistake", "[raw]") {
    const auto directory = fresh_directory("raw_unknown_pattern");
    RawFile raw;
    raw.pattern = GENERATE("GBGGRGRGRBGBGBGGRGGRGGBGBGBRGRGRGGBG", "RRGGRRGGGGBBGGBB");
    const std::uint16_t side = raw.pattern.size() == 36 ? 6 : 4;
    raw.pattern_rows = side;
    raw.pattern_columns = side;
    raw.top = 0;
    raw.left = 0;
    std::filesystem::create_directories(directory / "lights");
    write_raw(directory / "lights" / "light.dng", raw);
    const auto frame =
        starbench::preprocessing::read_frame((directory / "lights" / "light.dng").generic_string());
    REQUIRE(frame.facts);
    CHECK(frame.facts->cfa_pattern.empty());
    CHECK(frame.facts->unknown_cfa_pattern == raw.pattern);

    using starbench::preprocessing::Severity;
    const auto plan = plan_of_lights(directory / "lights", directory / "out", true);
    CHECK_FALSE(plan.runnable());
    CHECK(has_finding(plan, Severity::problem, "that Debayer does not know"));
    const auto mosaics = plan_of_lights(directory / "lights", directory / "out", false);
    CHECK_FALSE(has_finding(mosaics, Severity::problem, "that Debayer does not know"));
    CHECK(has_finding(mosaics, Severity::warning, "are not debayered"));
}

TEST_CASE("the dimensions and layout of a colour pattern matter to Debayer", "[raw]") {
    const auto directory = fresh_directory("raw_cfa_layout");
    std::filesystem::create_directories(directory / "lights");
    const auto path = directory / "lights" / "light.dng";
    RawFile raw;
    SECTION("one row") {
        raw.pattern_rows = 1;
        raw.pattern_columns = 4;
    }
    SECTION("a staggered pattern") { raw.extra_tags.push_back({50711, {3}}); }
    SECTION("three colours in a row") {
        raw.pattern = "RGB";
        raw.pattern_rows = 1;
        raw.pattern_columns = 3;
    }
    write_raw(path, raw);
    const auto image = starbench::load_image(path);
    CHECK(holds_visible_area(image, raw));
    CHECK(starbench::read_cfa_pattern(image.metadata(), 1, image.height()).unrecognised);
    const auto plan = plan_of_lights(directory / "lights", directory / "out", true);
    CHECK(has_finding(plan, starbench::preprocessing::Severity::problem,
                      "that Debayer does not know"));
}

TEST_CASE("filters of a single colour are no pattern", "[raw]") {
    const auto path = fresh_directory("raw_one_colour") / "frame.dng";
    RawFile raw;
    raw.pattern = "GGGG";
    write_raw(path, raw);
    const auto image = starbench::load_image(path);
    CHECK(holds_visible_area(image, raw));
    CHECK_FALSE(text_of(image.metadata(), "BAYERPAT"));
}

TEST_CASE("mixed lights cannot hide a colour pattern from preprocessing", "[raw]") {
    namespace pre = starbench::preprocessing;
    const auto directory = fresh_directory("raw_mixed_lights");
    const auto lights = directory / "lights";
    std::filesystem::create_directories(lights);
    RawFile ordinary;
    ordinary.pattern = GENERATE("", "RGGB");
    RawFile other;
    other.pattern = "GBGGRGRGRBGBGBGGRGGRGGBGBGBRGRGRGGBG";
    other.pattern_rows = other.pattern_columns = 6;
    const bool reverse = GENERATE(false, true);
    write_raw(lights / "001.dng", ordinary);
    const auto single = plan_of_lights(lights, directory / "out", true);
    write_raw(lights / "002.dng", ordinary);
    const auto same = plan_of_lights(lights, directory / "out", true);
    REQUIRE(single.groups.size() == 1);
    REQUIRE(same.groups.size() == 1);
    CHECK(same.groups.front().key == single.groups.front().key);
    if (!ordinary.pattern.empty()) {
        // Each Bayer light is debayered by its own pattern.
        RawFile shifted = ordinary;
        shifted.pattern = "BGGR";
        write_raw(lights / "002.dng", shifted);
        const auto bayer = plan_of_lights(lights, directory / "out", true);
        REQUIRE(bayer.groups.size() == 1);
        CHECK(bayer.groups.front().key == single.groups.front().key);
        write_raw(lights / "002.dng", ordinary);
    }
    write_raw(lights / (reverse ? "001.dng" : "002.dng"), other);
    const auto mixed = plan_of_lights(lights, directory / "out", true);
    CHECK(mixed.groups.size() == 2);
    CHECK(has_finding(mixed, pre::Severity::problem, "that Debayer does not know"));
    CHECK(has_finding(plan_of_lights(lights, directory / "out", false), pre::Severity::warning,
                      "are not debayered"));
}

TEST_CASE("lights of different colour filters are named and stacked apart", "[raw]") {
    namespace pre = starbench::preprocessing;
    const auto directory = fresh_directory("raw_mixed_stacks");
    const auto lights = directory / "lights";
    std::filesystem::create_directories(lights);
    RawFile ordinary;
    ordinary.pattern = GENERATE("", "RGGB");
    const std::string kind = ordinary.pattern.empty() ? "CFA mono" : "CFA Bayer";
    RawFile other;
    other.pattern = "GBGGRGRGRBGBGBGGRGGRGGBGBGBRGRGRGGBG";
    other.pattern_rows = other.pattern_columns = 6;
    write_raw(lights / "001.dng", ordinary);
    write_raw(lights / "002.dng", ordinary);
    const auto alone = plan_of_lights(lights, directory / "out", false);
    REQUIRE(alone.stacks.size() == 1);
    CHECK(alone.stacks.front().title.find("CFA") == std::string::npos);
    write_raw(lights / "003.dng", other);
    write_raw(lights / "004.dng", other);
    const auto plan = plan_of_lights(lights, directory / "out", false);
    REQUIRE(plan.groups.size() == 2);
    REQUIRE(plan.stacks.size() == 2);
    std::set<std::string> files;
    for (const auto& stack : plan.stacks) {
        REQUIRE(stack.stack.frames.size() == 2);
        files.insert(stack.file);
        const auto filters = [&](std::size_t k) {
            return pre::colour_filters_of(*plan.frames[stack.stack.frames[k]].facts);
        };
        CHECK(filters(0) == filters(1));
        CHECK(stack.title.find("CFA " + filters(0)) != std::string::npos);
        CHECK(stack.stack.key.ends_with("|CFA=" + filters(0)));
    }
    CHECK(files.size() == 2);
    std::set<std::string> titles;
    for (const auto& group : plan.groups) {
        titles.insert(pre::group_title(group, plan.frames));
    }
    REQUIRE(titles.size() == 2);
    CHECK(std::any_of(titles.begin(), titles.end(),
                      [&](const std::string& title) { return title.ends_with(kind); }));
    CHECK(std::any_of(titles.begin(), titles.end(),
                      [](const std::string& title) { return title.ends_with("CFA X-Trans"); }));
}

TEST_CASE("a pattern of another size is named as it is, a Bayer pattern by its four letters",
          "[raw]") {
    const auto directory = fresh_directory("raw_pattern_size");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.top = 0;
    raw.left = 0;
    raw.pattern_columns = 4;
    raw.pattern = "RGGBRGGB";
    write_raw(path, raw);
    CHECK(text_of(starbench::inspect_image(path).metadata, "BAYERPAT") == "RGGBRGGB");
    raw.pattern = "RGRGGBGB";
    write_raw(path, raw);
    CHECK(text_of(starbench::inspect_image(path).metadata, "BAYERPAT") == "RGGB");
}

TEST_CASE("a sensor without colour filters gives no pattern", "[raw]") {
    const auto directory = fresh_directory("raw_monochrome");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.pattern.clear();
    write_raw(path, raw);
    const Image image = starbench::load_image(path);
    CHECK(holds_visible_area(image, raw));
    CHECK_FALSE(text_of(image.metadata(), "BAYERPAT"));
}

TEST_CASE("raw files without a mosaic and damaged ones are refused", "[raw]") {
    const auto directory = fresh_directory("raw_refused");
    const auto path = directory / "frame.dng";
    RawFile raw;

    SECTION("an image that is already developed") {
        raw.pattern.clear();
        raw.channels = 3;
        write_raw(path, raw);
        CHECK_THROWS_WITH(starbench::inspect_image(path), ContainsSubstring("already developed"));
        CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("already developed"));
    }
    SECTION("cut short") {
        const std::string bytes = raw_bytes(raw);
        write_file(path, std::string_view(bytes).substr(0, bytes.size() * 2 / 3));
        CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("damaged or cut short"));
    }
    SECTION("no raw file at all") {
        write_file(path, "This is a text in a file with the name of a raw file. It is longer than "
                         "the bytes by which the formats are told apart.");
        CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("LibRaw"));
    }
}

TEST_CASE("a raw file is told from a TIFF file by its name and its first bytes", "[raw]") {
    const auto directory = fresh_directory("raw_detection");
    // A FITS file stays one under any name.
    const auto fits = directory / "frame.fits";
    Image grey(8, 6, 1);
    starbench::save_image(grey, fits);
    const auto misnamed = directory / "frame.nef";
    std::filesystem::copy_file(fits, misnamed);
    CHECK(starbench::inspect_image(misnamed).format == FileFormat::fits);

    if (starbench::format_available(FileFormat::tiff)) {
        const auto tiff = directory / "developed.tif";
        starbench::save_image(grey, tiff);
        CHECK(starbench::inspect_image(tiff).format == FileFormat::tiff);
    }
    // The first bytes of a CR2 file, under another name.
    for (const char* name : {"light.bin", "light.tif"}) {
        const auto canon = directory / name;
        write_file(canon, std::string("II*\0\x10\0\0\0CR\x02\0", 12) + std::string(200, '\0'));
        CHECK_THROWS_WITH(starbench::inspect_image(canon), ContainsSubstring("LibRaw"));
        CHECK(starbench::normalised_path(canon, {}) == directory / "light_n.fits");
        const auto decoder = starbench::detail::file_decoder(canon);
        CHECK(decoder == starbench::detail::file_decoder(directory / "light.cr2"));
        CHECK_THAT(decoder, ContainsSubstring("LibRaw "));
    }

    // A TIFF file whose first pixels read "CR" is none.
    if (starbench::format_available(FileFormat::tiff)) {
        const auto tiff = directory / "letters.tif";
        std::string bytes("II*\0\x28\0\0\0CR", 10);
        bytes.append(30, '\0');
        const std::array<std::array<std::uint16_t, 3>, 9> entries{{{256, 3, 4},
                                                                   {257, 3, 4},
                                                                   {258, 3, 16},
                                                                   {259, 3, 1},
                                                                   {262, 3, 1},
                                                                   {273, 4, 8},
                                                                   {277, 3, 1},
                                                                   {278, 3, 4},
                                                                   {279, 4, 32}}};
        const auto word = [&](std::uint32_t value) {
            bytes.push_back(static_cast<char>(value & 0xFFU));
            bytes.push_back(static_cast<char>(value >> 8U & 0xFFU));
        };
        word(9);
        for (const auto& [tag, type, value] : entries) {
            for (const std::uint32_t part :
                 {std::uint32_t{tag}, std::uint32_t{type}, 1U, 0U, std::uint32_t{value}, 0U}) {
                word(part);
            }
        }
        bytes.append(4, '\0');
        write_file(tiff, bytes);
        CHECK(starbench::load_image(tiff).width() == 4);
        CHECK(starbench::normalised_path(tiff, {}) == directory / "letters_n.tif");
        CHECK(starbench::detail::file_decoder(tiff).empty());
    }

    CHECK(starbench::format_from_extension("IMG_1.CR2") == FileFormat::raw);
    CHECK(starbench::format_from_extension("DSC_1.nef") == FileFormat::raw);
}

TEST_CASE("reading a raw file can be cancelled", "[raw]") {
    const auto directory = fresh_directory("raw_cancel");
    const auto path = directory / "frame.dng";
    const RawFile raw;
    write_raw(path, raw);
    const std::atomic<bool> cancel{true};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    CHECK_THROWS_AS(starbench::load_image(path, {}, context), starbench::ProcessCancelled);
    const starbench::FrameIO io;
    Image storage;
    CHECK_THROWS_AS(io.read(path, storage, context), starbench::ProcessCancelled);
    starbench::CosmeticCorrectionOptions options;
    options.defect_map = path;
    CHECK_THROWS_AS(starbench::cosmetic_defects(options, raw.right - raw.left, raw.bottom - raw.top,
                                                1, context),
                    starbench::ProcessCancelled);
    std::atomic<bool> stop{false};
    context.cancel = &stop;
    context.thread_limit = 1;
    context.progress = [&](double) { stop = true; };
    CHECK_THROWS_AS(io.read(path, storage, context), starbench::ProcessCancelled);

    double last = 0.0;
    starbench::ExecutionContext reporting;
    reporting.progress = [&](double fraction) {
        CHECK(fraction >= last);
        last = fraction;
    };
    static_cast<void>(starbench::load_image(path, {}, reporting));
    CHECK(last == 1.0);
}

TEST_CASE("cancellation stops a lossless JPEG tile between rows", "[raw]") {
    const auto bytes = lossless_jpeg(std::vector<std::uint16_t>(16 * 64, 512), 16);
    const starbench::detail::LosslessJpeg image(bytes_of(bytes));
    std::atomic<bool> cancel{false};
    starbench::ExecutionContext context;
    context.cancel = &cancel;
    std::size_t rows = 0;
    const auto receive = [&](std::span<const std::uint16_t>) {
        ++rows;
        cancel = true;
    };
    CHECK_THROWS_AS(image.decode(context, receive), starbench::ProcessCancelled);
    CHECK(rows == 1);
}

TEST_CASE("an error of the caller's progress function is not taken for a damaged raw file",
          "[raw]") {
    const auto directory = fresh_directory("raw_progress_error");
    const auto path = directory / "frame.dng";
    RawFile raw;
    raw.tile_width = GENERATE(0U, 32U);
    raw.tile_height = 32;
    write_raw(path, raw);
    starbench::ExecutionContext context;
    context.progress = [](double) { throw std::runtime_error("the window is closed"); };
    CHECK_THROWS_WITH(starbench::load_image(path, {}, context),
                      ContainsSubstring("the window is closed"));
}

TEST_CASE("rows and the preview of a raw file come from the decoded image", "[raw]") {
    const auto directory = fresh_directory("raw_rows");
    const auto path = directory / "frame.dng";
    const RawFile raw;
    write_raw(path, raw);
    const Image image = starbench::load_image(path);
    const starbench::ImageRowReader reader(path);
    CHECK_FALSE(reader.direct());
    const Image rows = reader.read_rows(7, 5);
    const auto all = image.plane(0);
    const auto some = rows.plane(0);
    CHECK(std::equal(some.begin(), some.end(),
                     all.begin() + static_cast<std::ptrdiff_t>(7 * image.width())));
    const starbench::ImagePreviewReader preview(path, {});
    CHECK(preview.read().width() <= image.width());
    const auto visible =
        (preview.width() * preview.height() + image.samples().size()) * sizeof(float);
    CHECK(preview.memory() == visible + raw.width * raw.height * sizeof(std::uint16_t));
}

TEST_CASE("a DNG mosaic must fit in the raw memory limit before it is allocated", "[raw]") {
    starbench::detail::DngPixels pixels;
    pixels.directory.width = 1024;
    pixels.directory.height = 513;
    pixels.directory.offsets = {8};
    CHECK_THROWS_WITH(starbench::detail::read_dng_mosaic(pixels, 1, {}),
                      ContainsSubstring("memory limit of 1 MiB"));
}

TEST_CASE("raw frames are calibrated and debayered into FITS files", "[raw]") {
    const auto directory = fresh_directory("raw_frames");
    const auto light = directory / "light.dng";
    const RawFile raw;
    write_raw(light, raw);
    // The same camera with the shutter closed: the black level alone.
    Image dark = starbench::load_image(light);
    std::fill(dark.samples().begin(), dark.samples().end(),
              static_cast<float>(raw.level / 65535.0));
    const auto master_dark = directory / "master_dark.fits";
    starbench::save_image(dark, master_dark);
    CHECK(starbench::preprocessing::frame_files(directory).size() == 2);

    starbench::CalibrationOptions options;
    options.master_dark = master_dark;
    starbench::CalibrationOutput output;
    output.directory = directory / "calibrated";
    const std::vector<std::filesystem::path> lights{light};
    const auto calibration = starbench::calibrate_frames(lights, options, output);
    REQUIRE(calibration.frames.size() == 1);
    CAPTURE(calibration.frames[0].error);
    REQUIRE(calibration.calibrated == 1);
    const auto calibrated = calibration.frames[0].output;
    CHECK(calibrated.filename() == "light_calibrated.fits");
    const Image result = starbench::load_image(calibrated);
    const double expected =
        static_cast<double>(raw_sample(raw, raw.top + 10, raw.left + 20) - raw.level) / 65535.0;
    CHECK(std::abs(static_cast<double>(result.at(20, 10)) - expected) < 1e-6);

    // Debayering takes the pattern from the calibrated file as from the raw file itself.
    const std::vector<std::filesystem::path> mosaics{calibrated, light};
    starbench::DebayerOutput colour;
    colour.directory = directory / "debayered";
    const auto debayering = starbench::debayer_frames(mosaics, {}, colour);
    REQUIRE(debayering.debayered == 2);
    REQUIRE(debayering.frames[1].outputs.size() == 1);
    CHECK(debayering.frames[1].outputs[0].filename() == "light_debayered.fits");
    CHECK(starbench::inspect_image(debayering.frames[1].outputs[0]).channels == 3);
}

TEST_CASE("a debayered raw frame shows each colour where the sensor saw it", "[raw]") {
    const auto directory = fresh_directory("raw_colours");
    const auto path = directory / "light.dng";
    RawFile raw;
    raw.pattern = GENERATE("RGGB", "BGGR", "GRBG", "GBRG");
    raw.top = GENERATE(2U, 3U);
    raw.left = GENERATE(4U, 5U);
    CAPTURE(raw.pattern, raw.top, raw.left);
    // An even light: red 3000, green 5000, blue 9000.
    raw.samples.resize(std::size_t{raw.width} * raw.height);
    for (std::uint32_t row = 0; row < raw.height; ++row) {
        for (std::uint32_t column = 0; column < raw.width; ++column) {
            const char colour = raw.pattern[(row + raw.top) % 2 * 2 + (column + raw.left) % 2];
            raw.samples[std::size_t{row} * raw.width + column] = colour == 'R'   ? 3000
                                                                 : colour == 'G' ? 5000
                                                                                 : 9000;
        }
    }
    write_raw(path, raw);
    starbench::DebayerOutput output;
    output.directory = directory / "debayered";
    const std::vector<std::filesystem::path> frames{path};
    const auto report = starbench::debayer_frames(frames, {}, output);
    REQUIRE(report.debayered == 1);
    const Image colour = starbench::load_image(report.frames[0].outputs[0]);
    REQUIRE(colour.channels() == 3);
    for (std::size_t channel = 0; channel < 3; ++channel) {
        const double expected = std::array{3000.0, 5000.0, 9000.0}[channel] / 65535.0;
        CAPTURE(channel);
        CHECK(std::abs(static_cast<double>(colour.at(30, 20, channel)) - expected) < 1e-6);
        CHECK(std::abs(static_cast<double>(colour.at(31, 21, channel)) - expected) < 1e-6);
    }
}

TEST_CASE("a night of raw files is stacked like the same night in FITS files",
          "[raw][preprocessing][preprocessing_run]") {
    namespace pre = starbench::preprocessing;
    const auto directory = fresh_directory("raw_night");
    starbench::test::SyntheticNights nights;
    nights.nights = 1;
    nights.filters = {""};
    nights.bayer = "RGGB";
    nights.odd_lights = false;
    starbench::test::write_synthetic_nights(directory / "fits", nights);
    const auto files = pre::frame_files(directory / "fits");
    for (const std::string& file : files) {
        const Image frame = starbench::load_image(file);
        RawFile raw;
        raw.width = static_cast<std::uint32_t>(frame.width());
        raw.height = static_cast<std::uint32_t>(frame.height());
        raw.top = 0;
        raw.left = 0;
        raw.bottom = raw.height;
        raw.right = raw.width;
        raw.white = 65535;
        raw.exposure = static_cast<std::uint32_t>(*number_of(frame.metadata(), "EXPTIME"));
        raw.tile_width = 64;
        raw.tile_height = 48;
        for (const float value : frame.samples()) {
            raw.samples.push_back(static_cast<std::uint16_t>(std::lround(value * 65535.0F)));
        }
        const auto target =
            directory / "raw" /
            std::filesystem::relative(file, directory / "fits").replace_extension(".dng");
        std::filesystem::create_directories(target.parent_path());
        write_raw(target, raw);
    }
    const auto stack = [&](const std::string& kind) {
        pre::Arrangement arrangement;
        arrangement.output_folder = (directory / ("out_" + kind)).generic_string();
        for (const std::string& path : pre::frame_files(directory / kind)) {
            arrangement.frames.push_back({path, std::nullopt, std::nullopt});
        }
        // No star catalogue here.
        arrangement.settings.of(pre::ProcessId::plate_solve).on = false;
        const auto plan = pre::make_plan(arrangement, pre::read_frames(arrangement));
        INFO(pre::findings_text(plan.findings));
        REQUIRE(plan.runnable());
        const auto report = pre::run_plan(plan);
        std::filesystem::path result;
        for (std::size_t i = 0; i < plan.steps.size(); ++i) {
            INFO(plan.steps[i].title << ": " << report.steps[i].reason);
            CHECK(report.steps[i].state == pre::StepState::done);
            if (plan.steps[i].kind == pre::StepKind::integration) {
                result = plan.steps[i].output;
            }
        }
        REQUIRE(std::filesystem::exists(result));
        return starbench::load_image(result);
    };
    const Image from_fits = stack("fits");
    const Image from_raw = stack("raw");
    REQUIRE(from_raw.channels() == 3);
    REQUIRE(from_raw.width() == from_fits.width());
    REQUIRE(from_raw.height() == from_fits.height());
    float largest = 0.0F;
    for (std::size_t i = 0; i < from_raw.samples().size(); ++i) {
        largest = std::max(largest, std::abs(from_raw.samples()[i] - from_fits.samples()[i]));
    }
    CHECK(largest < 1e-4F);
}

TEST_CASE("raw colour frames are drizzled as the same frames in FITS files", "[raw][drizzle]") {
    const auto directory = fresh_directory("raw_drizzle");
    starbench::test::Scene scene;
    for (std::size_t k = 0; k < 24; ++k) {
        const auto at = static_cast<double>(k);
        scene.stars.push_back({8.0 + std::fmod(at * 37.0, 80.0),
                               8.0 + std::fmod(at * 23.0, 64.0),
                               2.0 + 0.2 * at,
                               1.0,
                               {1.0, 0.8, 0.6}});
    }
    std::vector<Image> frames;
    std::vector<starbench::FrameTransform> transforms;
    for (unsigned k = 0; k < 4; ++k) {
        starbench::test::SceneFrame frame;
        frame.transform =
            starbench::test::similarity(frame.width, frame.height, 0.0, 0.4 * k, 0.3 * k);
        frame.mosaic = starbench::parse_cfa_pattern("RGGB");
        frame.seed = k + 1;
        Image image = starbench::test::render_scene(scene, frame);
        for (float& value : image.samples()) {
            value = static_cast<float>(std::lround(std::clamp(value, 0.0F, 1.0F) * 65535.0F)) /
                    65535.0F;
        }
        image.metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        if (k == 0) {
            starbench::set_image_weights(image.metadata(), std::array{0.5});
        }
        transforms.push_back(frame.transform);
        frames.push_back(std::move(image));
    }
    const auto fits = starbench::test::write_scene_record(directory, frames, transforms, 0);
    auto record = starbench::read_registration_record(fits);
    for (std::size_t k = 0; k < frames.size(); ++k) {
        RawFile raw;
        raw.width = raw.right = static_cast<std::uint32_t>(frames[k].width());
        raw.height = raw.bottom = static_cast<std::uint32_t>(frames[k].height());
        raw.top = raw.left = 0;
        raw.white = 65535;
        raw.tile_width = raw.width;
        raw.tile_height = raw.height;
        for (const float value : frames[k].samples()) {
            raw.samples.push_back(static_cast<std::uint16_t>(std::lround(value * 65535.0F)));
        }
        record.frames[k].input.replace_extension(".dng");
        write_raw(record.frames[k].input, raw);
    }
    record.reference.replace_extension(".dng");
    const auto raws = directory / "raw.json";
    starbench::write_registration_record(record, raws);

    starbench::DrizzleOptions options;
    options.integration.weighting = starbench::IntegrationWeighting::none;
    options.integration.rejection = starbench::IntegrationRejection::none;
    options.integration.temporary_directory = directory / "temporary";
    const auto expected = starbench::drizzle_frames(fits, options);
    // Only the raw files need the folder: their decoded copies are written there and go again.
    CHECK_THROWS_WITH(starbench::drizzle_frames(raws, options),
                      ContainsSubstring("temporary files"));
    std::filesystem::create_directories(options.integration.temporary_directory);
    const auto result = starbench::drizzle_frames(raws, options);
    CHECK(std::filesystem::is_empty(options.integration.temporary_directory));
    REQUIRE(result.report.colour_mosaic);
    REQUIRE(result.image.samples().size() == expected.image.samples().size());
    const auto same = [](float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); };
    CHECK(std::equal(result.image.samples().begin(), result.image.samples().end(),
                     expected.image.samples().begin(), same));

    // The stored weight of a mosaic is that of each colour drizzled from it.
    options.integration.weighting = starbench::IntegrationWeighting::stored;
    CHECK_THROWS_WITH(starbench::drizzle_frames(fits, options), ContainsSubstring("weights"));
    for (std::size_t k = 1; k < frames.size(); ++k) {
        starbench::set_image_weights(frames[k].metadata(), std::array{0.25});
    }
    const auto weighted = starbench::drizzle_frames(
        starbench::test::write_scene_record(directory / "weighted", frames, transforms, 0),
        options);
    REQUIRE(weighted.report.frames[1].weight.size() == 3);
    CHECK(weighted.report.frames[1].weight[2] == 0.5 * weighted.report.frames[0].weight[2]);
}

TEST_CASE("registered mosaics name no colour pattern", "[raw][registration]") {
    const auto directory = fresh_directory("raw_registered_mosaic");
    starbench::test::Scene scene;
    for (std::size_t k = 0; k < 30; ++k) {
        const auto at = static_cast<double>(k);
        scene.stars.push_back({12.0 + std::fmod(at * 53.0, 135.0),
                               12.0 + std::fmod(at * 31.0, 115.0), 3.0 + 0.3 * at, 1.3});
    }
    std::vector<Image> images;
    std::vector<std::filesystem::path> files;
    for (unsigned k = 0; k < 2; ++k) {
        starbench::test::SceneFrame frame;
        frame.width = 160;
        frame.height = 140;
        frame.transform = starbench::test::similarity(frame.width, frame.height, 0.0, 1.5 * k, k);
        frame.mosaic = starbench::parse_cfa_pattern("RGGB");
        frame.seed = k + 1;
        images.push_back(starbench::test::render_scene(scene, frame));
        images.back().metadata().keywords.push_back({"BAYERPAT", std::string("RGGB"), ""});
        files.push_back(directory / ("light_" + std::to_string(k) + ".fits"));
        starbench::save_image(images.back(), files.back());
    }
    starbench::RegistrationOptions options;
    options.reference = files[0];
    starbench::RegistrationOutput output;
    output.directory = directory / "out";
    output.record = "record.json";
    const auto report = starbench::register_frames(files, options, output);
    REQUIRE(report.registered == 2);
    CHECK(report.mosaics);
    CHECK(std::any_of(report.warnings.begin(), report.warnings.end(), [](const auto& warning) {
        return warning.find("Debayer the frames first") != std::string::npos;
    }));
    for (const auto& frame : report.frames) {
        CHECK_FALSE(text_of(starbench::inspect_image(frame.output).metadata, "BAYERPAT"));
    }
    const auto aligned = starbench::align_image(images[0], images[1], options);
    CHECK_FALSE(text_of(aligned.image.metadata(), "BAYERPAT"));
    CHECK_FALSE(aligned.warnings.empty());

    // The transformations alone, for Drizzle, leave the colours as they are.
    output.write_images = false;
    output.overwrite = true;
    CHECK_FALSE(starbench::register_frames(files, options, output).mosaics);
}

TEST_CASE("a raw file is never taken as corrected for overscan", "[raw][calibration]") {
    const auto directory = fresh_directory("raw_overscan");
    const auto path = directory / "light.dng";
    RawFile raw;
    write_raw(path, raw);
    const auto width = std::to_string(raw.right - raw.left);
    const auto height = std::to_string(raw.bottom - raw.top);
    const std::string image = "," + width + "," + height;
    starbench::CalibrationOptions options;
    starbench::CalibrationOutput output;
    output.directory = directory / "out";
    const std::vector<std::filesystem::path> lights{path};
    // The visible area has the size of the rectangle, but the overscan is not in it.
    options.overscan =
        starbench::parse_overscan("4,0" + image + "; 0,0,4," + height + " > 4,0" + image);
    const auto outside = starbench::calibrate_frames(lights, options, output);
    REQUIRE(outside.frames.size() == 1);
    CHECK(outside.calibrated == 0);
    CHECK_THAT(outside.frames[0].error, ContainsSubstring("lies outside"));
    starbench::FrameCombinationOptions combining;
    combining.overscan = starbench::overscan_text(options.overscan);
    CHECK_THROWS_WITH(starbench::combine_frames(lights, combining),
                      ContainsSubstring("lies outside"));
    // A region inside it is subtracted.
    options.overscan =
        starbench::parse_overscan("0,0" + image + "; 0,0,4," + height + " > 0,0" + image);
    const auto inside = starbench::calibrate_frames(lights, options, output);
    REQUIRE(inside.calibrated == 1);
    const Image before = starbench::load_image(path);
    const Image after = starbench::load_image(inside.frames[0].output);
    CHECK(after.at(20, 20) < before.at(20, 20));
}

TEST_CASE("normalised raw frames are written as FITS files", "[raw]") {
    starbench::LocalNormalisationOptions options;
    options.output_directory = "out";
    CHECK(starbench::normalised_path("night/IMG_1.CR2", options) ==
          std::filesystem::path("out") / "IMG_1_n.fits");
    CHECK(starbench::normalised_path("night/light.xisf", options) ==
          std::filesystem::path("out") / "light_n.xisf");
}

TEST_CASE("a loaded raw file is saved as FITS with its header, never as a raw file", "[raw]") {
    const auto directory = fresh_directory("raw_save");
    const auto path = directory / "frame.dng";
    write_raw(path);
    const std::string before = starbench::test::read_file(path);
    const Image image = starbench::load_image(path);

    CHECK_THROWS_WITH(starbench::save_image(image, path),
                      ContainsSubstring("can only be read, not written"));
    // Nor as another format under the name of a raw file.
    starbench::SaveOptions as_fits;
    as_fits.format = FileFormat::fits;
    CHECK_THROWS_WITH(starbench::save_image(image, path, as_fits),
                      ContainsSubstring("can only be read, not written"));
    CHECK(starbench::test::read_file(path) == before);

    // Nor is a raw file replaced that has the extension of another format.
    const std::string canon = std::string("II*\0\x10\0\0\0CR\x02\0", 12) + std::string(200, '\0');
    for (const char* name : {"light.tif", "light.fits", "light.xisf", "light.png", "light.json"}) {
        CAPTURE(name);
        const auto disguised = directory / name;
        starbench::test::write_file(disguised, canon);
        const auto refused = ContainsSubstring("never replaced");
        CHECK_THROWS_WITH(starbench::save_image(image, disguised, as_fits), refused);
        CHECK_THROWS_WITH(starbench::export_image(image, disguised, {}), refused);
        CHECK_THROWS_WITH(starbench::write_registration_record({}, disguised), refused);
        CHECK(starbench::test::read_file(disguised) == canon);
        std::filesystem::remove(disguised);
    }
    CHECK_THROWS_WITH(starbench::write_registration_record({}, path),
                      ContainsSubstring("can only be read, not written"));
    CHECK(starbench::test::read_file(path) == before);

    const auto fits = directory / "frame.fits";
    starbench::SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, fits, options);
    const Image again = starbench::load_image(fits);
    CHECK(std::equal(image.plane(0).begin(), image.plane(0).end(), again.plane(0).begin()));
    CHECK(text_of(again.metadata(), "BAYERPAT") == "RGGB");
    CHECK(text_of(again.metadata(), "INSTRUME") == "Teststar Mosaic 14");
}
