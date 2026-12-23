// SPDX-License-Identifier: GPL-3.0-or-later

// XISF reading and writing. Files read here are written by the engine (round trips), written
// directly with libXISF in the variants the engine's writer does not produce, or built by hand
// from the XISF 1.0 specification (sections 9.2, 10.3, 10.5, 10.6, 11.5) to test damaged and
// hostile headers and checksums.

#include "test_support.h"

#include "frames/acquisition.h"
#include "io/sha_digest.h"

#include <starbench/calibration.h>
#include <starbench/frame_combination.h>
#include <starbench/frame_weight.h>
#include <starbench/image.h>
#include <starbench/image_io.h>
#include <starbench/process.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <libxisf.h>

#include <algorithm>
#include <any>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FileFormat;
using starbench::HeaderKeyword;
using starbench::HeaderValue;
using starbench::Image;
using starbench::ImageIoError;
using starbench::SampleFormat;
using starbench::SaveOptions;

namespace {

Image test_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    std::mt19937 generator(4711);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    for (float& sample : image.samples()) {
        sample = distribution(generator);
    }
    image.samples()[0] = 0.0F;
    image.samples()[1] = 1.0F;
    image.samples()[2] = 0.5F;
    image.samples()[3] = 1.0e-6F;
    image.samples()[4] = 0.999999F;
    return image;
}

double tolerance_for(SampleFormat format) {
    switch (format) {
    case SampleFormat::uint8:
        return 0.5 / 255.0 + 1e-7;
    case SampleFormat::uint16:
        return 0.5 / 65535.0 + 1e-7;
    case SampleFormat::uint32:
        return 1e-7; // quantisation step 2.3e-10, below float resolution near 1
    default:
        return 0.0;
    }
}

std::size_t count_mismatches(const Image& expected, const Image& actual, double tolerance) {
    REQUIRE(actual.width() == expected.width());
    REQUIRE(actual.height() == expected.height());
    REQUIRE(actual.channels() == expected.channels());
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < expected.sample_count(); ++i) {
        const float a = expected.samples()[i];
        const float b = actual.samples()[i];
        const bool same =
            tolerance == 0.0
                ? (a == b || (std::isnan(a) && std::isnan(b)))
                : std::abs(static_cast<double>(a) - static_cast<double>(b)) <= tolerance;
        if (!same) {
            ++mismatches;
        }
    }
    return mismatches;
}

const HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

void require_load_error(const std::filesystem::path& path, const std::string& expected) {
    try {
        static_cast<void>(starbench::load_image(path));
        FAIL("load_image did not throw");
    } catch (const ImageIoError& error) {
        CHECK_THAT(error.what(), ContainsSubstring(path.filename().string()));
        CHECK_THAT(error.what(), ContainsSubstring(expected));
    }
    CHECK_THROWS_AS(starbench::inspect_image(path), ImageIoError);
}

// --- Files written directly with libXISF ------------------------------------------------------

template <typename T>
LibXISF::Image libxisf_image(std::size_t width, std::size_t height, std::size_t channels,
                             LibXISF::Image::SampleFormat format, const std::vector<T>& values,
                             LibXISF::Image::PixelStorage storage = LibXISF::Image::Planar) {
    const auto colour_space = channels >= 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray;
    LibXISF::Image image(width, height, channels, format, colour_space, storage);
    REQUIRE(image.imageDataSize() == values.size() * sizeof(T));
    std::memcpy(image.imageData(), values.data(), values.size() * sizeof(T));
    return image;
}

void save_with_libxisf(LibXISF::XISFWriter& writer, const std::filesystem::path& path) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    writer.save(file);
    file.close();
    REQUIRE(file.good());
}

void save_with_libxisf(const LibXISF::Image& image, const std::filesystem::path& path) {
    LibXISF::XISFWriter writer;
    writer.writeImage(image);
    save_with_libxisf(writer, path);
}

// Samples of a test image as float, in planar order, and the same values interleaved.
std::vector<float> planar_values(const Image& image) {
    return {image.samples().begin(), image.samples().end()};
}

std::vector<float> interleaved_values(const Image& image) {
    std::vector<float> values(image.sample_count());
    for (std::size_t pixel = 0; pixel < image.plane_size(); ++pixel) {
        for (std::size_t channel = 0; channel < image.channels(); ++channel) {
            values[pixel * image.channels() + channel] =
                image.samples()[channel * image.plane_size() + pixel];
        }
    }
    return values;
}

// --- Files built by hand ----------------------------------------------------------------------

constexpr std::uint64_t hand_built_attachment = 4096;

// A monolithic XISF file (9.2): signature, header length, reserved bytes, the XML header, zero
// padding up to byte 4096 and the attachment data there.
std::string hand_built_xisf(const std::string& xml, const std::string& attachment = {}) {
    REQUIRE(xml.size() + 16 <= hand_built_attachment);
    std::string bytes = "XISF0100";
    for (std::size_t i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<char>((xml.size() >> (8 * i)) & 0xFFU));
    }
    bytes.append(4, '\0');
    bytes += xml;
    bytes.resize(hand_built_attachment, '\0');
    bytes += attachment;
    return bytes;
}

std::string xisf_header(const std::string& content) {
    return R"(<?xml version="1.0" encoding="UTF-8"?>)"
           R"(<xisf version="1.0">)" +
           content + "</xisf>";
}

std::string u16_little_endian(std::initializer_list<std::uint16_t> values) {
    std::string bytes;
    for (const auto value : values) {
        bytes.push_back(static_cast<char>(value & 0xFFU));
        bytes.push_back(static_cast<char>(value >> 8U));
    }
    return bytes;
}

// A valid 2x2 UInt16 Gray image with its data attached at byte 4096.
std::string valid_hand_built_image(const std::string& extra_content = {}) {
    return hand_built_xisf(
        xisf_header(R"(<Image geometry="2:2:1" sampleFormat="UInt16" colorSpace="Gray" )"
                    R"(location="attachment:4096:8">)" +
                    extra_content + "</Image>"),
        u16_little_endian({0, 65535, 32768, 1}));
}

// Loads and inspects a file that may be damaged: either succeeds or throws ImageIoError. Returns
// whether loading succeeded.
bool load_survives(const std::filesystem::path& path) {
    bool loaded = false;
    try {
        static_cast<void>(starbench::load_image(path));
        loaded = true;
    } catch (const ImageIoError&) {
    } catch (const std::exception& error) {
        FAIL("load_image threw something other than ImageIoError: " << error.what());
    }
    try {
        static_cast<void>(starbench::inspect_image(path));
    } catch (const ImageIoError&) {
    } catch (const std::exception& error) {
        FAIL("inspect_image threw something other than ImageIoError: " << error.what());
    }
    return loaded;
}

std::uint32_t header_length(const std::string& bytes) {
    std::uint32_t length = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        length |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[8 + i])) << (8 * i);
    }
    return length;
}

} // namespace

// --- Round trips ------------------------------------------------------------------------------

TEST_CASE("XISF round trip for every sample format", "[xisf]") {
    const auto [format, channels] = GENERATE(table<SampleFormat, std::size_t>({
        {SampleFormat::float32, 1},
        {SampleFormat::float32, 3},
        {SampleFormat::uint8, 1},
        {SampleFormat::uint8, 3},
        {SampleFormat::uint16, 1},
        {SampleFormat::uint16, 3},
        {SampleFormat::uint32, 1},
        {SampleFormat::uint32, 3},
    }));
    CAPTURE(starbench::sample_format_name(format), channels);
    const auto directory = starbench::test::fresh_directory(
        "xisf_round_trip_" + std::string(starbench::sample_format_name(format)) + "_" +
        std::to_string(channels));
    const auto path = directory / "image.xisf";

    const Image original = test_image(37, 23, channels);
    SaveOptions options;
    options.sample_format = format;
    starbench::save_image(original, path, options);
    // The temporary file is gone.
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"image.xisf"});

    const auto info = starbench::inspect_image(path);
    CHECK(info.format == FileFormat::xisf);
    CHECK(info.width == 37);
    CHECK(info.height == 23);
    CHECK(info.channels == channels);
    CHECK(info.sample_format == format);

    const Image loaded = starbench::load_image(path);
    CHECK(count_mismatches(original, loaded, tolerance_for(format)) == 0);
    CHECK(loaded.samples()[0] == 0.0F);
    CHECK(loaded.samples()[1] == 1.0F);
    CHECK(loaded.metadata().keywords.empty());
    CHECK(loaded.metadata().icc_profile.empty());

    // What the writer declares, as libXISF reads it back.
    LibXISF::XISFReader reader;
    reader.open(new std::ifstream(path, std::ios::binary));
    REQUIRE(reader.imagesCount() == 1);
    const auto& stored = reader.getImage(0, false);
    CHECK(stored.pixelStorage() == LibXISF::Image::Planar);
    CHECK(stored.colorSpace() == (channels == 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray));
    CHECK(stored.compression() == LibXISF::DataBlock::None);
}

TEST_CASE("XISF integer formats clamp and round, float keeps everything", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_clamp");
    Image image(4, 1, 1);
    image.at(0, 0) = -0.25F;
    image.at(1, 0) = 1.5F;
    image.at(2, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(3, 0) = 0.5F;

    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, directory / "u16.xisf", options);
    const Image u16 = starbench::load_image(directory / "u16.xisf");
    CHECK(u16.at(0, 0) == 0.0F);
    CHECK(u16.at(1, 0) == 1.0F);
    CHECK(u16.at(2, 0) == 0.0F);
    CHECK(u16.at(3, 0) == static_cast<float>(32768.0 / 65535.0));

    starbench::save_image(image, directory / "f32.xisf");
    const Image f32 = starbench::load_image(directory / "f32.xisf");
    CHECK(f32.at(0, 0) == -0.25F);
    CHECK(f32.at(1, 0) == 1.5F);
    CHECK(std::isnan(f32.at(2, 0)));
}

TEST_CASE("XISF channels beyond the colour space are kept as alpha channels", "[xisf]") {
    const std::size_t channels = GENERATE(2U, 4U, 5U);
    CAPTURE(channels);
    const auto directory =
        starbench::test::fresh_directory("xisf_channels_" + std::to_string(channels));
    const auto path = directory / "image.xisf";
    const Image original = test_image(5, 4, channels);
    starbench::save_image(original, path);
    const Image loaded = starbench::load_image(path);
    CHECK(count_mismatches(original, loaded, 0.0) == 0);

    LibXISF::XISFReader reader;
    reader.open(new std::ifstream(path, std::ios::binary));
    CHECK(reader.getImage(0, false).colorSpace() ==
          (channels >= 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray));
}

TEST_CASE("XISF file names with non-ASCII characters", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_unicode");
    const auto path = directory / std::filesystem::path(u8"Ω Centauri – Ström 星雲.xisf");
    const Image original = test_image(6, 5, 3);
    starbench::save_image(original, path);
    CHECK(std::filesystem::exists(path));
    CHECK(count_mismatches(original, starbench::load_image(path), 0.0) == 0);
    CHECK(starbench::inspect_image(path).width == 6);
}

TEST_CASE("XISF metadata round trip", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_metadata");
    const auto path = directory / "image.xisf";

    Image image = test_image(8, 6, 3);
    auto& keywords = image.metadata().keywords;
    keywords = {
        {"OBJECT", std::string("M 31 'Andromeda'"), "target"},
        {"EXPTIME", 300.5, "seconds"},
        {"GAIN", std::int64_t{-120}, ""},
        {"BIG", std::int64_t{9007199254740993}, "beyond double precision"},
        {"TINY", 1.25e-300, ""},
        {"FLAG", true, "logical"},
        {"OFF", false, ""},
        {"UNDEF", std::monostate{}, "no value"},
        {"EMPTY", std::string(), "empty string"},
        {"COMMENT", std::monostate{}, "a comment & <markup>"},
        {"HISTORY", std::monostate{}, "processed"},
        {"", std::monostate{}, "blank keyword"},
        {"OBJECT", std::string("duplicate names keep their order"), ""},
        {"DATE-OBS", std::string("2026-12-03T21:15:00"), "start"},
        {"HIERARCH", std::monostate{}, "ESO DET CHIP = 'x'"},
    };
    std::vector<std::byte> icc(300);
    for (std::size_t i = 0; i < icc.size(); ++i) {
        icc[i] = static_cast<std::byte>((i * 37) & 0xFFU);
    }
    image.metadata().icc_profile = icc;

    // Keywords that describe storage, invalid names and values without a header representation.
    Image with_extras = image;
    auto& extras = with_extras.metadata().keywords;
    extras.push_back({"BITPIX", std::int64_t{16}, ""});
    extras.push_back({"NAXIS1", std::int64_t{8}, ""});
    extras.push_back({"ROWORDER", std::string("BOTTOM-UP"), ""});
    extras.push_back({"TOO-LONG-NAME", std::int64_t{1}, ""});
    extras.push_back({"bad name", std::int64_t{1}, ""});

    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(with_extras, path, options);
    const Image loaded = starbench::load_image(path);
    CHECK(loaded.metadata().keywords == image.metadata().keywords);
    CHECK(loaded.metadata().icc_profile == icc);
    CHECK(starbench::inspect_image(path).metadata == loaded.metadata());

    // Lower-case names are written in upper case.
    Image lower = test_image(3, 2, 1);
    lower.metadata().keywords = {{"filter", std::string("Ha"), ""}};
    starbench::save_image(lower, directory / "lower.xisf");
    const Image lower_loaded = starbench::load_image(directory / "lower.xisf");
    const auto* filter = find_keyword(lower_loaded, "FILTER");
    REQUIRE(filter != nullptr);
    CHECK(filter->value == HeaderValue{std::string("Ha")});
}

TEST_CASE("XISF keywords as stored by other writers", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_foreign_keywords");
    const auto path = directory / "image.xisf";
    LibXISF::Image image = libxisf_image<std::uint8_t>(2, 1, 1, LibXISF::Image::UInt8, {0, 255});
    image.addFITSKeyword({"SIMPLE", "T", "describes FITS storage"});
    image.addFITSKeyword({"BITPIX", "16", ""});
    image.addFITSKeyword({"NAXIS", "2", ""});
    image.addFITSKeyword({"NAXIS1", "2", ""});
    image.addFITSKeyword({"BZERO", "32768", ""});
    image.addFITSKeyword({"IMAGETYP", "'Master Light'", "Type of image"});
    image.addFITSKeyword({"PADDED", "'text    '", ""});
    image.addFITSKeyword({"QUOTE", "'it''s'", ""});
    image.addFITSKeyword({"XPIXSZ", "3.76", "Pixel size"});
    image.addFITSKeyword({"EXP", "1.5D2", ""});
    image.addFITSKeyword({"COUNT", "+42", ""});
    image.addFITSKeyword({"FLAG", "F", ""});
    image.addFITSKeyword({"UNDEF", "", "nothing"});
    image.addFITSKeyword({"RAW", "2026/12/03", "not a FITS value"});
    image.addFITSKeyword({"COMMENT", "", "commentary text"});
    image.addFITSKeyword({"HISTORY", "text in value", ""});
    save_with_libxisf(image, path);

    const Image loaded = starbench::load_image(path);
    CHECK(loaded.at(1, 0) == 1.0F);
    const std::vector<HeaderKeyword> expected{
        {"IMAGETYP", std::string("Master Light"), "Type of image"},
        {"PADDED", std::string("text"), ""},
        {"QUOTE", std::string("it's"), ""},
        {"XPIXSZ", 3.76, "Pixel size"},
        {"EXP", 150.0, ""},
        {"COUNT", std::int64_t{42}, ""},
        {"FLAG", false, ""},
        {"UNDEF", std::monostate{}, "nothing"},
        {"RAW", std::string("2026/12/03"), "not a FITS value"},
        {"COMMENT", std::monostate{}, "commentary text"},
        {"HISTORY", std::monostate{}, "text in value"},
    };
    CHECK(loaded.metadata().keywords == expected);
}

// --- Variants written directly with libXISF ---------------------------------------------------

TEST_CASE("XISF reads interleaved pixel storage", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_interleaved");
    const Image original = test_image(7, 5, 3);
    const auto values = interleaved_values(original);

    save_with_libxisf(
        libxisf_image(7, 5, 3, LibXISF::Image::Float32, values, LibXISF::Image::Normal),
        directory / "f32.xisf");
    CHECK(count_mismatches(original, starbench::load_image(directory / "f32.xisf"), 0.0) == 0);

    std::vector<std::uint16_t> u16(values.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        u16[i] = static_cast<std::uint16_t>(std::lround(values[i] * 65535.0F));
    }
    save_with_libxisf(libxisf_image(7, 5, 3, LibXISF::Image::UInt16, u16, LibXISF::Image::Normal),
                      directory / "u16.xisf");
    CHECK(count_mismatches(original, starbench::load_image(directory / "u16.xisf"),
                           tolerance_for(SampleFormat::uint16)) == 0);
}

TEST_CASE("XISF reads every compression codec with and without byte shuffling", "[xisf]") {
    const auto [codec, name] = GENERATE(table<LibXISF::DataBlock::CompressionCodec, std::string>({
        {LibXISF::DataBlock::Zlib, "zlib"},
        {LibXISF::DataBlock::LZ4, "lz4"},
        {LibXISF::DataBlock::LZ4HC, "lz4hc"},
        {LibXISF::DataBlock::ZSTD, "zstd"},
    }));
    const bool shuffle = GENERATE(false, true);
    CAPTURE(name, shuffle);
    if (!LibXISF::DataBlock::CompressionCodecSupported(codec)) {
        WARN("libXISF was built without " << name << "; that codec is not tested");
        return;
    }
    const auto directory =
        starbench::test::fresh_directory("xisf_codec_" + name + (shuffle ? "_sh" : ""));
    const auto path = directory / "image.xisf";

    Image original = test_image(64, 48, 3);
    // Some structure, so that every codec actually compresses.
    for (std::size_t i = 0; i < original.sample_count(); i += 3) {
        original.samples()[i] = 0.25F;
    }
    LibXISF::Image image =
        libxisf_image(64, 48, 3, LibXISF::Image::Float32, planar_values(original));
    image.setCompression(codec);
    image.setByteshuffling(shuffle);
    image.addFITSKeyword({"OBJECT", "'compressed'", ""});
    const std::vector<char> icc(200, 'p');
    image.setIccProfile(LibXISF::ByteArray(icc.data(), icc.size()));
    save_with_libxisf(image, path);

    const std::string bytes = starbench::test::read_file(path);
    CHECK_THAT(bytes.substr(0, 16 + header_length(bytes)),
               ContainsSubstring("compression=\"" + name + (shuffle ? "+sh" : "")));

    const Image loaded = starbench::load_image(path);
    CHECK(count_mismatches(original, loaded, 0.0) == 0);
    CHECK(loaded.metadata().icc_profile.size() == icc.size());
    CHECK(starbench::inspect_image(path).metadata == loaded.metadata());

    // UInt16 with two-byte items.
    std::vector<std::uint16_t> u16(original.sample_count());
    for (std::size_t i = 0; i < u16.size(); ++i) {
        u16[i] = static_cast<std::uint16_t>(i * 7);
    }
    LibXISF::Image integers = libxisf_image(64, 48, 3, LibXISF::Image::UInt16, u16);
    integers.setCompression(codec);
    integers.setByteshuffling(shuffle);
    save_with_libxisf(integers, directory / "u16.xisf");
    const Image loaded_u16 = starbench::load_image(directory / "u16.xisf");
    CHECK(loaded_u16.samples()[100] == static_cast<float>(700.0 / 65535.0));
}

TEST_CASE("XISF reads Float64 and UInt64 samples", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_64_bit");

    const std::vector<double> doubles{0.0, 1.0, -0.5, 2.5, 0.1234567890123, 1e-30};
    LibXISF::Image f64 = libxisf_image(3, 2, 1, LibXISF::Image::Float64, doubles);
    // Declared bounds do not rescale floating-point samples.
    f64.setBounds({-1.0, 5.0});
    save_with_libxisf(f64, directory / "f64.xisf");
    const Image loaded = starbench::load_image(directory / "f64.xisf");
    for (std::size_t i = 0; i < doubles.size(); ++i) {
        CHECK(loaded.samples()[i] == static_cast<float>(doubles[i]));
    }
    CHECK(starbench::inspect_image(directory / "f64.xisf").sample_format == SampleFormat::float64);

    const std::vector<std::uint64_t> integers{0, std::numeric_limits<std::uint64_t>::max(),
                                              std::uint64_t{1} << 63U, 12345};
    save_with_libxisf(libxisf_image(2, 2, 1, LibXISF::Image::UInt64, integers),
                      directory / "u64.xisf");
    const Image u64 = starbench::load_image(directory / "u64.xisf");
    CHECK(u64.samples()[0] == 0.0F);
    CHECK(u64.samples()[1] == 1.0F);
    CHECK(u64.samples()[2] == 0.5F);
    CHECK(starbench::inspect_image(directory / "u64.xisf").sample_format == SampleFormat::uint64);
}

TEST_CASE("XISF reads the first of several images", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_two_images");
    const auto path = directory / "image.xisf";
    LibXISF::XISFWriter writer;
    LibXISF::Image first =
        libxisf_image<std::uint16_t>(3, 1, 1, LibXISF::Image::UInt16, {0, 65535, 13107});
    first.addFITSKeyword({"IMAGE", "1", ""});
    LibXISF::Image second =
        libxisf_image<float>(2, 2, 3, LibXISF::Image::Float32, std::vector<float>(12, 0.75F));
    second.addFITSKeyword({"IMAGE", "2", ""});
    writer.writeImage(first);
    writer.writeImage(second);
    save_with_libxisf(writer, path);

    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.width() == 3);
    CHECK(loaded.channels() == 1);
    CHECK(loaded.at(2, 0) == static_cast<float>(13107.0 / 65535.0));
    REQUIRE(loaded.metadata().keywords.size() == 1);
    CHECK(loaded.metadata().keywords[0].value == HeaderValue{std::int64_t{1}});
    CHECK(starbench::inspect_image(path).width == 3);
}

// --- Conversion between formats ---------------------------------------------------------------

TEST_CASE("FITS to XISF to FITS keeps pixels and keywords", "[xisf][fits]") {
    const auto directory = starbench::test::fresh_directory("xisf_fits_conversion");
    Image original = test_image(19, 11, 3);
    original.metadata().keywords = {
        {"OBJECT", std::string("NGC 7000"), "target"},
        {"EXPTIME", 120.0, "[s]"},
        {"XBINNING", std::int64_t{2}, ""},
        {"COOLED", true, ""},
        {"COMMENT", std::monostate{}, "converted twice"},
        {"HISTORY", std::monostate{}, "step one"},
        {"NOTE",
         std::string("a string long enough to need continuation records in a FITS "
                     "header, with 'quotes' inside"),
         "and a comment"},
    };
    starbench::save_image(original, directory / "first.fits");
    const Image fits = starbench::load_image(directory / "first.fits");

    starbench::save_image(fits, directory / "middle.xisf");
    const Image xisf = starbench::load_image(directory / "middle.xisf");
    CHECK(count_mismatches(fits, xisf, 0.0) == 0);
    CHECK(xisf.metadata() == fits.metadata());

    starbench::save_image(xisf, directory / "last.fits");
    const Image back = starbench::load_image(directory / "last.fits");
    CHECK(count_mismatches(original, back, 0.0) == 0);
    CHECK(back.metadata() == fits.metadata());
    CHECK(back.metadata().keywords == original.metadata().keywords);
}

// --- Hand-built files -------------------------------------------------------------------------

TEST_CASE("XISF hand-built files: accepted variants", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_hand_built_valid");
    const auto path = directory / "image.xisf";

    starbench::test::write_file(path, valid_hand_built_image());
    Image loaded = starbench::load_image(path);
    CHECK(loaded.at(1, 0) == 1.0F);
    CHECK(loaded.at(0, 1) == static_cast<float>(32768.0 / 65535.0));

    // Inline and embedded data blocks (10.3), entities and comments in the header.
    starbench::test::write_file(
        path,
        hand_built_xisf(xisf_header(
            R"(<!-- a comment --><Image geometry="2:1:1" sampleFormat="UInt8" location="embedded">)"
            R"(<Data encoding="base64">AP8=</Data>)"
            R"(<FITSKeyword name="OBJECT" value="'A &amp; B &#x263A;'" comment=""/>)"
            R"(<Property id="Test:Vector" type="UI16Vector" length="2" location="inline:base64">)"
            R"(AQACAA==</Property>)"
            R"(<ICCProfile location="inline:base64">aWNj</ICCProfile></Image>)")));
    loaded = starbench::load_image(path);
    CHECK(loaded.at(0, 0) == 0.0F);
    CHECK(loaded.at(1, 0) == 1.0F);
    REQUIRE(loaded.metadata().keywords.size() == 1);
    CHECK(loaded.metadata().keywords[0].value == HeaderValue{std::string("A & B \xE2\x98\xBA")});
    CHECK(loaded.metadata().icc_profile.size() == 3);

    // Big-endian pixel data (10.4).
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(R"(<Image geometry="2:1:1" sampleFormat="UInt16" )"
                                          R"(byteOrder="big" location="attachment:4096:4"/>)"),
                              std::string("\x00\x01\xFF\xFF", 4)));
    loaded = starbench::load_image(path);
    CHECK(loaded.at(0, 0) == static_cast<float>(1.0 / 65535.0));
    CHECK(loaded.at(1, 0) == 1.0F);

    // An empty vector property.
    starbench::test::write_file(
        path,
        hand_built_xisf(xisf_header(R"(<Image geometry="1:1:1" sampleFormat="UInt8" )"
                                    R"(location="attachment:4096:1">)"
                                    R"(<Property id="Test:Empty" type="UI16Vector" length="0" )"
                                    R"(location="attachment:4097:0"/></Image>)"),
                        std::string("\xFF", 1)));
    loaded = starbench::load_image(path);
    CHECK(loaded.at(0, 0) == 1.0F);
}

TEST_CASE("XISF hand-built files: unsupported content", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_hand_built_unsupported");
    const auto path = directory / "image.xisf";
    const auto [image_element, attachment, expected] =
        GENERATE(table<std::string, std::string, std::string>({
            {R"(<Image geometry="1:1:3" sampleFormat="UInt8" colorSpace="CIELab" )"
             R"(location="attachment:4096:3"/>)",
             "abc", "CIE L*a*b*"},
            {R"(<Image geometry="1:1:1" sampleFormat="Complex32" location="attachment:4096:8"/>)",
             "12345678", "complex samples"},
            {R"(<Image geometry="1:1:1:1" sampleFormat="UInt8" location="attachment:4096:1"/>)",
             "a", "3 dimensions"},
            {R"(<Image geometry="1:1:1" sampleFormat="Int16" location="attachment:4096:2"/>)", "ab",
             "unknown sample format"},
            {R"(<Image geometry="1:1:1" sampleFormat="UInt8" colorSpace="CMYK" )"
             R"(location="attachment:4096:1"/>)",
             "a", "unknown colour space"},
            {R"x(<Image geometry="1:1:1" sampleFormat="UInt8" location="url(x.dat)"/>)x", "",
             "monolithic"},
            {R"(<Image geometry="1:1:1" sampleFormat="UInt8" location="inline:hex">ff</Image>)", "",
             "encoding 'hex'"},
            {R"(<Image geometry="1:1:1" sampleFormat="UInt8" compression="lzma:1" )"
             R"(location="attachment:4096:1"/>)",
             "a", "unknown compression codec 'lzma'"},
            {R"(<Thumbnail geometry="1:1:1" sampleFormat="UInt8" location="attachment:4096:1"/>)",
             "a", "no image"},
        }));
    CAPTURE(image_element);
    starbench::test::write_file(path, hand_built_xisf(xisf_header(image_element), attachment));
    require_load_error(path, expected);
}

TEST_CASE("XISF hostile headers are refused before libXISF acts on them", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_hostile");
    const auto path = directory / "image.xisf";
    std::string deep;
    for (int i = 0; i < 100; ++i) {
        deep += "<Nest>";
    }
    for (int i = 0; i < 100; ++i) {
        deep += "</Nest>";
    }
    const std::string image_start =
        R"(<Image geometry="2:2:1" sampleFormat="UInt16" location="attachment:4096:8">)";
    const auto [content, attachment, expected] =
        GENERATE_COPY(table<std::string, std::string, std::string>({
            // Geometry far larger than the data.
            {R"(<Image geometry="100000:100000:3" sampleFormat="Float32" )"
             R"(location="attachment:4096:8"/>)",
             "12345678", "needs"},
            // Attachment beyond the end of the file.
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" location="attachment:4096:800"/>)",
             "12345678", "outside the file"},
            // Attachment overlapping the header.
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" location="attachment:0:8"/>)",
             "12345678", "outside the file"},
            // Huge declared uncompressed size.
            {R"(<Image geometry="65536:65536:1" sampleFormat="UInt8" )"
             R"(compression="zlib:4294967296" location="attachment:4096:8"/>)",
             "12345678", "more than the codec can produce"},
            // Subblocks that read past the data.
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" compression="lz4:8" )"
             R"(subblocks="4,4:400,4" location="attachment:4096:8"/>)",
             "12345678", "do not add up"},
            // Subblocks that write past the declared size.
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" compression="lz4:8" )"
             R"(subblocks="4,400:4,4" location="attachment:4096:8"/>)",
             "12345678", "do not add up"},
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" compression="zlib+sh:8:99999" )"
             R"(location="attachment:4096:8"/>)",
             "12345678", "invalid compression"},
            {R"(<Image geometry="2:2:1" sampleFormat="UInt16" compression="zlib:8" )"
             R"(subblocks="4,x" location="attachment:4096:8"/>)",
             "12345678", "invalid subblocks"},
            // A property vector longer than its data.
            {image_start + R"(<Property id="P" type="F64Vector" length="1000000" )"
                           R"(location="inline:base64">AAAAAAAAAAA=</Property></Image>)",
             "12345678", "too small"},
            {image_start + R"(<Property id="P" type="F64Vector" length="1"/></Image>)", "12345678",
             "too small"},
            // A matrix whose element count overflows an int.
            {image_start + R"(<Property id="M" type="F32Matrix" rows="65536" columns="65536" )"
                           R"(location="inline:base64">AAAA</Property></Image>)",
             "12345678", "too large"},
            {image_start + R"x(<Property id="C" type="Complex64" value="()x" +
                 std::string(3000, '1') + R"x(,1)"/></Image>)x",
             "12345678", "too long"},
            {image_start + deep + "</Image>", "12345678", "nested too deeply"},
            {R"(<!DOCTYPE xisf [<!ENTITY a "aaaa">]>)", "", "document type"},
            {image_start + R"(<FITSKeyword name="A" name="B"/></Image>)", "12345678",
             "duplicate attribute"},
            {image_start + R"(<FITSKeyword name="A" value="&bogus;"/></Image>)", "12345678",
             "unknown entity"},
            {image_start + "</Image></Image>", "12345678", "end tag"},
            {image_start, "12345678", "does not match"},
        }));
    CAPTURE(content.substr(0, 200));
    starbench::test::write_file(path, hand_built_xisf(xisf_header(content), attachment));
    require_load_error(path, expected);
}

TEST_CASE("XISF preamble errors", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_preamble");
    const auto path = directory / "image.xisf";

    starbench::test::write_file(path, "XISF0100");
    require_load_error(path, "too short");

    std::string bytes = valid_hand_built_image();
    bytes[10] = '\x7F'; // header length far beyond the file
    starbench::test::write_file(path, bytes);
    require_load_error(path, "header length");

    bytes = valid_hand_built_image();
    bytes.replace(16, 5, "<xisX");
    starbench::test::write_file(path, bytes);
    require_load_error(path, "not valid XML");

    starbench::test::write_file(path, hand_built_xisf(R"(<xisf version="2.0"></xisf>)"));
    require_load_error(path, "not an XISF 1.0 header");
}

// --- Damaged files ----------------------------------------------------------------------------

TEST_CASE("XISF damaged copies of valid files only ever throw ImageIoError", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_damaged");
    const auto source = directory / "source.xisf";
    const auto damaged = directory / "damaged.xisf";

    const std::string variant =
        GENERATE(std::string("engine"), std::string("compressed"), std::string("hand-built"));
    CAPTURE(variant);
    if (variant == "engine") {
        Image image = test_image(16, 12, 3);
        image.metadata().keywords = {{"OBJECT", std::string("M 42"), "target"},
                                     {"EXPTIME", 60.0, ""},
                                     {"HISTORY", std::monostate{}, "made for damage"}};
        image.metadata().icc_profile.assign(64, std::byte{0x42});
        SaveOptions options;
        options.sample_format = SampleFormat::uint16;
        starbench::save_image(image, source, options);
    } else if (variant == "compressed") {
        const auto codec = LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::ZSTD)
                               ? LibXISF::DataBlock::ZSTD
                               : LibXISF::DataBlock::LZ4;
        std::vector<float> values(16 * 12 * 3);
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<float>(i % 17) / 17.0F;
        }
        LibXISF::Image image = libxisf_image(16, 12, 3, LibXISF::Image::Float32, values);
        image.setCompression(codec);
        image.setByteshuffling(true);
        image.addFITSKeyword({"OBJECT", "'M 42'", ""});
        image.setIccProfile(LibXISF::ByteArray("profile bytes", 13));
        save_with_libxisf(image, source);
    } else {
        starbench::test::write_file(
            source, valid_hand_built_image(
                        R"(<Property id="V" type="F64Vector" length="1" location="inline:base64">)"
                        R"(AAAAAAAA8D8=</Property>)"
                        R"(<Property id="M" type="UI8Matrix" rows="2" columns="2" )"
                        R"(location="embedded"><Data encoding="base64">AQIDBA==</Data></Property>)"
                        R"(<FITSKeyword name="OBJECT" value="'M 42'" comment="c"/>)"));
    }
    REQUIRE(load_survives(source));
    const std::string bytes = starbench::test::read_file(source);
    const std::size_t header_end = 16 + header_length(bytes);
    REQUIRE(header_end < bytes.size());

    // Truncated: never loads.
    std::size_t truncated_loads = 0;
    for (std::size_t length = 0; length < bytes.size();
         length += length < header_end + 64 ? 1 : 61) {
        starbench::test::write_file(damaged, bytes.substr(0, length));
        if (load_survives(damaged)) {
            ++truncated_loads;
        }
    }
    CHECK(truncated_loads == 0);

    // Single bytes of the preamble and the XML header changed.
    for (std::size_t position = 8; position < header_end; ++position) {
        for (const unsigned flip : {0x01U, 0x08U, 0x20U, 0x80U, 0xFFU}) {
            std::string copy = bytes;
            copy[position] = static_cast<char>(
                (static_cast<unsigned>(static_cast<unsigned char>(copy[position])) ^ flip) & 0xFFU);
            starbench::test::write_file(damaged, copy);
            static_cast<void>(load_survives(damaged));
        }
    }

    // Digits in the header replaced by other digits: sizes, positions and geometry change while
    // the XML stays well-formed.
    for (std::size_t position = 16; position < header_end; ++position) {
        if (bytes[position] < '0' || bytes[position] > '9') {
            continue;
        }
        for (const char digit : {'0', '1', '9'}) {
            std::string copy = bytes;
            copy[position] = digit;
            starbench::test::write_file(damaged, copy);
            static_cast<void>(load_survives(damaged));
        }
    }
}

// --- Row reads --------------------------------------------------------------------------------

namespace {

// Checks that single rows, the whole image and a selection of other ranges read with
// ImageRowReader equal the rows of load_image, bit for bit.
void check_row_reads(const std::filesystem::path& path, bool direct) {
    const starbench::ImageRowReader reader(path);
    CHECK(reader.direct() == direct);
    const Image whole = starbench::load_image(path);
    const std::size_t width = whole.width();
    const std::size_t height = whole.height();
    const std::size_t channels = whole.channels();
    std::vector<std::pair<std::size_t, std::size_t>> ranges{{0, height}};
    for (std::size_t row = 0; row < height; ++row) {
        ranges.emplace_back(row, 1);
        ranges.emplace_back(row, height - row);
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
                    if (std::bit_cast<std::uint32_t>(expected) !=
                        std::bit_cast<std::uint32_t>(actual)) {
                        ++mismatches;
                    }
                }
            }
        }
        CHECK(mismatches == 0);
    }
    CHECK(reader.read_rows(0, 1).metadata() == whole.metadata());
}

template <typename T> std::vector<T> random_values(std::size_t count, unsigned seed) {
    std::mt19937_64 generator(seed);
    std::vector<T> values(count);
    for (auto& value : values) {
        if constexpr (std::is_floating_point_v<T>) {
            value = static_cast<T>(static_cast<double>(generator() % 1000000U) / 7e5 - 0.2);
        } else {
            value = static_cast<T>(generator());
        }
    }
    return values;
}

template <typename T>
void write_random(const std::filesystem::path& path, LibXISF::Image::SampleFormat format,
                  LibXISF::Image::PixelStorage storage, std::size_t channels,
                  std::optional<LibXISF::DataBlock::CompressionCodec> codec = {}) {
    LibXISF::Image image =
        libxisf_image(13, 9, channels, format, random_values<T>(13 * 9 * channels, 99), storage);
    image.addFITSKeyword({"OBJECT", "'rows'", ""});
    if (codec) {
        image.setCompression(*codec);
        image.setByteshuffling(true);
    }
    save_with_libxisf(image, path);
}

} // namespace

TEST_CASE("XISF row reads equal whole-file reads for every sample format", "[xisf][rows]") {
    const auto directory = starbench::test::fresh_directory("xisf_rows");
    const auto storage = GENERATE(LibXISF::Image::Planar, LibXISF::Image::Normal);
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    CAPTURE(storage == LibXISF::Image::Planar, channels);
    const auto path = directory / "image.xisf";

    write_random<std::uint8_t>(path, LibXISF::Image::UInt8, storage, channels);
    check_row_reads(path, true);
    write_random<std::uint16_t>(path, LibXISF::Image::UInt16, storage, channels);
    check_row_reads(path, true);
    write_random<std::uint32_t>(path, LibXISF::Image::UInt32, storage, channels);
    check_row_reads(path, true);
    write_random<std::uint64_t>(path, LibXISF::Image::UInt64, storage, channels);
    check_row_reads(path, true);
    write_random<float>(path, LibXISF::Image::Float32, storage, channels);
    check_row_reads(path, true);
    write_random<double>(path, LibXISF::Image::Float64, storage, channels);
    check_row_reads(path, true);
}

TEST_CASE("XISF images larger than one block of reading load as their samples are stored",
          "[xisf]") {
    // A whole image attached without compression is read by several threads, a block of rows
    // each: the image here has several such blocks, with a last one that is shorter.
    const auto directory = starbench::test::fresh_directory("xisf_blocks");
    const std::size_t width = 1031;
    const std::size_t height = 1307;
    const std::size_t channels = 3;
    const std::size_t plane = width * height;
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };

    SECTION("32-bit floating point, one channel after the other: read straight into the image") {
        const auto values = random_values<float>(plane * channels, 7);
        const auto path = directory / "planar.xisf";
        save_with_libxisf(libxisf_image(width, height, channels, LibXISF::Image::Float32, values),
                          path);
        const Image loaded = starbench::load_image(path);
        REQUIRE(loaded.samples().size() == values.size());
        std::size_t mismatches = 0;
        for (std::size_t i = 0; i < values.size(); ++i) {
            mismatches += bits(loaded.samples()[i]) != bits(values[i]) ? 1U : 0U;
        }
        CHECK(mismatches == 0);
    }

    SECTION("32-bit floating point, the channels of each pixel together") {
        const auto values = random_values<float>(plane * channels, 8);
        const auto path = directory / "normal.xisf";
        save_with_libxisf(libxisf_image(width, height, channels, LibXISF::Image::Float32, values,
                                        LibXISF::Image::Normal),
                          path);
        const Image loaded = starbench::load_image(path);
        REQUIRE(loaded.samples().size() == values.size());
        std::size_t mismatches = 0;
        for (std::size_t pixel = 0; pixel < plane; ++pixel) {
            for (std::size_t channel = 0; channel < channels; ++channel) {
                mismatches += bits(loaded.samples()[channel * plane + pixel]) !=
                                      bits(values[pixel * channels + channel])
                                  ? 1U
                                  : 0U;
            }
        }
        CHECK(mismatches == 0);
    }

    SECTION("16-bit integers give what the same data give compressed, decoded as a whole") {
        if (!LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::Zlib)) {
            WARN("libXISF was built without zlib; the comparison is not made");
            return;
        }
        const auto values = random_values<std::uint16_t>(plane * channels, 9);
        const auto storage = GENERATE(LibXISF::Image::Planar, LibXISF::Image::Normal);
        LibXISF::Image image =
            libxisf_image(width, height, channels, LibXISF::Image::UInt16, values, storage);
        save_with_libxisf(image, directory / "attached.xisf");
        image.setCompression(LibXISF::DataBlock::Zlib);
        save_with_libxisf(image, directory / "compressed.xisf");
        const Image attached = starbench::load_image(directory / "attached.xisf");
        const Image compressed = starbench::load_image(directory / "compressed.xisf");
        REQUIRE(attached.samples().size() == compressed.samples().size());
        std::size_t mismatches = 0;
        for (std::size_t i = 0; i < attached.samples().size(); ++i) {
            mismatches += bits(attached.samples()[i]) != bits(compressed.samples()[i]) ? 1U : 0U;
        }
        CHECK(mismatches == 0);
        CHECK(attached.metadata() == compressed.metadata());
    }
}

TEST_CASE("XISF row reads of files written by the engine", "[xisf][rows]") {
    const auto directory = starbench::test::fresh_directory("xisf_rows_engine");
    const auto format = GENERATE(SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32,
                                 SampleFormat::float32);
    CAPTURE(static_cast<int>(format));
    SaveOptions options;
    options.sample_format = format;
    const auto path = directory / "image.xisf";
    starbench::save_image(starbench::test::varied_image(31, 17, 3, 8), path, options);
    check_row_reads(path, true);
}

TEST_CASE("XISF row reads of big-endian and of compressed or embedded data", "[xisf][rows]") {
    const auto directory = starbench::test::fresh_directory("xisf_rows_special");
    const auto path = directory / "image.xisf";

    // Big-endian samples (10.4), 2 x 3 pixels.
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(R"(<Image geometry="2:3:1" sampleFormat="UInt16" )"
                                          R"(byteOrder="big" location="attachment:4096:12"/>)"),
                              std::string("\x00\x01\xFF\xFF\x12\x34\x80\x00\x00\x00\xAB\xCD", 12)));
    check_row_reads(path, true);

    // Embedded data: not attached, so read through the whole image.
    starbench::test::write_file(
        path, hand_built_xisf(
                  xisf_header(R"(<Image geometry="2:1:1" sampleFormat="UInt8" location="embedded">)"
                              R"(<Data encoding="base64">AP8=</Data></Image>)")));
    check_row_reads(path, false);

    // Compressed data: read through the whole image as well.
    if (LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::Zlib)) {
        write_random<std::uint16_t>(path, LibXISF::Image::UInt16, LibXISF::Image::Planar, 3,
                                    LibXISF::DataBlock::Zlib);
        check_row_reads(path, false);
        write_random<float>(path, LibXISF::Image::Float32, LibXISF::Image::Normal, 3,
                            LibXISF::DataBlock::Zlib);
        check_row_reads(path, false);
    } else {
        WARN("libXISF was built without zlib; compressed row reads are not tested");
    }
}

TEST_CASE("Combining compressed XISF frames decodes them to temporary files", "[xisf][frames]") {
    if (!LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::Zlib)) {
        WARN("libXISF was built without zlib; combining compressed frames is not tested");
        return;
    }
    const auto directory = starbench::test::fresh_directory("xisf_combine_compressed");
    const auto temporary = directory / "temporary";
    std::filesystem::create_directories(temporary);
    std::vector<std::filesystem::path> plain;
    std::vector<std::filesystem::path> mixed;
    for (unsigned k = 0; k < 5; ++k) {
        const Image frame = test_image(40, 30, 3);
        Image shifted = frame;
        for (float& sample : shifted.samples()) {
            sample += 0.01F * static_cast<float>(k);
        }
        const auto fits = directory / ("frame_" + std::to_string(k) + ".fits");
        starbench::save_image(shifted, fits);
        plain.push_back(fits);
        if (k % 2 == 0) {
            const auto xisf = directory / ("frame_" + std::to_string(k) + ".xisf");
            LibXISF::Image image =
                libxisf_image(40, 30, 3, LibXISF::Image::Float32, planar_values(shifted));
            image.setCompression(LibXISF::DataBlock::Zlib);
            save_with_libxisf(image, xisf);
            mixed.push_back(xisf);
        } else {
            mixed.push_back(fits);
        }
    }
    starbench::FrameCombinationOptions options;
    options.temporary_directory = temporary;
    options.memory_budget = 40 * 3 * 5 * 4 * 7; // seven rows of all frames
    const auto reference = starbench::combine_frames(plain, options);
    const auto result = starbench::combine_frames(mixed, options);
    CHECK(reference.report.decoded_frames == 0);
    CHECK(result.report.decoded_frames == 3);
    CHECK(result.report.strip_count == 5);
    CHECK(std::equal(result.image.samples().begin(), result.image.samples().end(),
                     reference.image.samples().begin()));
    CHECK(starbench::test::directory_entries(temporary).empty());

    // Removed also after a failure that comes after the decoding: a frame of zeros cannot be
    // normalised multiplicatively.
    starbench::save_image(Image(40, 30, 3), directory / "zero.fits");
    mixed.push_back(directory / "zero.fits");
    options.normalisation = starbench::FrameNormalisation::multiplicative;
    CHECK_THROWS_AS(starbench::combine_frames(mixed, options), starbench::ProcessError);
    CHECK(starbench::test::directory_entries(temporary).empty());
}

TEST_CASE("XISF row reads report a file that became shorter", "[xisf][rows]") {
    const auto directory = starbench::test::fresh_directory("xisf_rows_truncated");
    const auto path = directory / "image.xisf";
    write_random<float>(path, LibXISF::Image::Float32, LibXISF::Image::Planar, 1);
    const starbench::ImageRowReader reader(path);
    REQUIRE(reader.direct());
    const std::string bytes = starbench::test::read_file(path);
    starbench::test::write_file(path, bytes.substr(0, bytes.size() - 20));
    std::vector<float> rows(13);
    CHECK_THROWS_WITH(reader.read_rows(8, 1, rows), ContainsSubstring("the file changed"));
    CHECK_THROWS_AS(reader.read_rows(0, 1, rows), ImageIoError);
}

// --- Display function -------------------------------------------------------------------------

namespace {

using starbench::DisplayFunction;
using starbench::DisplayFunctionChannel;

// The attributes of a DisplayFunction element as the specification writes them (11.9.1).
std::string display_function_attributes(const std::string& m, const std::string& s,
                                        const std::string& h, const std::string& l,
                                        const std::string& r) {
    return R"( m=")" + m + R"(" s=")" + s + R"(" h=")" + h + R"(" l=")" + l + R"(" r=")" + r + '"';
}

// A valid hand-built image of 2 x 1 pixels of UInt8 128 with channels channels (Gray or RGB),
// with content inside its Image element and top_level before it in the root element.
std::string hand_built_with(std::size_t channels, const std::string& content,
                            const std::string& top_level = {}) {
    const std::string colour_space = channels == 3 ? "RGB" : "Gray";
    return hand_built_xisf(
        xisf_header(top_level + R"(<Image geometry="2:1:)" + std::to_string(channels) +
                    R"(" sampleFormat="UInt8" colorSpace=")" + colour_space +
                    R"(" location="attachment:4096:)" + std::to_string(2 * channels) + R"(">)" +
                    content + "</Image>"),
        std::string(2 * channels, '\x80'));
}

DisplayFunction loaded_display_function(const std::filesystem::path& path) {
    const Image loaded = starbench::load_image(path);
    CHECK(loaded.at(1, 0, loaded.channels() - 1) == static_cast<float>(128.0 / 255.0));
    const auto& inspected = starbench::inspect_image(path).metadata.display_function;
    REQUIRE(loaded.metadata().display_function.has_value());
    CHECK(inspected == loaded.metadata().display_function);
    return *loaded.metadata().display_function;
}

// The file with the value of XISF:CreationTime blanked: libXISF writes the time of writing.
std::string without_creation_time(std::string bytes) {
    const std::string property = R"("XISF:CreationTime" type="TimePoint" value=")";
    const auto start = bytes.find(property);
    REQUIRE(start != std::string::npos);
    const auto value = start + property.size();
    const auto end = bytes.find('"', value);
    REQUIRE(end != std::string::npos);
    bytes.replace(value, end - value, std::string(end - value, '-'));
    return bytes;
}

// A display function with values whose shortest text needs many digits, and a name with
// characters that XML must escape (and text that looks like an attachment location).
DisplayFunction awkward_display_function() {
    DisplayFunction function;
    function.channels[0] = {0.1, 1.0 / 3.0, 0.7, -0.1, 1.25};
    function.channels[1] = {0.000735, 0.003758, 1.0, 0.0, 1.0};
    function.channels[2] = {std::nextafter(0.5, 0.0), 1e-7, std::nextafter(1.0, 0.0), -1e-300,
                            1e300};
    function.channels[3] = {1.0, 0.0, 0.0, -0.0, 2.0};
    function.name = "A & \"B\" <c> 'd'\ttab\nline \xE2\x98\xBA location='attachment:9:9'";
    return function;
}

} // namespace

// The property XISF:CreationTime of a unit's metadata (XISF 1.0, 11.2) says when it was
// written; libXISF writes it with every file. In a FITS file DATE says the same and is the
// writer's own (FITS Standard 4.4.2.1), so the FITS keywords of an XISF file neither give a
// DATE to the image nor take one from it.
TEST_CASE("XISF files say when they were written, and their keywords hold no DATE", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_written");
    const auto path = directory / "image.xisf";

    SECTION("a file the engine writes") {
        Image image(3, 2, 1);
        const std::vector<HeaderKeyword> kept{
            {"DATE-OBS", std::string("2026-11-07T21:14:03"), "start of the exposure"}};
        image.metadata().keywords = kept;
        image.metadata().keywords.push_back({"DATE", std::string("2001-02-03T04:05:06"), ""});
        starbench::save_image(image, path);

        const auto info = starbench::inspect_image(path);
        // UTC as ISO 8601, to the second at least.
        REQUIRE(info.written.size() >= 19);
        CHECK(info.written[4] == '-');
        CHECK(info.written[10] == 'T');
        CHECK(info.written.substr(0, 2) == "20");
        CHECK(starbench::inspect_image_header(path).written == info.written);
        CHECK_THAT(starbench::test::read_file(path),
                   ContainsSubstring("value=\"" + info.written + "\""));
        CHECK(info.metadata.keywords == kept);
        CHECK(starbench::load_image(path).metadata().keywords == kept);
        CHECK(starbench::test::read_file(path).find("2001-02-03") == std::string::npos);
    }

    SECTION("files of other writers") {
        const std::string keywords =
            R"(<FITSKeyword name="DATE" value="'2019-08-17T02:30:00'" comment="file creation"/>)"
            R"(<FITSKeyword name="DATE-OBS" value="'2019-08-17T02:25:00'" comment=""/>)";
        const std::vector<HeaderKeyword> kept{{"DATE-OBS", std::string("2019-08-17T02:25:00"), ""}};
        const auto written_with = [&](const std::string& top_level) {
            starbench::test::write_file(path, hand_built_with(1, keywords, top_level));
            const auto info = starbench::inspect_image(path);
            CHECK(info.metadata.keywords == kept);
            CHECK(starbench::load_image(path).metadata().keywords == kept);
            CHECK(starbench::inspect_image_header(path).written == info.written);
            return info.written;
        };
        // A TimePoint, in the attribute.
        CHECK(
            written_with(
                R"(<Metadata><Property id="XISF:CreatorApplication" type="String">Other</Property>)"
                R"(<Property id="XISF:CreationTime" type="TimePoint")"
                R"( value=" 2019-08-17T02:31:07Z "/>)"
                R"(</Metadata>)") == "2019-08-17T02:31:07Z");
        // As the text of a String.
        CHECK(written_with(
                  R"(<Metadata><Property id="XISF:CreationTime" type="String">2019-08-17T02:31:07Z)"
                  R"(</Property></Metadata>)") == "2019-08-17T02:31:07Z");
        // Without the property, without the element, and a property of that id elsewhere.
        CHECK(
            written_with(
                R"(<Metadata><Property id="XISF:CreatorApplication" type="String">Other</Property>)"
                R"(</Metadata>)")
                .empty());
        CHECK(written_with({}).empty());
        CHECK(written_with(R"(<Property id="XISF:CreationTime" type="TimePoint" value="1"/>)")
                  .empty());
    }
}

TEST_CASE("XISF reads the display function of an image", "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_read");
    const auto path = directory / "image.xisf";

    SECTION("three channels, every attribute, as the specification's example writes them") {
        starbench::test::write_file(
            path,
            hand_built_with(3, "<DisplayFunction" +
                                   display_function_attributes("0.000735:0.000735:0.000735:0.5",
                                                               "0.003758:0.003758:0.003758:0",
                                                               "1:1:1:1", "0:0:0:0", "1:1:1:1") +
                                   R"( name="AutoStretch"/>)"));
        const DisplayFunction function = loaded_display_function(path);
        for (std::size_t c = 0; c < 3; ++c) {
            CHECK(function.channels[c] ==
                  DisplayFunctionChannel{0.000735, 0.003758, 1.0, 0.0, 1.0});
        }
        CHECK(function.channels[3] == DisplayFunctionChannel{});
        CHECK(function.name == "AutoStretch");
        CHECK_FALSE(function.identity());
    }

    SECTION("every parameter different, with spaces, signs and exponents") {
        starbench::test::write_file(
            path,
            hand_built_with(3, "<DisplayFunction" +
                                   display_function_attributes(
                                       "0.1:0.2:0.3:0.4", " 0.01 :0.02:0.03:0.04",
                                       "0.9:0.8:+0.7:6E-1", "-0.1:-2e-2:-0.003:-0", "1:1.5:2:3E0") +
                                   "/>"));
        const DisplayFunction function = loaded_display_function(path);
        CHECK(function.channels[0] == DisplayFunctionChannel{0.1, 0.01, 0.9, -0.1, 1.0});
        CHECK(function.channels[1] == DisplayFunctionChannel{0.2, 0.02, 0.8, -0.02, 1.5});
        CHECK(function.channels[2] == DisplayFunctionChannel{0.3, 0.03, 0.7, -0.003, 2.0});
        CHECK(function.channels[3] == DisplayFunctionChannel{0.4, 0.04, 0.6, 0.0, 3.0});
        CHECK(function.name.empty());
    }

    SECTION("one channel") {
        starbench::test::write_file(
            path,
            hand_built_with(1, "<DisplayFunction" +
                                   display_function_attributes("0.25:0.5:0.5:0.5", "0.1:0:0:0",
                                                               "0.95:1:1:1", "0:0:0:0", "1:1:1:1") +
                                   "/>"));
        const DisplayFunction function = loaded_display_function(path);
        CHECK(function.channels[0] == DisplayFunctionChannel{0.25, 0.1, 0.95, 0.0, 1.0});
        for (std::size_t c = 1; c < 4; ++c) {
            CHECK(function.channels[c].identity());
        }
    }

    SECTION("the identity is read as the file has it") {
        starbench::test::write_file(
            path,
            hand_built_with(3, "<DisplayFunction" +
                                   display_function_attributes("0.5:0.5:0.5:0.5", "0:0:0:0",
                                                               "1:1:1:1", "0:0:0:0", "1:1:1:1") +
                                   "/>"));
        CHECK(loaded_display_function(path).identity());
    }

    SECTION("at the top level, named by a Reference element of the image") {
        starbench::test::write_file(
            path, hand_built_with(3, R"(<Reference ref="Gentle"/>)",
                                  R"(<DisplayFunction uid="Other")" +
                                      display_function_attributes("0.1:0.1:0.1:0.5", "0:0:0:0",
                                                                  "1:1:1:1", "0:0:0:0", "1:1:1:1") +
                                      R"(/><DisplayFunction uid="Gentle")" +
                                      display_function_attributes("0.3:0.3:0.3:0.5", "0:0:0:0",
                                                                  "1:1:1:1", "0:0:0:0", "1:1:1:1") +
                                      "/>"));
        CHECK(loaded_display_function(path).channels[0].midtones == 0.3);
    }

    SECTION("a file without one has none") {
        starbench::test::write_file(path, hand_built_with(3, ""));
        CHECK_FALSE(starbench::load_image(path).metadata().display_function.has_value());
        CHECK_FALSE(starbench::inspect_image(path).metadata.display_function.has_value());
        // A top-level display function that the image does not name is not the image's.
        starbench::test::write_file(
            path, hand_built_with(3, "",
                                  R"(<DisplayFunction uid="Unused")" +
                                      display_function_attributes("0.1:0.1:0.1:0.5", "0:0:0:0",
                                                                  "1:1:1:1", "0:0:0:0", "1:1:1:1") +
                                      "/>"));
        CHECK_FALSE(starbench::load_image(path).metadata().display_function.has_value());
    }
}

TEST_CASE("XISF leaves out a malformed display function and reads the image",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_malformed");
    const auto path = directory / "image.xisf";
    const std::string mid = "0.5:0.5:0.5:0.5";
    const std::string zero = "0:0:0:0";
    const std::string one = "1:1:1:1";
    const auto [m, s, h, l, r] =
        GENERATE_COPY(table<std::string, std::string, std::string, std::string, std::string>({
            {"0.25:0.25:0.25", zero, one, zero, one},         // three values
            {"0.25:0.25:0.25:0.5:0.5", zero, one, zero, one}, // five values
            {"0.25,0.25,0.25,0.5", zero, one, zero, one},     // commas
            {"0.25:x:0.25:0.5", zero, one, zero, one},        // not a number
            {"0.25::0.25:0.5", zero, one, zero, one},         // an empty value
            {"0.25:nan:0.25:0.5", zero, one, zero, one},      // NaN
            {mid, zero, "1:inf:1:1", zero, one},              // infinite
            {"1.5:0.25:0.25:0.5", zero, one, zero, one},      // m above 1
            {"-0.1:0.25:0.25:0.5", zero, one, zero, one},     // m below 0
            {mid, "-0.1:0:0:0", one, zero, one},              // s below 0
            {mid, zero, "1:1.1:1:1", zero, one},              // h above 1
            {mid, "0.6:0:0:0", "0.5:1:1:1", zero, one},       // s above h
            {mid, zero, one, "0:0.1:0:0", one},               // l above 0
            {mid, zero, one, zero, "1:1:0.9:1"},              // r below 1
            {mid, zero, one, zero, "1E999:1:1:1"},            // not finite
        }));
    CAPTURE(m, s, h, l, r);
    starbench::test::write_file(
        path,
        hand_built_with(3, "<DisplayFunction" + display_function_attributes(m, s, h, l, r) + "/>"));
    const Image loaded = starbench::load_image(path);
    CHECK(loaded.at(1, 0, 2) == static_cast<float>(128.0 / 255.0));
    CHECK_FALSE(loaded.metadata().display_function.has_value());
    CHECK_FALSE(starbench::inspect_image(path).metadata.display_function.has_value());
}

TEST_CASE("XISF leaves out a display function without a mandatory attribute",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_missing");
    const auto path = directory / "image.xisf";
    // All five attributes are mandatory (11.9.1): the specification gives no defaults for an
    // omitted one. The values are valid, so that only the missing attribute decides.
    const std::string missing = GENERATE("", "m", "s", "h", "l", "r");
    CAPTURE(missing);
    std::string element = "<DisplayFunction";
    for (const auto& [name, values] :
         {std::pair{"m", "0.25:0.5:0.5:0.5"}, std::pair{"s", "0:0:0:0"}, std::pair{"h", "1:1:1:1"},
          std::pair{"l", "0:0:0:0"}, std::pair{"r", "1:1:1:1"}}) {
        if (missing != name) {
            element += std::string(" ") + name + "=\"" + values + '"';
        }
    }
    starbench::test::write_file(path, hand_built_with(1, element + "/>"));
    CHECK(starbench::load_image(path).metadata().display_function.has_value() == missing.empty());
}

TEST_CASE("XISF reads a display function at the ends of its ranges", "[xisf][display_function]") {
    // The ranges of 8.5.6 with their ends: m, s and h in 0..1 with s <= h, l <= 0, r >= 1.
    // Equal clipping points, a midtones balance of 0 or 1 and the largest expansions are valid
    // functions, read and written back as they are.
    const auto directory = starbench::test::fresh_directory("xisf_display_function_ends");
    struct Case {
        const char* m;
        const char* s;
        const char* h;
        const char* l;
        const char* r;
        DisplayFunction expected;
    };
    DisplayFunction midtones;
    midtones.channels[0].midtones = 0.0;
    midtones.channels[1].midtones = 1.0;
    DisplayFunction equal;
    equal.channels[0] = {0.5, 0.3, 0.3, 0.0, 1.0};
    equal.channels[1] = {0.5, 0.0, 0.0, 0.0, 1.0};
    equal.channels[2] = {0.5, 1.0, 1.0, 0.0, 1.0};
    equal.channels[3] = {0.0, 1.0, 1.0, 0.0, 1.0};
    DisplayFunction expansion;
    expansion.channels[0].low = -1e300;
    expansion.channels[0].high = 1e300;
    expansion.channels[1].low = -1.0;
    expansion.channels[2].high = 2.0;
    expansion.channels[3].low = -0.0;
    const auto& [m, s, h, l, r, expected] = GENERATE_COPY(values<Case>({
        {"0:1:0.5:0.5", "0:0:0:0", "1:1:1:1", "0:0:0:0", "1:1:1:1", midtones},
        {"0.5:0.5:0.5:0", "0.3:0:1:1", "0.3:0:1:1", "0:0:0:0", "1:1:1:1", equal},
        {"0.5:0.5:0.5:0.5", "0:0:0:0", "1:1:1:1", "-1E300:-1:0:-0", "1e300:1:2:1", expansion},
    }));
    CAPTURE(m, s, h, l, r);
    const auto path = directory / "image.xisf";
    starbench::test::write_file(
        path,
        hand_built_with(3, "<DisplayFunction" + display_function_attributes(m, s, h, l, r) + "/>"));
    const DisplayFunction read = loaded_display_function(path);
    CHECK(read == expected);
    CHECK(read.valid());
    Image image = test_image(4, 3, 3);
    image.metadata().display_function = read;
    starbench::save_image(image, directory / "again.xisf");
    CHECK(starbench::load_image(directory / "again.xisf").metadata().display_function == read);
}

TEST_CASE("XISF compression preserves the stored samples and metadata", "[xisf]") {
    const auto format = GENERATE(SampleFormat::float32, SampleFormat::uint16);
    const auto directory = starbench::test::fresh_directory("xisf_compressed_save");
    const auto path = directory / "compressed.xisf";
    const auto plain = directory / "plain.xisf";
    Image image(128, 128, 3);
    std::ranges::fill(image.samples(), 0.25F);
    image.samples()[0] = -0.0F;
    image.samples()[1] = -0.125F;
    image.samples()[2] = 1.5F;
    image.samples()[3] = std::bit_cast<float>(std::uint32_t{0x7FC01234U});
    image.metadata().display_function = awkward_display_function();
    image.metadata().keywords = {{"OBJECT", std::string("Test"), "target"}};
    image.metadata().icc_profile.assign(200, std::byte{7});
    SaveOptions options;
    options.sample_format = format;
    starbench::save_image(image, plain, options);
    options.compress_xisf = true;
    starbench::save_image(image, path, options);
    CHECK_FALSE(starbench::inspect_image_header(plain).xisf_compressed);
    CHECK(starbench::inspect_image_header(path).xisf_compressed);
    CHECK(std::filesystem::file_size(path) < std::filesystem::file_size(plain));
    const auto loaded = starbench::load_image(path);
    const auto reference = starbench::load_image(plain);
    CHECK(loaded.metadata() == image.metadata());
    REQUIRE(loaded.sample_count() == reference.sample_count());
    CHECK(std::memcmp(loaded.samples().data(), reference.samples().data(),
                      reference.samples().size_bytes()) == 0);
    using Block = LibXISF::DataBlock;
    LibXISF::XISFReader reader;
    reader.open(new std::ifstream(path, std::ios::binary));
    const auto& stored = reader.getImage(0, true);
    CHECK(stored.byteShuffling());
    CHECK(stored.compression() ==
          (Block::CompressionCodecSupported(Block::ZSTD) ? Block::ZSTD : Block::Zlib));
}

TEST_CASE("XISF writes the display function and reads it back exactly",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_write");
    const auto path = directory / "image.xisf";
    const auto format = GENERATE(SampleFormat::uint8, SampleFormat::uint16, SampleFormat::uint32,
                                 SampleFormat::float32);
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    const bool keywords = GENERATE(false, true);
    CAPTURE(static_cast<int>(format), channels, keywords);

    Image image = test_image(9, 7, channels);
    if (keywords) {
        image.metadata().keywords = {{"OBJECT", std::string("M 31"), "target"}};
        image.metadata().icc_profile.assign(40, std::byte{7});
    }
    Image without = image;
    image.metadata().display_function = awkward_display_function();
    SaveOptions options;
    options.sample_format = format;
    starbench::save_image(image, path, options);
    starbench::save_image(without, directory / "without.xisf", options);

    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.metadata().display_function.has_value());
    const DisplayFunction& read = *loaded.metadata().display_function;
    const DisplayFunction& written = *image.metadata().display_function;
    for (std::size_t c = 0; c < 4; ++c) {
        for (const auto member :
             {&DisplayFunctionChannel::midtones, &DisplayFunctionChannel::shadows,
              &DisplayFunctionChannel::highlights, &DisplayFunctionChannel::low,
              &DisplayFunctionChannel::high}) {
            CHECK(std::bit_cast<std::uint64_t>(read.channels[c].*member) ==
                  std::bit_cast<std::uint64_t>(written.channels[c].*member));
        }
    }
    CHECK(read.name == written.name);
    CHECK(loaded.metadata() == image.metadata());
    CHECK(starbench::inspect_image(path).metadata == loaded.metadata());
    // The samples are those of the same image written without a display function.
    Image plain = starbench::load_image(directory / "without.xisf");
    plain.metadata() = loaded.metadata();
    CHECK(starbench::test::identical(loaded, plain));
    // The data block moved behind the longer header and is still read where it lies.
    check_row_reads(path, true);
}

TEST_CASE("XISF writes the identity display function when it is given",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_identity");
    const auto path = directory / "image.xisf";
    Image image = test_image(4, 3, 1);
    image.metadata().display_function = DisplayFunction{};
    starbench::save_image(image, path);
    const auto read = starbench::load_image(path).metadata().display_function;
    REQUIRE(read.has_value());
    CHECK(read->identity());
    CHECK_THAT(starbench::test::read_file(path),
               ContainsSubstring(R"(<DisplayFunction m="0.5:0.5:0.5:0.5" s="0:0:0:0" )"
                                 R"(h="1:1:1:1" l="0:0:0:0" r="1:1:1:1"/>)"));
}

TEST_CASE("XISF refuses to write a display function outside the ranges",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_refused");
    const auto path = directory / "image.xisf";
    starbench::save_image(test_image(4, 3, 1), path);
    const std::string before = starbench::test::read_file(path);
    Image image = test_image(4, 3, 1);
    DisplayFunction function;
    function.channels[1].shadows = 0.8;
    function.channels[1].highlights = 0.2;
    image.metadata().display_function = function;
    CHECK_THROWS_WITH(starbench::save_image(image, path),
                      ContainsSubstring("display function cannot be written"));
    CHECK(starbench::test::read_file(path) == before);
    image.metadata().display_function->channels[1] = {};
    image.metadata().display_function->channels[3].midtones = std::nan("");
    CHECK_THROWS_AS(starbench::save_image(image, path), ImageIoError);
}

TEST_CASE("XISF files without a display function are what libXISF writes",
          "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_unchanged");
    const std::size_t channels = GENERATE(std::size_t{1}, std::size_t{3});
    CAPTURE(channels);
    Image image = test_image(6, 5, channels);
    image.metadata().keywords = {{"OBJECT", std::string("M 31"), "target"},
                                 {"GAIN", std::int64_t{100}, ""}};
    image.metadata().icc_profile.assign(24, std::byte{3});
    starbench::save_image(image, directory / "engine.xisf");

    // The writer's calls of libXISF for this image, as they were before display functions.
    const auto colour_space = channels >= 3 ? LibXISF::Image::RGB : LibXISF::Image::Gray;
    LibXISF::Image out(6, 5, channels, LibXISF::Image::Float32, colour_space,
                       LibXISF::Image::Planar);
    std::memcpy(out.imageData(), image.samples().data(), image.samples().size_bytes());
    out.addFITSKeyword({"OBJECT", "'M 31'", "target"});
    out.addFITSKeyword({"GAIN", "100", ""});
    const std::string icc(24, '\x03');
    out.setIccProfile(LibXISF::ByteArray(icc.data(), icc.size()));
    save_with_libxisf(out, directory / "libxisf.xisf");

    CHECK(without_creation_time(starbench::test::read_file(directory / "engine.xisf")) ==
          without_creation_time(starbench::test::read_file(directory / "libxisf.xisf")));
}

TEST_CASE("FITS and TIFF have no place for a display function", "[xisf][display_function]") {
    const auto directory = starbench::test::fresh_directory("xisf_display_function_others");
    const auto extension = GENERATE(std::string(".fits"), std::string(".tif"));
    CAPTURE(extension);
    const auto path = directory / ("image" + extension);
    if (!starbench::format_available(*starbench::format_from_extension(path))) {
        SKIP("format not built in");
    }
    Image image = test_image(6, 5, 3);
    image.metadata().keywords = {{"OBJECT", std::string("M 31"), "target"}};
    Image with_function = image;
    with_function.metadata().display_function = awkward_display_function();
    starbench::save_image(with_function, path);
    CHECK_FALSE(starbench::load_image(path).metadata().display_function.has_value());
    CHECK_FALSE(starbench::inspect_image(path).metadata.display_function.has_value());
    // The file is the one written for the image without it.
    const auto plain = directory / ("plain" + extension);
    starbench::save_image(image, plain);
    CHECK(starbench::test::read_file(path) == starbench::test::read_file(plain));
}

TEST_CASE("XISF keeps the header as Image Header edits it", "[xisf][image_header]") {
    const auto directory = starbench::test::fresh_directory("xisf_image_header");
    const auto path = directory / "header.xisf";
    Image image = test_image(6, 4, 1);
    image.metadata().keywords = {{"EXPTIME", 60.0, "seconds"},
                                 {"HISTORY", std::monostate{}, "first"}};
    const starbench::Process* process = starbench::find_process("image_header");
    REQUIRE(process != nullptr);
    starbench::ParameterSet parameters = process->default_parameters();
    parameters.set("edits",
                   std::string("set NOTE = '" + std::string(150, 'n') + "' / long string\n" +
                               "set QUOTE = 'it''s' / with a quote\n"
                               "set EMPTY = ''\n"
                               "set NONE = / undefined\n"
                               "set REAL = 0.1\n"
                               "set ODD = -3.0000000000000004\n"
                               "set BIG = 9223372036854775807\n"
                               "add HISTORY at start '  indented'\n"
                               "add '' after EXPTIME 'blank name'\n"
                               "rename EXPTIME to EXPOSURE\n"
                               "move NOTE at start"));
    process->apply(image, parameters);
    starbench::save_image(image, path);
    CHECK(starbench::load_image(path).metadata().keywords == image.metadata().keywords);
}

// --- The header alone -------------------------------------------------------------------------

namespace {

// What inspect_image_header must give: what inspect_image gives, without the ICC profile.
void check_header_read(const std::filesystem::path& path) {
    starbench::ImageFileInfo expected = starbench::inspect_image(path);
    expected.metadata.icc_profile.clear();
    const starbench::ImageFileInfo header = starbench::inspect_image_header(path);
    CHECK(header.format == expected.format);
    CHECK(header.width == expected.width);
    CHECK(header.height == expected.height);
    CHECK(header.channels == expected.channels);
    CHECK(header.sample_format == expected.sample_format);
    CHECK(header.row_order == expected.row_order);
    CHECK(header.cfa_pattern == expected.cfa_pattern);
    CHECK(header.metadata == expected.metadata);
}

} // namespace

TEST_CASE("XISF header reads give what libXISF reads, without the ICC profile", "[xisf][header]") {
    const auto directory = starbench::test::fresh_directory("xisf_header_reads");

    SECTION("keywords as other writers store them, a CFA, properties and an ICC profile") {
        const auto path = directory / "foreign.xisf";
        LibXISF::Image image =
            libxisf_image<std::uint16_t>(2, 1, 1, LibXISF::Image::UInt16, {0, 65535});
        image.addFITSKeyword({"SIMPLE", "T", "describes FITS storage"});
        image.addFITSKeyword({"BITPIX", "16", ""});
        image.addFITSKeyword({" IMAGETYP ", "'Light Frame'", "Type of image"});
        image.addFITSKeyword({"OBJECT", "'A & B <c> \xE2\x98\xBA'", "quoted \"text\""});
        image.addFITSKeyword({"QUOTE", "'it''s'", ""});
        image.addFITSKeyword({"EXPTIME", "300.", "[s]"});
        image.addFITSKeyword({"EXP", "1.5D2", ""});
        image.addFITSKeyword({"COUNT", "+42", ""});
        image.addFITSKeyword({"FLAG", "F", ""});
        image.addFITSKeyword({"UNDEF", "", "nothing"});
        image.addFITSKeyword({"RAW", "2026/12/03", "not a FITS value"});
        image.addFITSKeyword({"COMMENT", "", "commentary\ttext"});
        image.addFITSKeyword({"HISTORY", "text in value", ""});
        image.setColorFilterArray({2, 2, "RGGB"});
        image.addProperty(LibXISF::Property("Test:Text", "a property"));
        image.addProperty(LibXISF::Property("Test:Number", 1.5));
        LibXISF::ByteArray icc(64);
        for (int i = 0; i < 64; ++i) {
            icc.data()[i] = static_cast<char>(i);
        }
        image.setIccProfile(icc);
        save_with_libxisf(image, path);
        check_header_read(path);
        CHECK(starbench::inspect_image(path).metadata.icc_profile.size() == 64);
        CHECK(starbench::inspect_image_header(path).cfa_pattern == "RGGB");
    }

    SECTION("a file the engine wrote, with a display function") {
        const auto path = directory / "engine.xisf";
        Image image = test_image(4, 3, 3);
        image.metadata().keywords = {{"FILTER", std::string("Ha"), ""},
                                     {"CCD-TEMP", -10.0, "sensor"},
                                     {"HISTORY", std::monostate{}, "made by a test"}};
        image.metadata().display_function = awkward_display_function();
        starbench::save_image(image, path);
        check_header_read(path);
        CHECK(starbench::inspect_image_header(path).metadata.display_function.has_value());
    }

    SECTION("embedded image data, entities and an inline ICC profile") {
        const auto path = directory / "embedded.xisf";
        starbench::test::write_file(
            path, hand_built_xisf(xisf_header(
                      R"(<Image geometry="2:1:1" sampleFormat="UInt8" location="embedded">)"
                      R"(<Data encoding="base64">AP8=</Data>)"
                      R"(<FITSKeyword name="OBJECT" value="'A &amp; B &#x263A;'" comment=""/>)"
                      R"(<ICCProfile location="inline:base64">aWNj</ICCProfile></Image>)")));
        check_header_read(path);
    }

    SECTION("FITS and TIFF read as inspect_image reads them") {
        Image image = test_image(4, 3, 1);
        image.metadata().keywords = {{"FILTER", std::string("OIII"), ""}};
        for (const char* name : {"image.fits", "image.tif"}) {
            const auto path = directory / name;
            starbench::save_image(image, path);
            check_header_read(path);
        }
    }
}

TEST_CASE("XISF reads leave the properties of a file undecoded", "[xisf][header]") {
    const auto directory = starbench::test::fresh_directory("xisf_header_properties");
    const auto path = directory / "image.xisf";
    // A property whose attached data are no zlib stream: libXISF decodes it when it opens the
    // file and fails, while the reader never touches it.
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(R"(<Image geometry="2:2:1" sampleFormat="UInt16" )"
                                          R"(colorSpace="Gray" location="attachment:4096:8">)"
                                          R"(<FITSKeyword name="FILTER" value="'Ha'" comment=""/>)"
                                          R"(<Property id="Test:Blob" type="ByteArray" )"
                                          R"(compression="zlib:64" location="attachment:4104:16"/>)"
                                          R"(</Image>)"),
                              u16_little_endian({0, 65535, 32768, 1}) + std::string(16, 'Z')));
    CHECK(starbench::load_image(path).at(1, 0) == 1.0F);
    const starbench::ImageFileInfo header = starbench::inspect_image_header(path);
    CHECK(header.width == 2);
    REQUIRE(header.metadata.keywords.size() == 1);
    CHECK(header.metadata.keywords[0].value == HeaderValue{std::string("Ha")});
    const starbench::ImageFileInfo info = starbench::inspect_image(path);
    REQUIRE(info.properties.size() == 1);
    CHECK(info.properties[0] == starbench::FileProperty{"Test:Blob", "ByteArray", "", ""});
}

TEST_CASE("XISF: the exposure time of a property is read as EXPTIME", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_exposure_property");
    const auto path = directory / "image.xisf";
    // The exposure as the engine looks it up (detail::numeric_keyword, as acquisition_settings
    // and the recognition of Preprocessing read it).
    const auto keyword = [](const starbench::ImageMetadata& metadata) {
        const std::optional<double> value = starbench::detail::numeric_keyword(metadata, "EXPTIME");
        if (!starbench::detail::numeric_keyword(metadata, "TEXPTIME")) {
            CHECK(starbench::detail::acquisition_settings(metadata).exposure ==
                  (value ? value : starbench::detail::numeric_keyword(metadata, "EXPOSURE")));
        }
        return value;
    };
    const auto exposure = [&](const std::string& content) {
        starbench::test::write_file(path, valid_hand_built_image(content));
        const auto loaded = keyword(starbench::load_image(path).metadata());
        CHECK(loaded == keyword(starbench::inspect_image(path).metadata));
        CHECK(loaded == keyword(starbench::inspect_image_header(path).metadata));
        return loaded;
    };

    CHECK(exposure(R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          180.0);
    // A keyword of the exposure wins, whichever of the two names it has.
    CHECK(exposure(R"(<FITSKeyword name="EXPTIME" value="60." comment=""/>)"
                   R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          60.0);
    CHECK_FALSE(exposure(R"(<FITSKeyword name="EXPOSURE" value="60." comment=""/>)"
                         R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)")
                    .has_value());
    // A keyword without a number does not hide the property, nor does a keyword that is no finite
    // number.
    CHECK(exposure(R"(<FITSKeyword name="EXPTIME" value="" comment=""/>)"
                   R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          180.0);
    CHECK(exposure(R"(<FITSKeyword name="EXPTIME" value="'n/a'" comment=""/>)"
                   R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          180.0);
    CHECK(exposure(R"(<FITSKeyword name="EXPOSURE" value="" comment=""/>)"
                   R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          180.0);
    // Nor one that hides a usable keyword of the file.
    CHECK(exposure(R"(<FITSKeyword name="EXPTIME" value="" comment=""/>)"
                   R"(<FITSKeyword name="EXPTIME" value="60." comment=""/>)"
                   R"(<Property id="Instrument:ExposureTime" type="Float32" value="180"/>)") ==
          60.0);
    // No number, a negative one, another property: no keyword.
    CHECK_FALSE(exposure(R"(<Property id="Instrument:ExposureTime" type="Float32" value="x"/>)")
                    .has_value());
    CHECK_FALSE(exposure(R"(<Property id="Instrument:ExposureTime" type="Float32" value="-1"/>)")
                    .has_value());
    CHECK_FALSE(exposure(R"(<Property id="Instrument:Sensor:Gain" type="Float32" value="2"/>)")
                    .has_value());
}

TEST_CASE("XISF: the exposure of one frame from Instrument:FrameExposureTime, a master's total "
          "from Instrument:ExposureTime",
          "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_frame_exposure_property");
    const auto path = directory / "image.xisf";
    // The keyword the reader made of a property: its name, value and comment.
    struct Made {
        std::string name;
        double value = 0.0;
        std::string comment;
        bool operator==(const Made&) const = default;
    };
    const auto made = [&](const std::string& attributes, const std::string& content) {
        starbench::test::write_file(
            path, hand_built_xisf(xisf_header(R"(<Image geometry="2:2:1" sampleFormat="UInt16" )"
                                              R"(colorSpace="Gray" location="attachment:4096:8")" +
                                              attributes + ">" + content + "</Image>"),
                                  u16_little_endian({0, 65535, 32768, 1})));
        std::vector<Made> found;
        const auto collect = [&](const starbench::ImageMetadata& metadata) {
            std::vector<Made> keywords;
            for (const auto& keyword : metadata.keywords) {
                if (!keyword.comment.starts_with("from the property ")) {
                    continue;
                }
                double value = std::numeric_limits<double>::quiet_NaN();
                if (const auto* real = std::get_if<double>(&keyword.value)) {
                    value = *real;
                } else if (const auto* integer = std::get_if<std::int64_t>(&keyword.value)) {
                    value = static_cast<double>(*integer);
                }
                keywords.push_back({keyword.name, value, keyword.comment});
            }
            return keywords;
        };
        found = collect(starbench::load_image(path).metadata());
        CHECK(found == collect(starbench::inspect_image(path).metadata));
        CHECK(found == collect(starbench::inspect_image_header(path).metadata));
        return found;
    };
    const std::string frame =
        R"(<Property id="Instrument:FrameExposureTime" type="Float64" value="180"/>)";
    const std::string total =
        R"(<Property id="Instrument:ExposureTime" type="Float32" value="3600"/>)";
    const Made frame_exposure{"EXPTIME", 180.0, "from the property Instrument:FrameExposureTime"};
    const Made single_exposure{"EXPTIME", 3600.0, "from the property Instrument:ExposureTime"};
    const Made master_total{"TEXPTIME", 3600.0, "from the property Instrument:ExposureTime"};

    // A master that gives the exposure of its frames as Instrument:FrameExposureTime only, as
    // other programs write masters.
    CHECK(made(R"( imageType="MasterDark")", frame) == std::vector{frame_exposure});
    // The same property of a single frame, and with the total besides: the frame's exposure.
    CHECK(made("", frame) == std::vector{frame_exposure});
    CHECK(made(R"( imageType="MasterDark")", frame + total) == std::vector{frame_exposure});
    CHECK(made("", total + frame) == std::vector{frame_exposure});
    // Instrument:ExposureTime alone: the exposure of a single frame, the total of a master.
    CHECK(made(R"( imageType="Dark")", total) == std::vector{single_exposure});
    CHECK(made(R"( imageType="MasterDark")", total) == std::vector{master_total});
    CHECK(made("", R"(<FITSKeyword name="NCOMBINE" value="'20'"/>)" + total) ==
          std::vector{master_total});
    CHECK(made("", R"(<Property id="Instrument:ExposureTime" type="String">3600</Property>)") ==
          std::vector{single_exposure});
    CHECK(made("", R"(<FITSKeyword name="TEXPTIME" value="6000"/>)"
                   R"(<Property id="Instrument:FrameExposureTime" type="String">300</Property>)") ==
          std::vector{Made{"DIT", 300.0, "from the property Instrument:FrameExposureTime"}});
    CHECK(starbench::dark_scaling_time(starbench::load_image(path).metadata()) == 300.0);

    // NCOMBINE decides where the header gives it: an integration of one frame is that frame.
    CHECK(made("", R"(<FITSKeyword name="NCOMBINE" value="20" comment=""/>)" + total) ==
          std::vector{master_total});
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="NCOMBINE" value="1" comment=""/>)" + total) ==
          std::vector{single_exposure});
    // A total the header gives already stays alone.
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="TEXPTIME" value="7200." comment=""/>)" + total)
              .empty());
    // A keyword of the exposure wins over both properties.
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="EXPTIME" value="60." comment=""/>)" + frame + total)
              .empty());
    // Beside a TEXPTIME of the file (a total, beside which an EXPTIME is the total too), the
    // exposure of one frame is DIT, so that it is not taken for the total; a DIT of the file
    // stays alone.
    const Made frame_dit{"DIT", 180.0, "from the property Instrument:FrameExposureTime"};
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="TEXPTIME" value="7200." comment=""/>)" + frame + total) ==
          std::vector{frame_dit});
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="EXPTIME" value="7200." comment=""/>)"
               R"(<FITSKeyword name="TEXPTIME" value="7200." comment=""/>)" +
                   frame) == std::vector{frame_dit});
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="DIT" value="300." comment=""/>)"
               R"(<FITSKeyword name="TEXPTIME" value="7200." comment=""/>)" +
                   frame)
              .empty());
    // A keyword without a number hides neither property.
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="EXPTIME" value="" comment=""/>)" + frame) ==
          std::vector{frame_exposure});
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="TEXPTIME" value="" comment=""/>)" + total) ==
          std::vector{master_total});
    CHECK(made(R"( imageType="MasterDark")",
               R"(<FITSKeyword name="DIT" value="" comment=""/>)"
               R"(<FITSKeyword name="TEXPTIME" value="7200." comment=""/>)" +
                   frame) == std::vector{frame_dit});
    // Neither property, or no number above or at 0.
    CHECK(made(R"( imageType="MasterDark")", "").empty());
    CHECK(made("", R"(<Property id="Instrument:FrameExposureTime" type="Float64" value="-1"/>)")
              .empty());
    // A frame exposure of 0, as masters of bias frames carry it.
    CHECK(made(R"( imageType="MasterBias")",
               R"(<Property id="Instrument:FrameExposureTime" type="Float64" value="0"/>)") ==
          std::vector{Made{"EXPTIME", 0.0, "from the property Instrument:FrameExposureTime"}});
}

TEST_CASE("XISF: the image type follows IMAGETYP", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_image_type");
    const auto path = directory / "image.xisf";
    const auto type_of = [&](const char* image_type) {
        Image image = test_image(4, 3, 1);
        if (image_type != nullptr) {
            image.metadata().keywords = {{"IMAGETYP", std::string(image_type), ""}};
        }
        starbench::save_image(image, path);
        LibXISF::XISFReader reader;
        reader.open(path.string());
        return reader.getImage(0, false).imageType();
    };
    CHECK(type_of(nullptr) == LibXISF::Image::Light);
    CHECK(type_of("Light Frame") == LibXISF::Image::Light);
    CHECK(type_of("Bias") == LibXISF::Image::Bias);
    CHECK(type_of("Master Bias") == LibXISF::Image::MasterBias);
    CHECK(type_of("dark") == LibXISF::Image::Dark);
    CHECK(type_of("MasterDark") == LibXISF::Image::MasterDark);
    CHECK(type_of("Flat Field") == LibXISF::Image::Flat);
    CHECK(type_of("Master Flat") == LibXISF::Image::MasterFlat);
    CHECK(type_of("Dark Flat") == LibXISF::Image::Dark);
    CHECK(type_of("Defect map") == LibXISF::Image::DefectMap);
    // A light that names what was done to it is a light.
    CHECK(type_of("Dark-subtracted Light") == LibXISF::Image::Light);
    CHECK(type_of("Flat-corrected light frame") == LibXISF::Image::Light);
}

// --- Compressed blocks of several subblocks ---------------------------------------------------

namespace {

// Byte shuffling (XISF 1.0, 10.6.3) as the specification describes it: the first byte of every
// item, then the second byte of every item, and so on; the bytes after the last whole item stay.
std::string shuffled(const std::string& data, std::size_t item_size) {
    const std::size_t items = data.size() / item_size;
    std::string out = data;
    for (std::size_t byte = 0; byte < item_size; ++byte) {
        for (std::size_t item = 0; item < items; ++item) {
            out[byte * items + item] = data[item * item_size + byte];
        }
    }
    return out;
}

// One subblock: its bytes as stored and its size before compression.
struct Subblock {
    std::string bytes;
    std::size_t size = 0;
};

// data compressed in subblocks of at most part bytes, each by libXISF's encoder of the codec, as
// a writer that splits a block does; the subblocks listed in raw are stored uncompressed
// (10.6.1).
std::vector<Subblock> compressed_subblocks(const std::string& data,
                                           LibXISF::DataBlock::CompressionCodec codec,
                                           std::size_t part,
                                           std::initializer_list<std::size_t> raw = {}) {
    std::vector<Subblock> subblocks;
    for (std::size_t start = 0; start < data.size(); start += part) {
        const std::string piece = data.substr(start, part);
        if (std::find(raw.begin(), raw.end(), subblocks.size()) != raw.end()) {
            subblocks.push_back({piece, piece.size()});
            continue;
        }
        LibXISF::DataBlock block;
        block.codec = codec;
        block.data = LibXISF::ByteArray(piece.data(), piece.size());
        block.compress(1);
        REQUIRE(block.subblocks.size() <= 1);
        subblocks.push_back({std::string(block.data.constData(), block.data.size()), piece.size()});
    }
    return subblocks;
}

std::string subblocks_attribute(const std::vector<Subblock>& subblocks) {
    std::string text;
    for (const Subblock& subblock : subblocks) {
        text += (text.empty() ? "" : ":") + std::to_string(subblock.bytes.size()) + "," +
                std::to_string(subblock.size);
    }
    return text;
}

std::string joined(const std::vector<Subblock>& subblocks) {
    std::string bytes;
    for (const Subblock& subblock : subblocks) {
        bytes += subblock.bytes;
    }
    return bytes;
}

std::string float_bytes(const std::vector<float>& values) {
    std::string bytes(values.size() * sizeof(float), '\0');
    std::memcpy(bytes.data(), values.data(), bytes.size());
    return bytes;
}

} // namespace

TEST_CASE("XISF reads compressed blocks of several subblocks for every codec", "[xisf]") {
    const auto [codec, name] = GENERATE(table<LibXISF::DataBlock::CompressionCodec, std::string>({
        {LibXISF::DataBlock::Zlib, "zlib"},
        {LibXISF::DataBlock::LZ4, "lz4"},
        {LibXISF::DataBlock::LZ4HC, "lz4hc"},
        {LibXISF::DataBlock::ZSTD, "zstd"},
    }));
    const bool shuffle = GENERATE(false, true);
    CAPTURE(name, shuffle);
    if (!LibXISF::DataBlock::CompressionCodecSupported(codec)) {
        SKIP("libXISF was built without " << name << ", so no test data can be made");
    }
    const auto directory =
        starbench::test::fresh_directory("xisf_subblocks_" + name + (shuffle ? "_sh" : ""));
    const auto path = directory / "image.xisf";

    // Noise of 12 bits compresses to somewhat more than half, so that a subblock's compressed
    // size lies below its own size but above the rest of the compressed data: the sizes at which
    // a reader that counts the remaining input by uncompressed sizes fails.
    std::vector<float> values(40 * 30 * 3);
    std::uint32_t state = 12345;
    for (float& value : values) {
        state = state * 1664525U + 1013904223U;
        value = static_cast<float>(state >> 20U) / 4096.0F;
    }
    values[7] = std::numeric_limits<float>::quiet_NaN();
    values[8] = 3.5F;
    values[9] = -0.25F;
    const std::string raw = float_bytes(values);
    const std::string stored = shuffle ? shuffled(raw, 4) : raw;
    // Three subblocks of 4800 bytes; the second stored as it is.
    const auto subblocks = compressed_subblocks(stored, codec, 4800, {1});
    REQUIRE(subblocks.size() == 3);
    CHECK(subblocks[0].bytes.size() < subblocks[0].size);
    CHECK(subblocks[2].bytes.size() < subblocks[2].size);
    const std::string compressed = joined(subblocks);
    const std::string compression =
        name + (shuffle ? "+sh:" : ":") + std::to_string(raw.size()) + (shuffle ? ":4" : "");
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(R"(<Image geometry="40:30:3" sampleFormat="Float32" )"
                                          R"(colorSpace="RGB" compression=")" +
                                          compression + R"(" subblocks=")" +
                                          subblocks_attribute(subblocks) +
                                          R"(" location="attachment:4096:)" +
                                          std::to_string(compressed.size()) + R"("/>)"),
                              compressed));

    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.sample_count() == values.size());
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (std::bit_cast<std::uint32_t>(loaded.samples()[i]) !=
            std::bit_cast<std::uint32_t>(values[i])) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);
    // Rows of a compressed block are decoded whole, and equal the image's.
    check_row_reads(path, false);

    // A subblock whose data do not decode to its size is refused, naming the subblock.
    std::string damaged = compressed;
    std::fill(damaged.begin() + static_cast<std::ptrdiff_t>(subblocks[0].bytes.size() +
                                                            subblocks[1].bytes.size()),
              damaged.end(), '\xFF');
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(R"(<Image geometry="40:30:3" sampleFormat="Float32" )"
                                          R"(colorSpace="RGB" compression=")" +
                                          compression + R"(" subblocks=")" +
                                          subblocks_attribute(subblocks) +
                                          R"(" location="attachment:4096:)" +
                                          std::to_string(compressed.size()) + R"("/>)"),
                              damaged));
    // The header is sound: only reading the pixels finds it.
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("subblock 3 of 3"));
    CHECK(starbench::inspect_image(path).width == 40);
}

TEST_CASE("XISF reads compressed ICC profiles and inline data of several subblocks", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_subblocks_other");
    const auto path = directory / "image.xisf";
    std::string profile;
    for (int i = 0; i < 3000; ++i) {
        profile.push_back(static_cast<char>((i * 7) % 251));
    }
    const auto icc = compressed_subblocks(profile, LibXISF::DataBlock::Zlib, 1024);
    const std::string icc_bytes = joined(icc);
    // The pixels inline in the header, zlib-compressed in two subblocks.
    const std::string pixels = u16_little_endian({1, 2, 3, 4, 5, 6, 7, 65535});
    const auto parts = compressed_subblocks(pixels, LibXISF::DataBlock::Zlib, 8);
    LibXISF::ByteArray text(joined(parts).data(), joined(parts).size());
    text.encodeBase64();
    starbench::test::write_file(
        path,
        hand_built_xisf(xisf_header(R"(<Image geometry="4:2:1" sampleFormat="UInt16" )"
                                    R"(compression="zlib:16" subblocks=")" +
                                    subblocks_attribute(parts) + R"(" location="inline:base64">)" +
                                    std::string(text.constData(), text.size()) +
                                    R"(<ICCProfile compression="zlib:3000" subblocks=")" +
                                    subblocks_attribute(icc) + R"(" location="attachment:4096:)" +
                                    std::to_string(icc_bytes.size()) + R"("/></Image>)"),
                        icc_bytes));
    const Image loaded = starbench::load_image(path);
    CHECK(loaded.at(3, 1) == 1.0F);
    CHECK(loaded.at(1, 0) == static_cast<float>(2.0 / 65535.0));
    const auto& read = loaded.metadata().icc_profile;
    REQUIRE(read.size() == profile.size());
    CHECK(std::memcmp(read.data(), profile.data(), profile.size()) == 0);
}

// --- Unsupported data blocks ------------------------------------------------------------------

TEST_CASE("XISF: an unsupported data block makes only its own element unavailable", "[xisf]") {
    const auto directory = starbench::test::fresh_directory("xisf_unsupported_block");
    const auto path = directory / "image.xisf";
    const std::string image_start =
        R"(<Image geometry="2:2:1" sampleFormat="UInt16" location="attachment:4096:8">)";
    const auto [content, unavailable] = GENERATE_COPY(table<std::string, std::string>({
        // An element of another namespace with a block in another file, as a project could
        // name a linked image.
        {image_start + R"(</Image><sb:Linked xmlns:sb="urn:x-test" )"
                       R"x(location="path(@header_dir/linked.xisb):0"/>)x",
         ""},
        {image_start + R"x(</Image><Property id="Test:Far" type="ByteArray" length="4" )x"
                       R"x(location="url(https://example.org/far.xisb)"/>)x",
         ""},
        {image_start + R"x(<Property id="Test:Far" type="UI8Vector" length="4" )x"
                       R"x(location="path(/elsewhere.xisb)"/></Image>)x",
         "Test:Far"},
        {image_start + R"x(<Property id="Test:Hex" type="ByteArray" length="2" )x"
                       R"x(location="inline:hex">00ff</Property></Image>)x",
         "Test:Hex"},
        {image_start + R"x(<Property id="Test:Codec" type="ByteArray" length="2" )x"
                       R"x(compression="lzma:2" location="attachment:4096:2"/></Image>)x",
         "Test:Codec"},
        {image_start + R"x(<ICCProfile location="path(profile.icc)"/></Image>)x", ""},
        {image_start + R"x(<Thumbnail geometry="1:1:1" sampleFormat="UInt8" )x"
                       R"x(location="path(thumb.xisb)"/></Image>)x",
         ""},
    }));
    CAPTURE(content);
    starbench::test::write_file(
        path, hand_built_xisf(xisf_header(content), u16_little_endian({0, 65535, 32768, 1})));
    const Image loaded = starbench::load_image(path);
    CHECK(loaded.at(1, 0) == 1.0F);
    CHECK(loaded.metadata().icc_profile.empty());
    const starbench::ImageFileInfo info = starbench::inspect_image(path);
    CHECK(info.width == 2);
    if (!unavailable.empty()) {
        // The property is named, without its value.
        REQUIRE(info.properties.size() == 1);
        CHECK(info.properties[0].id == unavailable);
        CHECK(info.properties[0].value.empty());
    }
    CHECK(starbench::list_images(path).size() == 1);
    CHECK(starbench::list_images(path)[0].problem.empty());
}

// --- Units of several images ------------------------------------------------------------------

namespace {

// A unit of four images built by hand: a 3x2 UInt16 grey image with keywords, a property and an
// ICC profile; a 2x2 RGB Float32 image compressed with zstd and byte shuffling, with a display
// function; a Complex32 image, which cannot be read; and a 1x1 UInt8 image without an id.
std::string four_image_unit() {
    const std::string first = u16_little_endian({0, 65535, 13107, 1, 2, 3});
    std::vector<float> rgb(12);
    for (std::size_t i = 0; i < rgb.size(); ++i) {
        rgb[i] = static_cast<float>(i) / 8.0F;
    }
    const auto second =
        compressed_subblocks(shuffled(float_bytes(rgb), 4), LibXISF::DataBlock::ZSTD, 24);
    const std::string second_bytes = joined(second);
    const std::string profile = "an ICC profile";
    const std::string complex(8, 'c');
    std::string attachment;
    const auto place = [&](const std::string& bytes) {
        const std::string location =
            "attachment:" + std::to_string(hand_built_attachment + attachment.size()) + ":" +
            std::to_string(bytes.size());
        attachment += bytes;
        return location;
    };
    const std::string first_location = place(first);
    const std::string profile_location = place(profile);
    const std::string second_location = place(second_bytes);
    const std::string complex_location = place(complex);
    const std::string last_location = place(std::string(1, '\x80'));
    return hand_built_xisf(
        xisf_header(
            R"(<Image id="luminance" geometry="3:2:1" sampleFormat="UInt16" location=")" +
            first_location +
            R"(">)"
            R"(<FITSKeyword name="FILTER" value="'L'" comment="filter"/>)"
            R"(<Property id="Observation:Object:Name" type="String">M 42)"
            R"(</Property>)"
            R"(<Property id="Instrument:Sensor:Temperature" type="Float32" )"
            R"(value="-10" comment="sensor"/>)"
            R"(<ICCProfile location=")" +
            profile_location +
            R"("/></Image>)"
            R"(<Image id="colour" geometry="2:2:3" sampleFormat="Float32" colorSpace="RGB" )"
            R"(compression="zstd+sh:48:4" subblocks=")" +
            subblocks_attribute(second) + R"(" location=")" + second_location +
            R"(">)"
            R"(<FITSKeyword name="FILTER" value="'RGB'" comment=""/>)"
            R"(<DisplayFunction m="0.25:0.25:0.25:0.5" s="0:0:0:0" h="1:1:1:1" )"
            R"(l="0:0:0:0" r="1:1:1:1"/></Image>)"
            R"(<Image id="spectrum" geometry="1:1:1" sampleFormat="Complex32" location=")" +
            complex_location +
            R"("/>)"
            R"(<Image geometry="1:1:1" sampleFormat="UInt8" location=")" +
            last_location + R"("/>)"),
        attachment);
}

} // namespace

TEST_CASE("XISF units of several images: each is listed and read with its own metadata",
          "[xisf][images]") {
    const auto directory = starbench::test::fresh_directory("xisf_several_images");
    const auto path = directory / "unit.xisf";
    starbench::test::write_file(path, four_image_unit());

    const auto images = starbench::list_images(path);
    REQUIRE(images.size() == 4);
    CHECK(images[0].id == "luminance");
    CHECK(images[0].width == 3);
    CHECK(images[0].sample_format == SampleFormat::uint16);
    CHECK(images[0].problem.empty());
    CHECK(images[1].id == "colour");
    CHECK(images[1].channels == 3);
    CHECK(images[1].sample_format == SampleFormat::float32);
    CHECK(images[1].problem.empty());
    CHECK(images[2].id == "spectrum");
    CHECK_THAT(images[2].problem, ContainsSubstring("complex samples"));
    CHECK(images[3].id.empty());
    CHECK(images[3].problem.empty());

    CHECK(starbench::find_image(images, "colour") == 1);
    CHECK(starbench::find_image(images, "3") == 3);
    CHECK(starbench::find_image(images, "4") == std::nullopt);
    CHECK(starbench::find_image(images, "nothing") == std::nullopt);
    CHECK(starbench::find_image(images, "-1") == std::nullopt);

    // The first image by default, as before.
    const Image first = starbench::load_image(path);
    CHECK(first.width() == 3);
    CHECK(first.at(2, 0) == static_cast<float>(13107.0 / 65535.0));
    REQUIRE(first.metadata().keywords.size() == 1);
    CHECK(first.metadata().keywords[0].value == HeaderValue{std::string("L")});
    const std::string profile = "an ICC profile";
    CHECK(first.metadata().icc_profile.size() == profile.size());
    CHECK_FALSE(first.metadata().display_function.has_value());
    const starbench::ImageFileInfo first_info = starbench::inspect_image(path);
    CHECK(first_info.image_index == 0);
    CHECK(first_info.image_count == 4);
    CHECK(first_info.image_id == "luminance");
    const std::vector<starbench::FileProperty> properties{
        {"Observation:Object:Name", "String", "M 42", ""},
        {"Instrument:Sensor:Temperature", "Float32", "-10", "sensor"},
    };
    CHECK(first_info.properties == properties);

    starbench::LoadOptions second_options;
    second_options.image = 1;
    const Image second = starbench::load_image(path, second_options);
    REQUIRE(second.channels() == 3);
    for (std::size_t i = 0; i < 12; ++i) {
        CHECK(second.samples()[i] == static_cast<float>(i) / 8.0F);
    }
    REQUIRE(second.metadata().keywords.size() == 1);
    CHECK(second.metadata().keywords[0].value == HeaderValue{std::string("RGB")});
    CHECK(second.metadata().icc_profile.empty());
    REQUIRE(second.metadata().display_function.has_value());
    CHECK(second.metadata().display_function->channels[0].midtones == 0.25);
    const starbench::ImageFileInfo second_info = starbench::inspect_image(path, 1);
    CHECK(second_info.image_id == "colour");
    CHECK(second_info.metadata == second.metadata());
    CHECK(starbench::inspect_image_header(path, 1).metadata.display_function ==
          second.metadata().display_function);
    const starbench::ImageRowReader rows(path, second_options);
    CHECK(rows.info().channels == 3);
    CHECK(rows.read_rows(1, 1).at(1, 0, 2) == second.at(1, 1, 2));

    starbench::LoadOptions last_options;
    last_options.image = 3;
    CHECK(starbench::load_image(path, last_options).at(0, 0) == static_cast<float>(128.0 / 255.0));
    CHECK(starbench::inspect_image(path, 3).image_id.empty());

    // The one that cannot be read says why, and so does an index beyond the last.
    starbench::LoadOptions complex_options;
    complex_options.image = 2;
    CHECK_THROWS_WITH(starbench::load_image(path, complex_options),
                      ContainsSubstring("complex samples"));
    CHECK_THROWS_WITH(starbench::inspect_image(path, 2), ContainsSubstring("complex samples"));
    starbench::LoadOptions beyond;
    beyond.image = 4;
    CHECK_THROWS_WITH(starbench::load_image(path, beyond),
                      ContainsSubstring("holds 4 images; there is no image 4"));
}

TEST_CASE("XISF units of several images: libXISF writes them, the reader reads each",
          "[xisf][images]") {
    const auto directory = starbench::test::fresh_directory("xisf_several_libxisf");
    const auto path = directory / "unit.xisf";
    LibXISF::XISFWriter writer;
    LibXISF::Image first = libxisf_image<std::uint8_t>(2, 1, 1, LibXISF::Image::UInt8, {0, 255});
    LibXISF::Image second = libxisf_image<std::uint32_t>(
        1, 2, 1, LibXISF::Image::UInt32, {0, std::numeric_limits<std::uint32_t>::max()});
    second.setCompression(LibXISF::DataBlock::LZ4);
    second.addFITSKeyword({"SECOND", "T", ""});
    writer.writeImage(first);
    writer.writeImage(second);
    save_with_libxisf(writer, path);
    REQUIRE(starbench::list_images(path).size() == 2);
    starbench::LoadOptions options;
    options.image = 1;
    const Image loaded = starbench::load_image(path, options);
    CHECK(loaded.at(0, 1) == 1.0F);
    REQUIRE(loaded.metadata().keywords.size() == 1);
    CHECK(loaded.metadata().keywords[0].value == HeaderValue{true});
}

TEST_CASE("FITS and TIFF files hold one image", "[xisf][images]") {
    const auto directory = starbench::test::fresh_directory("single_image_formats");
    for (const char* name : {"image.fits", "image.tif", "image.xisf"}) {
        CAPTURE(name);
        const auto path = directory / name;
        starbench::save_image(test_image(3, 2, 1), path);
        const auto images = starbench::list_images(path);
        REQUIRE(images.size() == 1);
        CHECK(images[0].width == 3);
        CHECK(images[0].problem.empty());
        CHECK(starbench::inspect_image(path).image_count == 1);
        CHECK_THROWS_WITH(starbench::inspect_image(path, 1),
                          ContainsSubstring("there is no image 1"));
        starbench::LoadOptions options;
        options.image = 1;
        CHECK_THROWS_AS(starbench::load_image(path, options), ImageIoError);
        CHECK_THROWS_AS(starbench::ImageRowReader(path, options), ImageIoError);
    }
}

// --- Checksums of data blocks (10.5) ------------------------------------------------------------

namespace {

std::span<const std::byte> bytes_of(const std::string& text) {
    return std::as_bytes(std::span<const char>(text.data(), text.size()));
}

} // namespace

TEST_CASE("XISF checksums: the hash functions give the digests of the standards' examples",
          "[xisf][checksum]") {
    using starbench::detail::sha_hex;
    using starbench::detail::ShaAlgorithm;
    // FIPS 180-4 and FIPS 202 examples ("abc", the two-block messages, a million times 'a'),
    // the empty message and 1000 bytes of a pattern; the digests as other implementations give
    // them.
    const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const std::string four_blocks =
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqr"
        "lmnopqrsmnopqrstnopqrstu";
    const std::string million(1000000, 'a');
    std::string pattern(1000, '\0');
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        pattern[i] = static_cast<char>((i * 31 + 7) & 0xFFU);
    }
    struct Expected {
        ShaAlgorithm algorithm;
        const std::string* message;
        std::string digest;
    };
    const std::string empty;
    const std::string abc = "abc";
    const std::vector<Expected> expected{
        {ShaAlgorithm::sha1, &empty, "da39a3ee5e6b4b0d3255bfef95601890afd80709"},
        {ShaAlgorithm::sha1, &abc, "a9993e364706816aba3e25717850c26c9cd0d89d"},
        {ShaAlgorithm::sha1, &two_blocks, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"},
        {ShaAlgorithm::sha1, &million, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"},
        {ShaAlgorithm::sha1, &pattern, "414475341017ec91703435a6f290324818f983e9"},
        {ShaAlgorithm::sha256, &empty,
         "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {ShaAlgorithm::sha256, &abc,
         "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {ShaAlgorithm::sha256, &two_blocks,
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
        {ShaAlgorithm::sha256, &million,
         "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"},
        {ShaAlgorithm::sha256, &pattern,
         "5097e7d587352f5097062ae679f37bda5802d9f875aba14c8cb4d1a188ada179"},
        {ShaAlgorithm::sha512, &empty,
         "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff831"
         "8d2877eec2f63b931bd47417a81a538327af927da3e"},
        {ShaAlgorithm::sha512, &abc,
         "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3"
         "c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"},
        {ShaAlgorithm::sha512, &four_blocks,
         "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b9"
         "9dec4b5433ac7d329eeb6dd26545e96e55b874be909"},
        {ShaAlgorithm::sha512, &million,
         "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973ebde0ff244877ea60a4cb04"
         "32ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b"},
        {ShaAlgorithm::sha512, &pattern,
         "b41d42e106eca6bf57123566b7ed1550c37d33af23afbfa8e302dfd44c988b3003a26b4140ef42f535e66"
         "ea424e7c4a31616307269e6d520a6508f726da23d0a"},
        {ShaAlgorithm::sha3_256, &empty,
         "a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a"},
        {ShaAlgorithm::sha3_256, &abc,
         "3a985da74fe225b2045c172d6bd390bd855f086e3e9d525b46bfe24511431532"},
        {ShaAlgorithm::sha3_256, &two_blocks,
         "41c0dba2a9d6240849100376a8235e2c82e1b9998a999e21db32dd97496d3376"},
        {ShaAlgorithm::sha3_256, &million,
         "5c8875ae474a3634ba4fd55ec85bffd661f32aca75c6d699d0cdcb6c115891c1"},
        {ShaAlgorithm::sha3_256, &pattern,
         "e9612e6ecfc2fc3c9467302e2563d3155906eaf49e0bb663e460791ef2fec839"},
        {ShaAlgorithm::sha3_512, &empty,
         "a69f73cca23a9ac5c8b567dc185a756e97c982164fe25859e0d1dcc1475c80a615b2123af1f5f94c11e3e"
         "9402c3ac558f500199d95b6d3e301758586281dcd26"},
        {ShaAlgorithm::sha3_512, &abc,
         "b751850b1a57168a5693cd924b6b096e08f621827444f70d884f5d0240d2712e10e116e9192af3c91a7ec"
         "57647e3934057340b4cf408d5a56592f8274eec53f0"},
        {ShaAlgorithm::sha3_512, &four_blocks,
         "afebb2ef542e6579c50cad06d2e578f9f8dd6881d7dc824d26360feebf18a4fa73e3261122948efcfd492"
         "e74e82e2189ed0fb440d187f382270cb455f21dd185"},
        {ShaAlgorithm::sha3_512, &million,
         "3c3a876da14034ab60627c077bb98f7e120a2a5370212dffb3385a18d4f38859ed311d0a9d5141ce9cc5c"
         "66ee689b266a8aa18ace8282a0e0db596c90b0a7b87"},
        {ShaAlgorithm::sha3_512, &pattern,
         "842d060a3f1a6d6b80aaf57258f0edb7e1c0abcfa112479ac989b1527d0b0c5ef6da88b7f6c80cd05a7a1"
         "e08d46865bf02620044ded6ef5c21c8902a38d4f909"},
    };
    for (const Expected& entry : expected) {
        CAPTURE(static_cast<int>(entry.algorithm), entry.message->size());
        CHECK(sha_hex(entry.algorithm, bytes_of(*entry.message)) == entry.digest);
        // Handed over in pieces of every size up to a block and beyond.
        for (const std::size_t piece : {std::size_t{1}, std::size_t{7}, std::size_t{64},
                                        std::size_t{71}, std::size_t{136}, std::size_t{200}}) {
            if (entry.message->size() > 4096 && piece < 64) {
                continue;
            }
            starbench::detail::ShaDigest digest(entry.algorithm);
            const auto all = bytes_of(*entry.message);
            for (std::size_t at = 0; at < all.size(); at += piece) {
                digest.update(all.subspan(at, std::min(piece, all.size() - at)));
            }
            CHECK(digest.hex() == entry.digest);
        }
    }
}

TEST_CASE("XISF checksums are verified before a block is used", "[xisf][checksum]") {
    using starbench::detail::sha_hex;
    using starbench::detail::ShaAlgorithm;
    const auto directory = starbench::test::fresh_directory("xisf_checksums");
    const auto path = directory / "image.xisf";
    const std::string data = u16_little_endian({0, 65535, 32768, 1});
    const auto with_checksum = [&](const std::string& checksum, const std::string& attached) {
        starbench::test::write_file(
            path,
            hand_built_xisf(xisf_header(R"(<Image id="light" geometry="2:2:1" )"
                                        R"(sampleFormat="UInt16" location="attachment:4096:8" )"
                                        R"(checksum=")" +
                                        checksum + R"("/>)"),
                            attached));
    };
    const auto [name, algorithm] = GENERATE(table<std::string, ShaAlgorithm>({
        {"sha-1", ShaAlgorithm::sha1},
        {"sha1", ShaAlgorithm::sha1},
        {"sha-256", ShaAlgorithm::sha256},
        {"sha256", ShaAlgorithm::sha256},
        {"sha-512", ShaAlgorithm::sha512},
        {"sha512", ShaAlgorithm::sha512},
        {"sha3-256", ShaAlgorithm::sha3_256},
        {"sha3-512", ShaAlgorithm::sha3_512},
    }));
    CAPTURE(name);
    const std::string digest = sha_hex(algorithm, bytes_of(data));

    // The right digest: read whole, by rows and as a header.
    with_checksum(name + ":" + digest, data);
    CHECK(starbench::load_image(path).at(1, 0) == 1.0F);
    CHECK(starbench::ImageRowReader(path).read_rows(1, 1).at(1, 0) ==
          starbench::load_image(path).at(1, 1));
    CHECK(starbench::inspect_image(path).width == 2);
    // Written in capitals, as the specification does not ask.
    std::string capitals = digest;
    std::transform(capitals.begin(), capitals.end(), capitals.begin(),
                   [](char c) { return c >= 'a' && c <= 'f' ? static_cast<char>(c - 32) : c; });
    with_checksum(name + ":" + capitals, data);
    CHECK(starbench::load_image(path).at(1, 0) == 1.0F);

    // One sample changed: refused before anything is read, naming the block.
    std::string changed = data;
    changed[7] = '\x02';
    with_checksum(name + ":" + digest, changed);
    CHECK_THROWS_WITH(starbench::load_image(path),
                      ContainsSubstring("image.xisf") &&
                          ContainsSubstring("Image 'light' does not match its checksum"));
    CHECK_THROWS_WITH(starbench::ImageRowReader(path), ContainsSubstring("checksum"));
    // The header alone is still read.
    CHECK(starbench::inspect_image_header(path).width == 2);
}

TEST_CASE("XISF checksums of compressed blocks are of the data as stored", "[xisf][checksum]") {
    if (!LibXISF::DataBlock::CompressionCodecSupported(LibXISF::DataBlock::Zlib)) {
        SKIP("libXISF was built without zlib, so no test data can be made");
    }
    using starbench::detail::sha_hex;
    using starbench::detail::ShaAlgorithm;
    const auto directory = starbench::test::fresh_directory("xisf_checksums_compressed");
    const auto path = directory / "image.xisf";
    std::vector<float> values(20 * 10);
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = static_cast<float>(i % 17) / 16.0F;
    }
    const std::string raw = float_bytes(values);
    const auto subblocks = compressed_subblocks(raw, LibXISF::DataBlock::Zlib, raw.size());
    const std::string compressed = joined(subblocks);
    REQUIRE(compressed.size() < raw.size());
    const auto write = [&](const std::string& digest) {
        starbench::test::write_file(
            path, hand_built_xisf(xisf_header(R"(<Image geometry="20:10:1" sampleFormat="Float32" )"
                                              R"(compression="zlib:)" +
                                              std::to_string(raw.size()) +
                                              R"(" location="attachment:4096:)" +
                                              std::to_string(compressed.size()) +
                                              R"(" checksum="sha-1:)" + digest + R"("/>)"),
                                  compressed));
    };
    write(sha_hex(ShaAlgorithm::sha1, bytes_of(compressed)));
    CHECK(starbench::load_image(path).at(3, 0) == 3.0F / 16.0F);
    // The digest of the uncompressed data is not the block's.
    write(sha_hex(ShaAlgorithm::sha1, bytes_of(raw)));
    CHECK_THROWS_WITH(starbench::load_image(path),
                      ContainsSubstring("does not match its checksum"));
}

TEST_CASE("XISF images are written with checksums when asked for", "[xisf][checksum]") {
    using starbench::detail::sha_hex;
    using starbench::detail::ShaAlgorithm;
    const auto directory = starbench::test::fresh_directory("xisf_checksums_written");
    const auto path = directory / "image.xisf";
    const auto plain = directory / "plain.xisf";
    SaveOptions options;
    options.sample_format =
        GENERATE(SampleFormat::uint8, SampleFormat::uint16, SampleFormat::float32);
    options.compress_xisf = GENERATE(false, true);
    const bool metadata = GENERATE(false, true);
    CAPTURE(static_cast<int>(options.sample_format), options.compress_xisf, metadata);
    // As 32-bit samples more than the 4 MiB the writer passes on at once.
    Image image = test_image(700, 600, 3);
    if (metadata) {
        image.metadata().display_function = awkward_display_function();
        image.metadata().keywords = {{"OBJECT", std::string("<ICCProfile & checksum=\""), ""}};
        image.metadata().icc_profile.assign(200, std::byte{7});
        starbench::set_image_weights(image.metadata(), std::vector<double>{0.25, 0.5, 1.0});
    }
    starbench::ExecutionContext context;
    if (GENERATE(false, true)) {
        context.progress = [](double) {};
    }
    starbench::save_image(image, plain, options, context);
    options.checksum_xisf = true;
    starbench::save_image(image, path, options, context);
    CHECK_FALSE(starbench::inspect_image_header(plain).xisf_checksums);
    CHECK(starbench::inspect_image_header(path).xisf_checksums);

    const auto split_file = [](const std::string& file) {
        std::uint32_t length = 0;
        std::memcpy(&length, file.data() + 8, sizeof(length));
        return std::pair{file.substr(16, length), file.substr(16 + length)};
    };
    const std::string file = starbench::test::read_file(path);
    const auto [xml, block] = split_file(file);
    const auto [plain_xml, plain_block] = split_file(starbench::test::read_file(plain));
    CHECK(plain_xml.find(" checksum=\"") == std::string::npos);
    // The samples, the profile and the weights each carry one, and the samples follow the header
    // unchanged.
    std::size_t count = 0;
    for (auto at = xml.find(" checksum=\"sha-256:"); at != std::string::npos;
         at = xml.find(" checksum=\"sha-256:", at + 1)) {
        ++count;
    }
    CHECK(count == (metadata ? 3U : 1U));
    CHECK(block == plain_block);
    CHECK(xml.find("checksum=\"sha-256:" + sha_hex(ShaAlgorithm::sha256, bytes_of(block)) + '"') !=
          std::string::npos);

    const Image loaded = starbench::load_image(path);
    const Image reference = starbench::load_image(plain);
    CHECK(loaded.metadata() == reference.metadata());
    CHECK(std::ranges::equal(loaded.samples(), reference.samples()));
    LibXISF::XISFReader reader;
    reader.open(new std::ifstream(path, std::ios::binary));
    CHECK(reader.getImage(0, true).imageDataSize() > 0);

    // A changed bit in any of the blocks.
    const auto refused = [&](std::size_t position, char value, const std::string& name) {
        std::string damaged = file;
        REQUIRE(damaged.at(position) != value);
        damaged[position] = value;
        starbench::test::write_file(path, damaged);
        CAPTURE(name);
        CHECK_THROWS_WITH(starbench::load_image(path),
                          ContainsSubstring(name) &&
                              ContainsSubstring("does not match its checksum"));
    };
    const std::size_t last = file.size() - 1;
    refused(last, static_cast<char>(file[last] ^ 1), "Image");
    if (metadata) {
        const auto text_of_element = [&](const std::string& tag) {
            return file.find('>', file.find(tag)) + 1;
        };
        const auto profile = text_of_element("<ICCProfile checksum");
        refused(profile, file[profile] == 'A' ? 'B' : 'A', "ICCProfile");
        const auto weights = text_of_element("<Property id=\"PCL:ImageWeight\"");
        refused(weights, file[weights] == 'A' ? 'E' : 'A', "Property");
    }
}

TEST_CASE("XISF checksums: unknown algorithms and malformed digests", "[xisf][checksum]") {
    const auto directory = starbench::test::fresh_directory("xisf_checksums_malformed");
    const auto path = directory / "image.xisf";
    const std::string data = u16_little_endian({0, 65535, 32768, 1});
    const auto write = [&](const std::string& checksum) {
        starbench::test::write_file(
            path, hand_built_xisf(xisf_header(R"(<Image geometry="2:2:1" sampleFormat="UInt16" )"
                                              R"(location="attachment:4096:8" checksum=")" +
                                              checksum + R"("/>)"),
                                  data));
    };
    // An algorithm the specification does not name makes the image unavailable (section 7).
    write("md5:00112233445566778899aabbccddeeff");
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("unknown algorithm"));
    REQUIRE(starbench::list_images(path).size() == 1);
    CHECK_THAT(starbench::list_images(path)[0].problem, ContainsSubstring("unknown algorithm"));
    // A digest of the wrong length, with a character that is no hexadecimal digit, or none.
    for (const std::string checksum :
         {"sha-1:0011", "sha-1:da39a3ee5e6b4b0d3255bfef95601890afd8070g", "sha-1", "sha-1:"}) {
        CAPTURE(checksum);
        write(checksum);
        CHECK_THROWS_WITH(starbench::load_image(path),
                          ContainsSubstring("invalid checksum attribute"));
    }
}

// --- Samples that cannot be what the file declares -------------------------------------------

namespace {

std::string f32_little_endian(const std::vector<float>& values) {
    std::string bytes;
    for (const float value : values) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        for (unsigned shift = 0; shift < 32; shift += 8) {
            bytes.push_back(static_cast<char>((bits >> shift) & 0xFFU));
        }
    }
    return bytes;
}

// A Gray Float32 image of the samples in one row, with the bounds attribute given (none where
// empty), its data at byte 4096 plus skip: the header then places the data skip bytes after
// where they lie, as in a file whose data were written one byte too early.
std::string float_image(const std::vector<float>& samples, const std::string& bounds,
                        std::size_t skip = 0) {
    const std::string data = f32_little_endian(samples) + std::string(skip, '\0');
    return hand_built_xisf(
        xisf_header(R"(<Image geometry=")" + std::to_string(samples.size()) +
                    R"(:1:1" sampleFormat="Float32" colorSpace="Gray")" +
                    (bounds.empty() ? std::string() : R"( bounds=")" + bounds + "\"") +
                    R"( location="attachment:)" + std::to_string(4096 + skip) + ":" +
                    std::to_string(samples.size() * 4) + R"("/>)"),
        data);
}

// What loading the file says: the cautions, and the findings.
struct Heard {
    std::vector<std::string> cautions;
    std::vector<starbench::ImplausibleSamples> findings;
    Image image;
};

Heard load_heard(const std::filesystem::path& path) {
    Heard heard;
    starbench::ExecutionContext context;
    context.cautions = [&](std::string_view caution) { heard.cautions.emplace_back(caution); };
    context.findings = [&](const std::any& found) {
        const auto* samples =
            std::any_cast<std::shared_ptr<const starbench::ImplausibleSamples>>(&found);
        REQUIRE(samples != nullptr);
        heard.findings.push_back(**samples);
    };
    heard.image = starbench::load_image(path, {}, context);
    return heard;
}

} // namespace

TEST_CASE("XISF: honest floating-point samples are read without a word", "[xisf][implausible]") {
    const auto directory = starbench::test::fresh_directory("xisf_honest_samples");
    const auto path = directory / "image.xisf";
    // Data of 0 to 1 that overshoot as calibrated and integrated frames do, and samples without
    // a value, which mark pixels without a value.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    starbench::test::write_file(path,
                                float_image({-0.2F, 0.0F, 0.5F, 1.0F, 3.5F, 250.0F, nan}, "0:1"));
    Heard heard = load_heard(path);
    CHECK(heard.cautions.empty());
    CHECK(heard.findings.empty());
    CHECK(heard.image.samples()[5] == 250.0F);
    // Data numbers with the bounds that say so, and data numbers of 32 bits with bounds of 0 to 1
    // (unscaled data, which Calibration takes back from data numbers).
    starbench::test::write_file(path, float_image({0.0F, 1200.0F, 65535.0F}, "0:65535"));
    CHECK(load_heard(path).cautions.empty());
    starbench::test::write_file(path, float_image({0.0F, 1200.0F, 4.0e9F}, "0:1"));
    CHECK(load_heard(path).cautions.empty());
    // Without bounds, 0 to 1 count.
    starbench::test::write_file(path, float_image({0.0F, 0.5F, 70000.0F}, ""));
    CHECK(load_heard(path).cautions.empty());
}

TEST_CASE("XISF: samples that cannot be what the file declares give one caution",
          "[xisf][implausible]") {
    const auto directory = starbench::test::fresh_directory("xisf_implausible_samples");
    const auto path = directory / "image.xisf";
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();

    SECTION("infinite samples, samples without a value beside them") {
        starbench::test::write_file(path, float_image({0.25F, inf, -inf, nan, 0.75F}, "0:1"));
        const Heard heard = load_heard(path);
        REQUIRE(heard.cautions.size() == 1);
        REQUIRE(heard.findings.size() == 1);
        const starbench::ImplausibleSamples& found = heard.findings.front();
        CHECK(found.count == 2);
        CHECK(found.total == 5);
        CHECK(found.lowest == -inf);
        CHECK(found.highest == inf);
        CHECK(found.bound_low == 0.0);
        CHECK(found.bound_high == 1.0);
        const std::u8string name = path.u8string();
        CHECK(heard.cautions.front() ==
              starbench::implausible_samples_caution(std::string(name.begin(), name.end()), found));
        CHECK_THAT(heard.cautions.front(),
                   ContainsSubstring(": 2 of 5 samples (40 %) are infinite or lie far outside "
                                     "the bounds of the file (0 to 1), and the samples range "
                                     "from -inf to inf; the file may be damaged and should be "
                                     "written again"));
        // The samples stay as the file holds them.
        CHECK(heard.image.samples()[1] == inf);
        CHECK(std::isnan(heard.image.samples()[3]));
    }
    SECTION("finite samples far beyond the bounds, in widths of the bounds") {
        starbench::test::write_file(path, float_image({0.5F, 2.0e4F, -1.0e10F}, "-1:1"));
        const Heard heard = load_heard(path);
        REQUIRE(heard.findings.size() == 1);
        CHECK(heard.findings.front().count == 1);
        CHECK(heard.findings.front().bound_low == -1.0);
        CHECK(heard.findings.front().lowest == -1.0e10F);
        CHECK(heard.findings.front().highest == 2.0e4F);
        CHECK_THAT(heard.cautions.front(), ContainsSubstring("bounds of the file (-1 to 1)"));
    }
    SECTION("data read one byte from where they lie") {
        // Values such as a master holds; read from one byte further on, the bytes of each
        // sample's mantissa become the next sample's exponent.
        std::vector<float> samples;
        std::mt19937 random(11);
        std::uniform_real_distribution<float> level(0.0F, 1.0F);
        for (std::size_t i = 0; i < 256; ++i) {
            samples.push_back(level(random));
        }
        starbench::test::write_file(path, float_image(samples, "0:1"));
        CHECK(load_heard(path).cautions.empty());
        starbench::test::write_file(path, float_image(samples, "0:1", 1));
        const Heard heard = load_heard(path);
        REQUIRE(heard.cautions.size() == 1);
        REQUIRE(heard.findings.size() == 1);
        CAPTURE(heard.cautions.front());
        CHECK(heard.findings.front().count > 256 / 10);
        CHECK(heard.findings.front().total == 256);
        CHECK(heard.findings.front().highest > 1.0e30);
        // The rows of the file read the same samples, without a word.
        starbench::ImageRowReader rows(path);
        CHECK(starbench::test::identical(rows.read_rows(0, 1), heard.image));
    }
    SECTION("Float64 samples, compressed or not") {
        LibXISF::Image image = libxisf_image(2, 2, 1, LibXISF::Image::Float64,
                                             std::vector<double>{0.5, 1.0e300, 0.25, 0.0});
        save_with_libxisf(image, path);
        const Heard heard = load_heard(path);
        REQUIRE(heard.findings.size() == 1);
        CHECK(heard.findings.front().count == 1);
        image.setCompression(LibXISF::DataBlock::Zlib);
        save_with_libxisf(image, path);
        REQUIRE(load_heard(path).findings.size() == 1);
    }
    SECTION("infinite samples count whatever the bounds") {
        // Bounds so wide that the limits of implausible samples lie beyond the largest float.
        for (const std::string bounds : {"0:1e30", "-1e30:0", "-3e38:3e38"}) {
            CAPTURE(bounds);
            starbench::test::write_file(path, float_image({inf, 0.5F, -inf, 2.0e38F}, bounds));
            const Heard heard = load_heard(path);
            REQUIRE(heard.findings.size() == 1);
            CHECK(heard.findings.front().count == 2);
            CHECK(heard.findings.front().lowest == -inf);
            CHECK(heard.findings.front().highest == inf);
        }
        // Finite samples within such limits count as nothing.
        starbench::test::write_file(path, float_image({3.0e38F, -3.0e38F, 0.5F}, "0:1e30"));
        CHECK(load_heard(path).findings.empty());
    }
    SECTION("Float64 samples are compared as the file stores them") {
        // With the bounds 0 to 1 the limit lies at 1 + 2^32 = 4294967297; 4294967298 is beyond it,
        // though both become 4294967296 as a float.
        const double beyond = 4294967298.0;
        const double within = 4294967296.0;
        LibXISF::Image image = libxisf_image(2, 2, 1, LibXISF::Image::Float64,
                                             std::vector<double>{0.5, beyond, 0.25, within});
        save_with_libxisf(image, path);
        Heard heard = load_heard(path);
        REQUIRE(heard.findings.size() == 1);
        CHECK(heard.findings.front().count == 1);
        CHECK(heard.findings.front().highest == beyond);
        image.setCompression(LibXISF::DataBlock::Zlib);
        save_with_libxisf(image, path);
        heard = load_heard(path);
        REQUIRE(heard.findings.size() == 1);
        CHECK(heard.findings.front().count == 1);
        CHECK(heard.findings.front().highest == beyond);
        // Within the limit as stored: nothing.
        save_with_libxisf(libxisf_image(2, 1, 1, LibXISF::Image::Float64,
                                        std::vector<double>{within, 4294967297.0}),
                          path);
        CHECK(load_heard(path).findings.empty());
    }
    SECTION("integer samples are never implausible") {
        starbench::test::write_file(path, valid_hand_built_image());
        CHECK(load_heard(path).cautions.empty());
    }
    SECTION("a caller that hears nothing still reads the image") {
        starbench::test::write_file(path, float_image({inf, 0.5F}, "0:1"));
        CHECK(starbench::load_image(path).samples()[1] == 0.5F);
    }
}

TEST_CASE("XISF: data blocks the file cannot hold are refused", "[xisf][implausible]") {
    const auto directory = starbench::test::fresh_directory("xisf_impossible_positions");
    const auto path = directory / "image.xisf";
    const std::string data = f32_little_endian({0.5F, 0.25F});
    const auto with_location = [&](const std::string& location) {
        starbench::test::write_file(
            path, hand_built_xisf(xisf_header(R"(<Image geometry="2:1:1" sampleFormat="Float32" )"
                                              R"(bounds="0:1" location="attachment:)" +
                                              location + R"("/>)"),
                                  data));
    };
    // Running past the end of the file, starting in the header.
    with_location("4097:8");
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("lies outside the file"));
    with_location("100:8");
    CHECK_THROWS_WITH(starbench::load_image(path), ContainsSubstring("lies outside the file"));
    with_location("4096:8");
    CHECK(starbench::load_image(path).samples()[1] == 0.25F);
}

TEST_CASE("Channel weights survive FITS and XISF copies and standalone XISF properties",
          "[xisf][integration]") {
    const auto dir = starbench::test::fresh_directory("weight_properties");
    starbench::Image image(4, 4, 3);
    const std::vector<double> weights{0.25, 1.0, 0.625};
    starbench::set_image_weights(image.metadata(), weights);
    for (const auto& name : {"rgb.fits", "rgb.xisf"}) {
        const auto path = dir / name;
        static_cast<void>(starbench::save_image(image, path));
        CHECK(starbench::image_weights(starbench::load_image(path).metadata(), 3) == weights);
    }
    const auto bytes = starbench::test::read_file(dir / "rgb.xisf");
    CHECK(bytes.find("PCL:ImageWeight") != std::string::npos);
    CHECK(bytes.find("AAAAAAAA0D8AAAAAAADwPwAAAAAAAOQ/") != std::string::npos);
    const auto mono = dir / "mono.xisf";
    for (const auto& property : {R"(<Property id="PCL:ImageWeight" type="F32Vector" length="1" )"
                                 R"(location="inline:base64">AAAAPw==</Property>)",
                                 R"(<Property id="PCL:ImageWeight" type="F64Vector" length="1" )"
                                 R"(location="inline:base64">AAAAAAAA4D8=</Property>)"}) {
        starbench::test::write_file(mono, valid_hand_built_image(property));
        CHECK(starbench::image_weights(starbench::load_image(mono).metadata(), 1) ==
              std::vector<double>{0.5});
    }
}
