// SPDX-License-Identifier: GPL-3.0-or-later

// TIFF reading and writing. Files read here are written by the engine (round trips), written
// directly with libtiff in the variants the engine's writer does not produce, or built byte by
// byte from TIFF 6.0, section 2 (image file header and directory entries).

#include "test_support.h"

#include "io/format.h"
#include "io/tiff_format.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <tiffio.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using starbench::FileFormat;
using starbench::Image;
using starbench::ImageIoError;
using starbench::SampleFormat;
using starbench::SaveOptions;

namespace {

// --- libtiff access for the tests -------------------------------------------------------------

int record_message(TIFF* /*tif*/, void* user_data, const char* /*module*/, const char* format,
                   va_list arguments) {
    std::array<char, 512> buffer{};
    std::vsnprintf(buffer.data(), buffer.size(), format, arguments);
    auto& messages = *static_cast<std::string*>(user_data);
    messages += buffer.data();
    messages += '\n';
    return 1;
}

int ignore_message(TIFF* /*tif*/, void* /*user_data*/, const char* /*module*/,
                   const char* /*format*/, va_list /*arguments*/) {
    return 1;
}

// A file opened with libtiff directly. Errors are collected and checked by close().
class TestTiff {
  public:
    TestTiff(const std::filesystem::path& path, const char* mode) {
        TIFFOpenOptions* options = TIFFOpenOptionsAlloc();
        TIFFOpenOptionsSetErrorHandlerExtR(options, &record_message, &errors_);
        TIFFOpenOptionsSetWarningHandlerExtR(options, &ignore_message, nullptr);
#ifdef _WIN32
        tif_ = TIFFOpenWExt(path.c_str(), mode, options);
#else
        tif_ = TIFFOpenExt(path.c_str(), mode, options);
#endif
        TIFFOpenOptionsFree(options);
        if (tif_ == nullptr) {
            FAIL("libtiff cannot open the test file: " << errors_);
        }
    }
    TestTiff(const TestTiff&) = delete;
    TestTiff& operator=(const TestTiff&) = delete;
    ~TestTiff() {
        if (tif_ != nullptr) {
            TIFFClose(tif_);
        }
    }

    [[nodiscard]] TIFF* get() const { return tif_; }

    void close() {
        TIFFClose(tif_);
        tif_ = nullptr;
        if (!errors_.empty()) {
            FAIL("libtiff reported errors: " << errors_);
        }
    }

  private:
    TIFF* tif_ = nullptr;
    std::string errors_;
};

template <typename... Values> void set_field(TIFF* tif, std::uint32_t tag, Values... values) {
    if (TIFFSetField(tif, tag, values...) == 0) {
        FAIL("libtiff refused tag " << tag);
    }
}

template <typename T> T get_field(TIFF* tif, std::uint32_t tag) {
    T value{};
    if (TIFFGetField(tif, tag, &value) == 0) {
        FAIL("tag " << tag << " is missing");
    }
    return value;
}

bool deflate_built() { return TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE) != 0; }

// --- Images written directly with libtiff -----------------------------------------------------

// Where stored row 0 and stored column 0 are shown (TIFF 6.0, section 8, Orientation).
enum class Side { top, bottom, left, right };
struct OrientationSides {
    Side row0;
    Side column0;
};
OrientationSides sides_of(std::uint16_t orientation) {
    switch (orientation) {
    case 2:
        return {Side::top, Side::right};
    case 3:
        return {Side::bottom, Side::right};
    case 4:
        return {Side::bottom, Side::left};
    case 5:
        return {Side::left, Side::top};
    case 6:
        return {Side::right, Side::top};
    case 7:
        return {Side::right, Side::bottom};
    case 8:
        return {Side::left, Side::bottom};
    default:
        return {Side::top, Side::left};
    }
}

struct StoredImage {
    std::uint32_t width = 7;
    std::uint32_t height = 5;
    std::uint16_t samples = 1;
    std::uint16_t bits = 8;
    std::uint16_t format = SAMPLEFORMAT_UINT;
    std::uint16_t photometric = PHOTOMETRIC_MINISBLACK;
    std::uint16_t planar = PLANARCONFIG_CONTIG;
    std::uint16_t compression = COMPRESSION_NONE;
    std::uint16_t predictor = 0;   // 0: no Predictor tag
    std::uint16_t orientation = 0; // 0: no Orientation tag
    std::uint16_t fill_order = 0;  // 0: no FillOrder tag
    std::uint32_t rows_per_strip = 2;
    std::uint32_t tile_width = 0; // tiled when not 0
    std::uint32_t tile_height = 0;
    std::vector<std::uint16_t> extra_samples;
    std::string mode = "wl";
    bool zero = false; // all samples 0

    [[nodiscard]] bool typed() const {
        if (format == SAMPLEFORMAT_IEEEFP) {
            return bits == 32 || bits == 64;
        }
        return bits == 8 || bits == 16 || bits == 32 || bits == 64;
    }
    [[nodiscard]] bool transposed() const { return orientation >= 5; }
    [[nodiscard]] std::uint32_t shown_width() const { return transposed() ? height : width; }
    [[nodiscard]] std::uint32_t shown_height() const { return transposed() ? width : height; }
};

// Integer samples as a bit pattern of `bits` bits, covering 0, the maximum (all ones) and, for
// signed samples, the most negative value.
std::uint64_t integer_bits(const StoredImage& spec, std::uint32_t x, std::uint32_t y,
                           std::uint16_t sample) {
    const std::uint64_t mask =
        spec.bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << spec.bits) - 1;
    if (spec.zero) {
        return 0;
    }
    if (y == 0 && x < 3) {
        const std::uint64_t corners[3] = {0, mask, std::uint64_t{1} << (spec.bits - 1)};
        return corners[x];
    }
    std::uint64_t h = (std::uint64_t{x} * 0x9E3779B97F4A7C15ULL) ^
                      (std::uint64_t{y} * 0xC2B2AE3D27D4EB4FULL) ^
                      (std::uint64_t{sample} * 0x165667B19E3779F9ULL);
    h ^= h >> 29;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 32;
    return h & mask;
}

double floating_value(const StoredImage& spec, std::uint32_t x, std::uint32_t y,
                      std::uint16_t sample) {
    if (spec.zero) {
        return 0.0;
    }
    return static_cast<double>((x * 7 + y * 13 + sample * 29U) % 41U) / 20.0 - 0.5 +
           static_cast<double>(x) * 1e-7;
}

void store_sample(const StoredImage& spec, std::uint32_t x, std::uint32_t y, std::uint16_t sample,
                  unsigned char* target) {
    if (spec.format == SAMPLEFORMAT_IEEEFP) {
        const double value = floating_value(spec, x, y, sample);
        if (spec.bits == 32) {
            const auto single = static_cast<float>(value);
            std::memcpy(target, &single, sizeof(single));
        } else {
            std::memcpy(target, &value, sizeof(value));
        }
        return;
    }
    const std::uint64_t bits = integer_bits(spec, x, y, sample);
    switch (spec.bits) {
    case 8: {
        const auto value = static_cast<std::uint8_t>(bits);
        std::memcpy(target, &value, sizeof(value));
        break;
    }
    case 16: {
        const auto value = static_cast<std::uint16_t>(bits);
        std::memcpy(target, &value, sizeof(value));
        break;
    }
    case 32: {
        const auto value = static_cast<std::uint32_t>(bits);
        std::memcpy(target, &value, sizeof(value));
        break;
    }
    default:
        std::memcpy(target, &bits, sizeof(bits));
        break;
    }
}

// The value load_image must produce for a stored sample, computed from the rules in
// docs/architecture.md ("Images") without the engine's conversion functions.
float expected_value(const StoredImage& spec, std::uint32_t x, std::uint32_t y,
                     std::uint16_t sample) {
    const bool invert = spec.photometric == PHOTOMETRIC_MINISWHITE;
    if (spec.format == SAMPLEFORMAT_IEEEFP) {
        const double value = floating_value(spec, x, y, sample);
        if (spec.bits == 32) {
            const auto single = static_cast<float>(value);
            return invert ? 1.0F - single : single;
        }
        return static_cast<float>(invert ? 1.0 - value : value);
    }
    const double full_range = std::ldexp(1.0, spec.bits) - 1.0;
    const std::uint64_t mask =
        spec.bits == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << spec.bits) - 1;
    const std::uint64_t bits = integer_bits(spec, x, y, sample);
    if (spec.format == SAMPLEFORMAT_INT) {
        // Two's complement value of `bits` bits.
        const bool negative = ((bits >> (spec.bits - 1)) & 1U) != 0;
        const double magnitude =
            negative ? -static_cast<double>((~bits & mask) + 1) : static_cast<double>(bits);
        return static_cast<float>(magnitude / full_range);
    }
    return static_cast<float>(static_cast<double>(invert ? mask - bits : bits) / full_range);
}

void write_stored(const std::filesystem::path& path, const StoredImage& spec) {
    TestTiff file(path, spec.mode.c_str());
    TIFF* const tif = file.get();
    set_field(tif, TIFFTAG_IMAGEWIDTH, spec.width);
    set_field(tif, TIFFTAG_IMAGELENGTH, spec.height);
    set_field(tif, TIFFTAG_SAMPLESPERPIXEL, static_cast<int>(spec.samples));
    set_field(tif, TIFFTAG_BITSPERSAMPLE, static_cast<int>(spec.bits));
    set_field(tif, TIFFTAG_SAMPLEFORMAT, static_cast<int>(spec.format));
    set_field(tif, TIFFTAG_PHOTOMETRIC, static_cast<int>(spec.photometric));
    set_field(tif, TIFFTAG_PLANARCONFIG, static_cast<int>(spec.planar));
    set_field(tif, TIFFTAG_COMPRESSION, static_cast<int>(spec.compression));
    if (spec.predictor != 0) {
        set_field(tif, TIFFTAG_PREDICTOR, static_cast<int>(spec.predictor));
    }
    if (spec.orientation != 0) {
        set_field(tif, TIFFTAG_ORIENTATION, static_cast<int>(spec.orientation));
    }
    if (spec.fill_order != 0) {
        set_field(tif, TIFFTAG_FILLORDER, static_cast<int>(spec.fill_order));
    }
    if (!spec.extra_samples.empty()) {
        set_field(tif, TIFFTAG_EXTRASAMPLES, static_cast<int>(spec.extra_samples.size()),
                  spec.extra_samples.data());
    }
    std::vector<std::uint16_t> colour_map;
    if (spec.photometric == PHOTOMETRIC_PALETTE) {
        colour_map.assign(std::size_t{1} << spec.bits, 0);
        set_field(tif, TIFFTAG_COLORMAP, colour_map.data(), colour_map.data(), colour_map.data());
    }
    if (spec.photometric == PHOTOMETRIC_YCBCR) {
        set_field(tif, TIFFTAG_YCBCRSUBSAMPLING, 1, 1);
    }
    const bool tiled = spec.tile_width != 0;
    if (tiled) {
        set_field(tif, TIFFTAG_TILEWIDTH, spec.tile_width);
        set_field(tif, TIFFTAG_TILELENGTH, spec.tile_height);
    } else {
        set_field(tif, TIFFTAG_ROWSPERSTRIP, spec.rows_per_strip);
    }

    const bool separate = spec.planar == PLANARCONFIG_SEPARATE;
    const std::uint16_t planes = separate ? spec.samples : std::uint16_t{1};
    const std::size_t pixel_samples = separate ? 1 : spec.samples;
    const std::size_t bytes = spec.bits / 8U;
    // Fills the samples of stored rows first_row.. of a strip or tile starting at column left.
    const auto fill = [&](std::vector<unsigned char>& buffer, std::uint16_t plane,
                          std::uint32_t left, std::uint32_t top, std::uint32_t columns,
                          std::uint32_t rows, std::size_t row_samples) {
        if (!spec.typed()) {
            return; // zeros in formats the engine does not read
        }
        for (std::uint32_t r = 0; r < rows && top + r < spec.height; ++r) {
            for (std::uint32_t c = 0; c < columns && left + c < spec.width; ++c) {
                for (std::size_t s = 0; s < pixel_samples; ++s) {
                    const auto sample = static_cast<std::uint16_t>(separate ? plane : s);
                    unsigned char* target =
                        buffer.data() + (r * row_samples + c * pixel_samples + s) * bytes;
                    store_sample(spec, left + c, top + r, sample, target);
                }
            }
        }
    };
    if (tiled) {
        const auto tile_size = static_cast<std::size_t>(TIFFTileSize(tif));
        for (std::uint16_t plane = 0; plane < planes; ++plane) {
            for (std::uint32_t top = 0; top < spec.height; top += spec.tile_height) {
                for (std::uint32_t left = 0; left < spec.width; left += spec.tile_width) {
                    std::vector<unsigned char> buffer(tile_size, 0);
                    fill(buffer, plane, left, top, spec.tile_width, spec.tile_height,
                         spec.tile_width * pixel_samples);
                    REQUIRE(TIFFWriteEncodedTile(tif, TIFFComputeTile(tif, left, top, 0, plane),
                                                 buffer.data(),
                                                 static_cast<tmsize_t>(buffer.size())) >= 0);
                }
            }
        }
    } else {
        for (std::uint16_t plane = 0; plane < planes; ++plane) {
            for (std::uint32_t top = 0; top < spec.height; top += spec.rows_per_strip) {
                const std::uint32_t rows = std::min(spec.rows_per_strip, spec.height - top);
                std::vector<unsigned char> buffer(
                    static_cast<std::size_t>(TIFFVStripSize(tif, rows)), 0);
                fill(buffer, plane, 0, top, spec.width, rows, spec.width * pixel_samples);
                REQUIRE(TIFFWriteEncodedStrip(tif, TIFFComputeStrip(tif, top, plane), buffer.data(),
                                              static_cast<tmsize_t>(buffer.size())) >= 0);
            }
        }
    }
    file.close();
}

// Checks inspect_image and load_image against the stored samples.
void check_reads_as_stored(const std::filesystem::path& path, const StoredImage& spec,
                           std::size_t colour_channels, SampleFormat sample_format) {
    const auto info = starbench::inspect_image(path);
    CHECK(info.format == FileFormat::tiff);
    CHECK(info.width == spec.shown_width());
    CHECK(info.height == spec.shown_height());
    CHECK(info.channels == colour_channels);
    CHECK(info.sample_format == sample_format);
    CHECK(info.metadata.keywords.empty());

    const Image image = starbench::load_image(path);
    REQUIRE(image.width() == spec.shown_width());
    REQUIRE(image.height() == spec.shown_height());
    REQUIRE(image.channels() == colour_channels);
    CHECK(image.metadata().keywords.empty());

    const OrientationSides sides = sides_of(spec.orientation);
    std::size_t mismatches = 0;
    for (std::uint32_t y = 0; y < spec.height; ++y) {
        for (std::uint32_t x = 0; x < spec.width; ++x) {
            std::size_t shown_x = 0;
            std::size_t shown_y = 0;
            if (spec.transposed()) {
                shown_x = sides.row0 == Side::left ? y : spec.height - 1 - y;
                shown_y = sides.column0 == Side::top ? x : spec.width - 1 - x;
            } else {
                shown_y = sides.row0 == Side::top ? y : spec.height - 1 - y;
                shown_x = sides.column0 == Side::left ? x : spec.width - 1 - x;
            }
            for (std::uint16_t c = 0; c < colour_channels; ++c) {
                if (image.at(shown_x, shown_y, c) != expected_value(spec, x, y, c)) {
                    if (mismatches == 0) {
                        UNSCOPED_INFO("first mismatch at stored x "
                                      << x << ", y " << y << ", sample " << c << ": "
                                      << image.at(shown_x, shown_y, c) << " instead of "
                                      << expected_value(spec, x, y, c));
                    }
                    ++mismatches;
                }
            }
        }
    }
    CHECK(mismatches == 0);
}

// The same size and the same samples, bit for bit.
bool same_bits(const Image& a, const Image& b) {
    if (a.width() != b.width() || a.height() != b.height() || a.channels() != b.channels()) {
        return false;
    }
    return std::equal(a.samples().begin(), a.samples().end(), b.samples().begin(),
                      [](float x, float y) {
                          return std::bit_cast<std::uint32_t>(x) == std::bit_cast<std::uint32_t>(y);
                      });
}

// --- Images written by the engine -------------------------------------------------------------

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

std::string error_message(const std::filesystem::path& path, bool inspect) {
    try {
        if (inspect) {
            static_cast<void>(starbench::inspect_image(path));
        } else {
            static_cast<void>(starbench::load_image(path));
        }
    } catch (const ImageIoError& error) {
        return error.what();
    }
    FAIL("no ImageIoError thrown");
    return {};
}

std::size_t occurrences(std::string_view text, std::string_view part) {
    std::size_t count = 0;
    for (auto position = text.find(part); position != std::string_view::npos;
         position = text.find(part, position + part.size())) {
        ++count;
    }
    return count;
}

// Loading and inspecting fail with the expected problem, naming the file once.
void require_load_error(const std::filesystem::path& path, const std::string& expected) {
    for (const bool inspect : {false, true}) {
        CAPTURE(inspect);
        const std::string message = error_message(path, inspect);
        CHECK_THAT(message, ContainsSubstring(expected));
        CHECK(occurrences(message, path.filename().string()) == 1);
    }
}

// --- Byte-level access to classic TIFF files (TIFF 6.0, section 2) ----------------------------

struct ClassicTiff {
    std::string bytes;
    bool little_endian = true;

    [[nodiscard]] std::uint32_t read(std::size_t offset, std::size_t size) const {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const auto byte = static_cast<unsigned char>(bytes.at(offset + i));
            const std::size_t shift = little_endian ? i : size - 1 - i;
            value |= static_cast<std::uint32_t>(byte) << (8 * shift);
        }
        return value;
    }
    void write(std::size_t offset, std::size_t size, std::uint32_t value) {
        for (std::size_t i = 0; i < size; ++i) {
            const std::size_t shift = little_endian ? i : size - 1 - i;
            bytes.at(offset + i) = static_cast<char>((value >> (8 * shift)) & 0xFFU);
        }
    }
    [[nodiscard]] std::size_t directory_offset() const { return read(4, 4); }

    // Offset of the 12-byte entry of tag in the first directory.
    [[nodiscard]] std::optional<std::size_t> entry(std::uint16_t tag) const {
        const std::size_t directory = directory_offset();
        const std::uint32_t count = read(directory, 2);
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t offset = directory + 2 + 12 * std::size_t{i};
            if (read(offset, 2) == tag) {
                return offset;
            }
        }
        return std::nullopt;
    }

    // Replaces the value of a SHORT tag with one value.
    void set_short(std::uint16_t tag, std::uint16_t value) {
        const auto offset = entry(tag);
        REQUIRE(offset.has_value());
        REQUIRE(read(*offset + 2, 2) == TIFF_SHORT);
        REQUIRE(read(*offset + 4, 4) == 1);
        write(*offset + 8, 2, value);
    }

    // Replaces element index of a SHORT or LONG array tag.
    void set_array_element(std::uint16_t tag, std::uint32_t index, std::uint32_t value) {
        const auto offset = entry(tag);
        REQUIRE(offset.has_value());
        const std::uint32_t type = read(*offset + 2, 2);
        REQUIRE((type == TIFF_SHORT || type == TIFF_LONG));
        const std::size_t size = type == TIFF_SHORT ? 2 : 4;
        const std::uint32_t count = read(*offset + 4, 4);
        REQUIRE(index < count);
        // Values that fit into the 4-byte value field are stored there, others at an offset.
        const std::size_t values = count * size <= 4 ? *offset + 8 : read(*offset + 8, 4);
        write(values + index * size, size, value);
    }
};

ClassicTiff read_classic(const std::filesystem::path& path) {
    ClassicTiff tiff;
    tiff.bytes = starbench::test::read_file(path);
    REQUIRE(tiff.bytes.size() >= 8);
    tiff.little_endian = tiff.bytes[0] == 'I';
    REQUIRE(tiff.read(2, 2) == 42);
    return tiff;
}

// A minimal classic little-endian TIFF with one strip of `data_size` bytes, built entry by entry.
std::string hand_built_tiff(std::uint32_t width, std::uint32_t height, std::uint16_t compression,
                            std::uint32_t declared_byte_count, std::uint32_t data_size) {
    struct Entry {
        std::uint16_t tag;
        std::uint16_t type;
        std::uint32_t value;
    };
    constexpr std::uint32_t entries = 10;
    constexpr std::uint32_t data_offset = 8 + 2 + entries * 12 + 4;
    const Entry directory[entries] = {
        {256, TIFF_LONG, width},               // ImageWidth
        {257, TIFF_LONG, height},              // ImageLength
        {258, TIFF_SHORT, 32},                 // BitsPerSample
        {259, TIFF_SHORT, compression},        // Compression
        {262, TIFF_SHORT, 1},                  // PhotometricInterpretation: MinIsBlack
        {273, TIFF_LONG, data_offset},         // StripOffsets
        {277, TIFF_SHORT, 1},                  // SamplesPerPixel
        {278, TIFF_LONG, height},              // RowsPerStrip
        {279, TIFF_LONG, declared_byte_count}, // StripByteCounts
        {339, TIFF_SHORT, 3},                  // SampleFormat: IEEE floating point
    };
    ClassicTiff tiff;
    tiff.bytes = std::string("II\x2A\0", 4) + std::string(4, '\0');
    tiff.write(4, 4, 8);
    tiff.bytes.append(2 + entries * 12 + 4, '\0');
    tiff.write(8, 2, entries);
    for (std::uint32_t i = 0; i < entries; ++i) {
        const std::size_t offset = 10 + 12 * std::size_t{i};
        tiff.write(offset, 2, directory[i].tag);
        tiff.write(offset + 2, 2, directory[i].type);
        tiff.write(offset + 4, 4, 1);
        tiff.write(offset + 8, directory[i].type == TIFF_SHORT ? 2 : 4, directory[i].value);
    }
    tiff.bytes.append(data_size, '\x55');
    return tiff.bytes;
}

} // namespace

// --- Round trips ------------------------------------------------------------------------------

TEST_CASE("TIFF round trip for every sample format", "[tiff]") {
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
        "tiff_round_trip_" + std::string(starbench::sample_format_name(format)) + "_" +
        std::to_string(channels));
    const auto path = directory / "image.tif";

    const Image original = test_image(37, 23, channels);
    SaveOptions options;
    options.sample_format = format;
    starbench::save_image(original, path, options);

    const auto info = starbench::inspect_image(path);
    CHECK(info.format == FileFormat::tiff);
    CHECK(info.width == 37);
    CHECK(info.height == 23);
    CHECK(info.channels == channels);
    CHECK(info.sample_format == format);

    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.width() == 37);
    REQUIRE(loaded.height() == 23);
    REQUIRE(loaded.channels() == channels);
    const double tolerance = tolerance_for(format);
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < original.sample_count(); ++i) {
        const double difference =
            std::abs(static_cast<double>(loaded.samples()[i]) - original.samples()[i]);
        if (format == SampleFormat::float32 ? loaded.samples()[i] != original.samples()[i]
                                            : difference > tolerance) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);
    CHECK(loaded.samples()[0] == 0.0F);
    CHECK(loaded.samples()[1] == 1.0F);

    // The file as libtiff sees it.
    TestTiff file(path, "r");
    TIFF* const tif = file.get();
    CHECK(TIFFIsBigTIFF(tif) == 0);
    CHECK(TIFFIsTiled(tif) == 0);
    CHECK(std::size_t{get_field<std::uint16_t>(tif, TIFFTAG_SAMPLESPERPIXEL)} == channels);
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_PHOTOMETRIC) ==
          (channels == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB));
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_PLANARCONFIG) == PLANARCONFIG_CONTIG);
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_COMPRESSION) == COMPRESSION_NONE);
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_ORIENTATION) == ORIENTATION_TOPLEFT);
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_BITSPERSAMPLE) == (format == SampleFormat::uint8 ? 8
                                                                   : format == SampleFormat::uint16
                                                                       ? 16
                                                                       : 32));
    CHECK(get_field<std::uint16_t>(tif, TIFFTAG_SAMPLEFORMAT) ==
          (format == SampleFormat::float32 ? SAMPLEFORMAT_IEEEFP : SAMPLEFORMAT_UINT));
    CHECK(TIFFNumberOfDirectories(tif) == 1);
    file.close();
}

TEST_CASE("TIFF integer formats clamp and round, float keeps everything", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_clamp");
    Image image(4, 1, 1);
    image.at(0, 0) = -0.25F;
    image.at(1, 0) = 1.5F;
    image.at(2, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(3, 0) = 0.5F;

    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, directory / "u16.tif", options);
    const Image u16 = starbench::load_image(directory / "u16.tif");
    CHECK(u16.at(0, 0) == 0.0F);
    CHECK(u16.at(1, 0) == 1.0F);
    CHECK(u16.at(2, 0) == 0.0F);
    CHECK(u16.at(3, 0) == static_cast<float>(32768.0 / 65535.0));

    starbench::save_image(image, directory / "f32.tiff");
    const Image f32 = starbench::load_image(directory / "f32.tiff");
    CHECK(f32.at(0, 0) == -0.25F);
    CHECK(f32.at(1, 0) == 1.5F);
    CHECK(std::isnan(f32.at(2, 0)));
}

TEST_CASE("TIFF writer splits large images into strips", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_strips");
    const auto path = directory / "wide.tif";
    const Image original = test_image(1500, 200, 3);
    starbench::save_image(original, path);

    TestTiff file(path, "r");
    const auto rows_per_strip = get_field<std::uint32_t>(file.get(), TIFFTAG_ROWSPERSTRIP);
    CHECK(rows_per_strip >= 1);
    CHECK(std::uint64_t{rows_per_strip} * 1500 * 3 * 4 <= 256 * 1024);
    CHECK(TIFFNumberOfStrips(file.get()) == (200 + rows_per_strip - 1) / rows_per_strip);
    file.close();

    const Image loaded = starbench::load_image(path);
    CHECK(std::equal(loaded.samples().begin(), loaded.samples().end(), original.samples().begin(),
                     original.samples().end()));
}

TEST_CASE("TIFF keeps the ICC profile and drops header keywords", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_metadata");
    const auto path = directory / "image.tif";
    Image image = test_image(5, 4, 3);
    for (std::size_t i = 0; i < 300; ++i) {
        image.metadata().icc_profile.push_back(static_cast<std::byte>(i * 7 % 256));
    }
    image.metadata().keywords = {{"OBJECT", std::string("M 31"), "target"},
                                 {"EXPTIME", 300.0, "seconds"}};
    starbench::save_image(image, path);

    const Image loaded = starbench::load_image(path);
    CHECK(loaded.metadata().icc_profile == image.metadata().icc_profile);
    CHECK(loaded.metadata().keywords.empty());
    const auto info = starbench::inspect_image(path);
    CHECK(info.metadata.icc_profile == image.metadata().icc_profile);
    CHECK(info.metadata.keywords.empty());

    // Without a profile, none is written.
    image.metadata().icc_profile.clear();
    starbench::save_image(image, path);
    CHECK(starbench::load_image(path).metadata().icc_profile.empty());
    TestTiff file(path, "r");
    std::uint32_t size = 0;
    void* data = nullptr;
    CHECK(TIFFGetField(file.get(), TIFFTAG_ICCPROFILE, &size, &data) == 0);
    file.close();
}

TEST_CASE("TIFF refuses to write images with 2 or more than 3 channels", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_channels");
    for (const std::size_t channels : {2U, 4U}) {
        CAPTURE(channels);
        const auto path = directory / "image.tif";
        try {
            starbench::save_image(Image(3, 2, channels), path);
            FAIL("save_image did not throw");
        } catch (const ImageIoError& error) {
            CHECK_THAT(error.what(), ContainsSubstring(std::to_string(channels) + " channels"));
            CHECK_THAT(error.what(), ContainsSubstring("image.tif"));
        }
        CHECK(starbench::test::directory_entries(directory).empty());
    }
}

TEST_CASE("TIFF file names with non-ASCII characters work", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_unicode");
    const auto subdirectory = directory / std::filesystem::path(u8"étoiles 星");
    std::filesystem::create_directories(subdirectory);
    const auto path = subdirectory / std::filesystem::path(u8"nébuleuse 星雲.tif");
    const Image image = test_image(4, 3, 3);
    starbench::save_image(image, path);
    CHECK(starbench::inspect_image(path).width == 4);
    CHECK(starbench::load_image(path).at(3, 2, 2) == image.at(3, 2, 2));
    CHECK(starbench::test::directory_entries(subdirectory).size() == 1);
}

TEST_CASE("FITS to TIFF to FITS keeps the pixels", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_fits_tiff_fits");
    for (const SampleFormat format : {SampleFormat::uint16, SampleFormat::float32}) {
        CAPTURE(starbench::sample_format_name(format));
        SaveOptions options;
        options.sample_format = format;
        Image image = test_image(31, 17, 3);
        image.metadata().keywords = {{"OBJECT", std::string("NGC 7000"), ""}};
        starbench::save_image(image, directory / "source.fits", options);

        const Image from_fits = starbench::load_image(directory / "source.fits");
        starbench::save_image(from_fits, directory / "middle.tif", options);
        const Image from_tiff = starbench::load_image(directory / "middle.tif");
        starbench::save_image(from_tiff, directory / "result.fits", options);
        const Image result = starbench::load_image(directory / "result.fits");

        CHECK(starbench::inspect_image(directory / "middle.tif").sample_format == format);
        REQUIRE(result.width() == from_fits.width());
        REQUIRE(result.height() == from_fits.height());
        REQUIRE(result.channels() == from_fits.channels());
        CHECK(std::equal(result.samples().begin(), result.samples().end(),
                         from_fits.samples().begin(), from_fits.samples().end()));
        // TIFF has no keywords, so the FITS keywords do not survive the trip.
        CHECK(from_tiff.metadata().keywords.empty());
    }
}

// --- Files written directly with libtiff ------------------------------------------------------

TEST_CASE("TIFF reads the variants written with libtiff", "[tiff]") {
    struct Variant {
        std::string name;
        StoredImage spec;
        std::size_t colour_channels;
        SampleFormat sample_format;
    };
    std::vector<Variant> variants;
    const auto add = [&](std::string name, const StoredImage& spec, std::size_t colour,
                         SampleFormat format) {
        variants.push_back({std::move(name), spec, colour, format});
    };
    {
        StoredImage s;
        add("8-bit mono", s, 1, SampleFormat::uint8);
        s.bits = 16;
        s.format = SAMPLEFORMAT_VOID;
        add("16-bit mono, SampleFormat undefined", s, 1, SampleFormat::uint16);
        s.format = SAMPLEFORMAT_UINT;
        s.bits = 32;
        add("32-bit mono", s, 1, SampleFormat::uint32);
        s.bits = 64;
        add("64-bit unsigned mono", s, 1, SampleFormat::uint64);
        s.format = SAMPLEFORMAT_INT;
        for (const std::uint16_t bits : std::array<std::uint16_t, 4>{8, 16, 32, 64}) {
            s.bits = bits;
            add("signed " + std::to_string(bits) + "-bit", s, 1,
                bits == 8    ? SampleFormat::int8
                : bits == 16 ? SampleFormat::int16
                : bits == 32 ? SampleFormat::int32
                             : SampleFormat::int64);
        }
        s.format = SAMPLEFORMAT_IEEEFP;
        s.bits = 64;
        add("Float64 mono", s, 1, SampleFormat::float64);
        s.bits = 32;
        add("Float32 mono", s, 1, SampleFormat::float32);
    }
    {
        StoredImage s;
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.bits = 16;
        s.planar = PLANARCONFIG_SEPARATE;
        add("separate planes, RGB u16", s, 3, SampleFormat::uint16);
        s.planar = PLANARCONFIG_CONTIG;
        s.width = 37;
        s.height = 23;
        s.bits = 8;
        s.tile_width = 16;
        s.tile_height = 16;
        add("tiles with partial edge tiles, RGB u8", s, 3, SampleFormat::uint8);
        s.orientation = ORIENTATION_BOTLEFT;
        add("tiles, bottom-left orientation", s, 3, SampleFormat::uint8);
        s.orientation = 0;
        s.samples = 4;
        s.extra_samples = {EXTRASAMPLE_UNASSALPHA};
        s.planar = PLANARCONFIG_SEPARATE;
        s.format = SAMPLEFORMAT_IEEEFP;
        s.bits = 32;
        add("tiles, separate planes, RGBA f32", s, 3, SampleFormat::float32);
    }
    {
        StoredImage s;
        s.samples = 4;
        s.photometric = PHOTOMETRIC_RGB;
        s.extra_samples = {EXTRASAMPLE_ASSOCALPHA};
        add("RGBA u8 with associated alpha", s, 3, SampleFormat::uint8);
        s.samples = 2;
        s.photometric = PHOTOMETRIC_MINISBLACK;
        s.bits = 16;
        s.extra_samples = {EXTRASAMPLE_UNASSALPHA};
        add("grey and alpha u16", s, 1, SampleFormat::uint16);
        s.samples = 5;
        s.photometric = PHOTOMETRIC_RGB;
        s.extra_samples = {EXTRASAMPLE_UNASSALPHA, EXTRASAMPLE_UNSPECIFIED};
        s.planar = PLANARCONFIG_SEPARATE;
        add("RGB with two extra samples in separate planes", s, 3, SampleFormat::uint16);
    }
    {
        StoredImage s;
        s.photometric = PHOTOMETRIC_MINISWHITE;
        add("MinIsWhite u8", s, 1, SampleFormat::uint8);
        s.bits = 16;
        s.compression = COMPRESSION_LZW;
        add("MinIsWhite u16 LZW", s, 1, SampleFormat::uint16);
        s.compression = COMPRESSION_NONE;
        s.format = SAMPLEFORMAT_IEEEFP;
        s.bits = 32;
        add("MinIsWhite f32", s, 1, SampleFormat::float32);
        s.bits = 64;
        add("MinIsWhite f64", s, 1, SampleFormat::float64);
    }
    {
        StoredImage s;
        s.bits = 16;
        for (std::uint16_t orientation = 1; orientation <= 8; ++orientation) {
            s.orientation = orientation;
            add("orientation " + std::to_string(orientation), s, 1, SampleFormat::uint16);
        }
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.tile_width = 16;
        s.tile_height = 16;
        s.width = 21;
        s.height = 35;
        s.orientation = ORIENTATION_RIGHTTOP;
        add("orientation 6, RGB tiles", s, 3, SampleFormat::uint16);
    }
    {
        StoredImage s;
        s.bits = 16;
        s.compression = COMPRESSION_LZW;
        s.predictor = PREDICTOR_HORIZONTAL;
        add("LZW with horizontal predictor, u16", s, 1, SampleFormat::uint16);
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.bits = 8;
        s.predictor = 0;
        s.compression = COMPRESSION_PACKBITS;
        add("PackBits RGB u8", s, 3, SampleFormat::uint8);
        if (deflate_built()) {
            s.compression = COMPRESSION_ADOBE_DEFLATE;
            s.format = SAMPLEFORMAT_IEEEFP;
            s.bits = 32;
            s.predictor = PREDICTOR_FLOATINGPOINT;
            add("Deflate with floating-point predictor, RGB f32", s, 3, SampleFormat::float32);
            s.predictor = 0;
            s.compression = COMPRESSION_DEFLATE;
            s.format = SAMPLEFORMAT_UINT;
            s.planar = PLANARCONFIG_SEPARATE;
            s.tile_width = 16;
            s.tile_height = 32;
            s.width = 40;
            s.height = 33;
            add("Deflate (old code), tiles, separate planes, RGB u32", s, 3, SampleFormat::uint32);
        }
    }
    {
        StoredImage s;
        s.mode = "w8";
        s.bits = 16;
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        add("BigTIFF RGB u16", s, 3, SampleFormat::uint16);
        s.tile_width = 16;
        s.tile_height = 16;
        s.compression = COMPRESSION_LZW;
        add("BigTIFF, tiles, LZW", s, 3, SampleFormat::uint16);
        s.mode = "wb";
        s.tile_width = 0;
        s.compression = COMPRESSION_NONE;
        add("big-endian RGB u16", s, 3, SampleFormat::uint16);
        s.samples = 1;
        s.photometric = PHOTOMETRIC_MINISBLACK;
        s.format = SAMPLEFORMAT_INT;
        s.bits = 32;
        add("big-endian i32", s, 1, SampleFormat::int32);
        s.format = SAMPLEFORMAT_IEEEFP;
        s.tile_width = 16;
        s.tile_height = 16;
        add("big-endian f32 tiles", s, 1, SampleFormat::float32);
        s.tile_width = 0;
        s.bits = 64;
        s.compression = COMPRESSION_LZW;
        add("big-endian f64 LZW", s, 1, SampleFormat::float64);
        s.mode = "w8b";
        s.compression = COMPRESSION_NONE;
        add("big-endian BigTIFF f64", s, 1, SampleFormat::float64);
    }
    {
        StoredImage s;
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.bits = 16;
        s.width = 300;
        s.height = 100;
        s.rows_per_strip = 100;
        add("one large uncompressed strip", s, 3, SampleFormat::uint16);
        s.rows_per_strip = 1000;
        add("RowsPerStrip larger than the image", s, 3, SampleFormat::uint16);
        s.rows_per_strip = 1;
        s.compression = COMPRESSION_LZW;
        add("one row per strip, LZW", s, 3, SampleFormat::uint16);
        s.planar = PLANARCONFIG_SEPARATE;
        s.rows_per_strip = 100;
        add("one strip per plane, LZW", s, 3, SampleFormat::uint16);
    }

    const auto directory = starbench::test::fresh_directory("tiff_variants");
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const Variant& variant = variants[i];
        CAPTURE(variant.name);
        const auto path = directory / ("variant_" + std::to_string(i) + ".tif");
        write_stored(path, variant.spec);
        check_reads_as_stored(path, variant.spec, variant.colour_channels, variant.sample_format);
        // Reading row by row or tile by tile through libtiff on one thread gives the same samples.
        CHECK(same_bits(
            starbench::load_image(path),
            starbench::detail::read_tiff_as(path, starbench::detail::TiffReading::sequential)));
        // Rows read from their offsets, for the uncompressed strips stored top down, equal the
        // rows of the whole image; every other file has no row access.
        const auto rows = starbench::detail::open_tiff_rows(path);
        const bool by_rows = variant.spec.tile_width == 0 &&
                             variant.spec.compression == COMPRESSION_NONE &&
                             variant.spec.orientation <= ORIENTATION_TOPLEFT &&
                             variant.spec.fill_order != FILLORDER_LSB2MSB;
        CHECK((rows != nullptr) == by_rows);
        if (rows != nullptr) {
            const Image whole = starbench::load_image(path);
            for (std::size_t first = 0; first < whole.height(); first += 2) {
                const std::size_t count = std::min<std::size_t>(2, whole.height() - first);
                std::vector<float> read(whole.channels() * count * whole.width());
                rows->read(first, count, read);
                std::size_t mismatches = 0;
                for (std::size_t c = 0; c < whole.channels(); ++c) {
                    for (std::size_t r = 0; r < count; ++r) {
                        for (std::size_t x = 0; x < whole.width(); ++x) {
                            const float expected = whole.at(x, first + r, c);
                            const float actual = read[(c * count + r) * whole.width() + x];
                            mismatches += std::bit_cast<std::uint32_t>(expected) ==
                                                  std::bit_cast<std::uint32_t>(actual)
                                              ? 0U
                                              : 1U;
                        }
                    }
                }
                CHECK(mismatches == 0);
            }
        }
    }
}

TEST_CASE("TIFF accepts highly compressed images", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_compressible");
    std::vector<std::uint16_t> compressions = {COMPRESSION_LZW, COMPRESSION_PACKBITS};
    if (deflate_built()) {
        compressions.push_back(COMPRESSION_ADOBE_DEFLATE);
    }
    for (const std::uint16_t compression : compressions) {
        CAPTURE(compression);
        StoredImage spec;
        spec.width = 2000;
        spec.height = 2000;
        spec.bits = 16;
        spec.rows_per_strip = 2000;
        spec.compression = compression;
        spec.zero = true;
        const auto path = directory / ("zero_" + std::to_string(compression) + ".tif");
        write_stored(path, spec);
        CAPTURE(std::filesystem::file_size(path));
        const Image image = starbench::load_image(path);
        CHECK(image.width() == 2000);
        CHECK(*std::max_element(image.samples().begin(), image.samples().end()) == 0.0F);
    }
}

TEST_CASE("TIFF images larger than one block of reading load as they were stored, in every way",
          "[tiff]") {
    // A whole image is read by several threads, a few MiB of stored samples each (see
    // TiffReading): uncompressed strips and tiles from their offsets in the file, compressed ones
    // decoded through a libtiff handle per thread. Each image here has several such blocks and
    // loads to the samples it was written with; every way of reading that applies to it gives the
    // same samples, bit for bit, as libtiff reading row by row or tile by tile on one thread.
    using starbench::detail::TiffReading;
    struct Variant {
        std::string name;
        StoredImage spec;
        std::size_t colour_channels;
        SampleFormat sample_format;
        TiffReading reading;
    };
    std::vector<Variant> variants;
    const auto add = [&](std::string name, const StoredImage& spec, std::size_t colour,
                         SampleFormat format, TiffReading reading) {
        variants.push_back({std::move(name), spec, colour, format, reading});
    };
    {
        StoredImage s;
        s.width = 1031;
        s.height = 1307;
        s.rows_per_strip = 37;
        s.format = SAMPLEFORMAT_IEEEFP;
        s.bits = 32;
        add("f32 strips, read straight into the image", s, 1, SampleFormat::float32,
            TiffReading::from_offsets);
        s.mode = "wb";
        add("big-endian f32 strips", s, 1, SampleFormat::float32, TiffReading::from_offsets);
        s.mode = "wl";
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.format = SAMPLEFORMAT_UINT;
        s.bits = 16;
        s.height = 700;
        s.orientation = ORIENTATION_RIGHTTOP;
        add("RGB u16 strips, orientation 6", s, 3, SampleFormat::uint16, TiffReading::from_offsets);
    }
    {
        StoredImage s;
        s.mode = "w8b";
        s.width = 515;
        s.height = 1307;
        s.samples = 4;
        s.photometric = PHOTOMETRIC_RGB;
        s.extra_samples = {EXTRASAMPLE_UNASSALPHA};
        s.planar = PLANARCONFIG_SEPARATE;
        s.format = SAMPLEFORMAT_INT;
        s.bits = 32;
        s.tile_width = 64;
        s.tile_height = 48;
        s.orientation = ORIENTATION_BOTRIGHT;
        add("big-endian BigTIFF, tiles, separate planes, RGBA i32, orientation 3", s, 3,
            SampleFormat::int32, TiffReading::from_offsets);
    }
    {
        StoredImage s;
        s.width = 2111;
        s.height = 2053;
        s.rows_per_strip = 2053;
        s.photometric = PHOTOMETRIC_MINISWHITE;
        add("MinIsWhite u8, one strip holding the whole image", s, 1, SampleFormat::uint8,
            TiffReading::from_offsets);
    }
    {
        StoredImage s;
        s.width = 800;
        s.height = 700;
        s.format = SAMPLEFORMAT_IEEEFP;
        s.bits = 64;
        s.tile_width = 768;
        s.tile_height = 768;
        add("f64 tiles larger than a block", s, 1, SampleFormat::float64,
            TiffReading::from_offsets);
    }
    {
        StoredImage s;
        s.width = 1031;
        s.height = 1307;
        s.samples = 3;
        s.photometric = PHOTOMETRIC_RGB;
        s.bits = 16;
        s.rows_per_strip = 16;
        s.compression = COMPRESSION_LZW;
        s.predictor = PREDICTOR_HORIZONTAL;
        add("LZW with horizontal predictor, RGB u16 strips", s, 3, SampleFormat::uint16,
            TiffReading::decoded_in_parallel);
        if (deflate_built()) {
            s.height = 700;
            s.compression = COMPRESSION_ADOBE_DEFLATE;
            s.predictor = PREDICTOR_FLOATINGPOINT;
            s.format = SAMPLEFORMAT_IEEEFP;
            s.bits = 32;
            s.planar = PLANARCONFIG_SEPARATE;
            s.tile_width = 128;
            s.tile_height = 128;
            s.orientation = ORIENTATION_LEFTBOT;
            add("Deflate with floating-point predictor, tiles, separate planes, orientation 8", s,
                3, SampleFormat::float32, TiffReading::decoded_in_parallel);
        }
    }
    {
        StoredImage s;
        s.mode = "wb";
        s.width = 2111;
        s.height = 2053;
        s.rows_per_strip = 64;
        s.compression = COMPRESSION_PACKBITS;
        add("big-endian PackBits u8", s, 1, SampleFormat::uint8, TiffReading::decoded_in_parallel);
        s.mode = "wl";
        s.compression = COMPRESSION_NONE;
        s.width = 1031;
        s.height = 2100;
        s.rows_per_strip = 100;
        s.bits = 16;
        s.fill_order = FILLORDER_LSB2MSB;
        add("uncompressed u16 with FillOrder 2", s, 1, SampleFormat::uint16,
            TiffReading::decoded_in_parallel);
    }
    {
        // One compressed strip of 8 MiB: several threads would each hold such a strip, more than
        // the share of the image's memory decoding may take.
        StoredImage s;
        s.width = 2048;
        s.height = 2048;
        s.rows_per_strip = 2048;
        s.bits = 16;
        s.compression = COMPRESSION_LZW;
        add("LZW, one strip holding the whole image", s, 1, SampleFormat::uint16,
            TiffReading::sequential);
    }

    const auto directory = starbench::test::fresh_directory("tiff_blocks");
    for (std::size_t i = 0; i < variants.size(); ++i) {
        const Variant& variant = variants[i];
        CAPTURE(variant.name);
        const auto path = directory / ("blocks_" + std::to_string(i) + ".tif");
        write_stored(path, variant.spec);
        CHECK(starbench::detail::tiff_reading(path) == variant.reading);
        check_reads_as_stored(path, variant.spec, variant.colour_channels, variant.sample_format);

        const Image loaded = starbench::load_image(path);
        CHECK(same_bits(loaded, starbench::detail::read_tiff_as(path, TiffReading::sequential)));
        CHECK(same_bits(loaded,
                        starbench::detail::read_tiff_as(path, TiffReading::decoded_in_parallel)));
        if (variant.reading == TiffReading::from_offsets) {
            CHECK(same_bits(loaded,
                            starbench::detail::read_tiff_as(path, TiffReading::from_offsets)));
        } else {
            CHECK_THROWS_AS(starbench::detail::read_tiff_as(path, TiffReading::from_offsets),
                            std::invalid_argument);
        }
        std::filesystem::remove(path);
    }
}

TEST_CASE("this build decodes LZW, PackBits and Deflate", "[tiff]") {
    CHECK(TIFFIsCODECConfigured(COMPRESSION_LZW) != 0);
    CHECK(TIFFIsCODECConfigured(COMPRESSION_PACKBITS) != 0);
    CHECK(deflate_built());
}

// --- Unsupported and malformed files ----------------------------------------------------------

TEST_CASE("TIFF reports unsupported content", "[tiff]") {
    struct Case {
        std::string name;
        StoredImage spec;
        std::string message;
    };
    std::vector<Case> cases;
    {
        StoredImage s;
        s.photometric = PHOTOMETRIC_PALETTE;
        cases.push_back({"palette", s, "palette colour (3) is not supported"});
        s.photometric = PHOTOMETRIC_SEPARATED;
        s.samples = 4;
        cases.push_back({"CMYK", s, "separated (CMYK) (5) is not supported"});
        s.photometric = PHOTOMETRIC_YCBCR;
        s.samples = 3;
        cases.push_back({"YCbCr", s, "YCbCr (6) is not supported"});
        s.photometric = PHOTOMETRIC_CIELAB;
        cases.push_back({"CIE L*a*b*", s, "CIE L*a*b* (8) is not supported"});
    }
    {
        StoredImage s;
        s.bits = 1;
        cases.push_back({"bilevel", s, "1-bit unsigned integer samples are not supported"});
        s.bits = 4;
        cases.push_back({"4-bit", s, "4-bit unsigned integer samples are not supported"});
        s.bits = 12;
        cases.push_back({"12-bit", s, "12-bit unsigned integer samples are not supported"});
        s.bits = 16;
        s.format = SAMPLEFORMAT_IEEEFP;
        cases.push_back({"half float", s, "16-bit floating-point samples are not supported"});
        s.bits = 24;
        cases.push_back({"24-bit float", s, "24-bit floating-point samples are not supported"});
        s.bits = 32;
        s.format = SAMPLEFORMAT_COMPLEXINT;
        cases.push_back({"complex", s, "complex-valued samples"});
        s.format = SAMPLEFORMAT_INT;
        s.bits = 16;
        s.photometric = PHOTOMETRIC_MINISWHITE;
        cases.push_back({"signed MinIsWhite", s, "MinIsWhite images with signed integer"});
    }
    {
        StoredImage s;
        s.photometric = PHOTOMETRIC_RGB;
        s.samples = 2;
        cases.push_back({"RGB with two samples", s, "too few"});
    }

    const auto directory = starbench::test::fresh_directory("tiff_unsupported");
    for (std::size_t i = 0; i < cases.size(); ++i) {
        CAPTURE(cases[i].name);
        const auto path = directory / ("case_" + std::to_string(i) + ".tif");
        write_stored(path, cases[i].spec);
        require_load_error(path, cases[i].message);
    }
}

TEST_CASE("TIFF names compressions this build cannot decode", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_compression");
    const auto source = directory / "source.tif";
    StoredImage spec;
    write_stored(source, spec);
    const auto patched = [&](std::uint16_t tag, std::uint16_t value) {
        ClassicTiff tiff = read_classic(source);
        tiff.set_short(tag, value);
        const auto path =
            directory / ("patched_" + std::to_string(tag) + "_" + std::to_string(value) + ".tif");
        starbench::test::write_file(path, tiff.bytes);
        return path;
    };
    require_load_error(patched(TIFFTAG_COMPRESSION, 65000),
                       "the unknown compression 65000 is not supported by this build");
    if (TIFFIsCODECConfigured(COMPRESSION_JPEG) == 0) {
        require_load_error(patched(TIFFTAG_COMPRESSION, COMPRESSION_JPEG),
                           "compression JPEG (7) is not supported by this build");
    }
    spec.orientation = ORIENTATION_TOPLEFT;
    write_stored(source, spec);
    // libtiff refuses the value itself.
    require_load_error(patched(TIFFTAG_ORIENTATION, 9), "Orientation");
}

TEST_CASE("TIFF rejects malformed files with ImageIoError", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_malformed");
    SECTION("signature only") {
        const auto path = directory / "header.tif";
        starbench::test::write_file(path, std::string("II\x2A\0", 4));
        require_load_error(path, "cannot read the TIFF file");
    }
    SECTION("directory offset outside the file") {
        const auto path = directory / "offset.tif";
        starbench::test::write_file(path, std::string("MM\0\x2A\x7F\0\0\0", 8));
        require_load_error(path, "cannot read the TIFF file");
    }
    SECTION("strip beyond the end of the file") {
        const auto path = directory / "strip.tif";
        starbench::test::write_file(path, hand_built_tiff(4, 4, COMPRESSION_LZW, 4000, 16));
        require_load_error(path, "beyond the end of the file");
    }
    SECTION("uncompressed strip cut short") {
        // Three strips of 2, 2 and 1 rows of 7 bytes; the last one declared a byte short.
        StoredImage spec;
        write_stored(directory / "valid.tif", spec);
        ClassicTiff tiff = read_classic(directory / "valid.tif");
        tiff.set_array_element(TIFFTAG_STRIPBYTECOUNTS, 2, 6);
        const auto path = directory / "short.tif";
        starbench::test::write_file(path, tiff.bytes);
        require_load_error(path, "truncated or damaged: strip 2 holds 6 bytes instead of 7");
    }
    SECTION("single uncompressed strip cut short") {
        const auto path = directory / "single.tif";
        starbench::test::write_file(path, hand_built_tiff(4, 4, COMPRESSION_NONE, 60, 60));
        require_load_error(path, "truncated or damaged: strip 0");
    }
}

TEST_CASE("a small TIFF file declaring a huge image is refused before allocating", "[tiff]") {
    // 1,000,000 x 1,000,000 32-bit samples (4 TB as float) in a file of about 150 bytes.
    // Allocating the image would fail with "not enough memory"; the file must be refused first.
    const auto directory = starbench::test::fresh_directory("tiff_huge");
    const std::uint32_t size = 1000000;
    for (const std::uint16_t compression :
         std::array<std::uint16_t, 3>{COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_PACKBITS}) {
        CAPTURE(compression);
        const auto path = directory / ("huge_" + std::to_string(compression) + ".tif");
        starbench::test::write_file(path, hand_built_tiff(size, size, compression, 16, 16));
        for (const bool inspect : {false, true}) {
            const std::string message = error_message(path, inspect);
            CAPTURE(message);
            CHECK(message.find("memory") == std::string::npos);
            CHECK((message.find("damaged") != std::string::npos ||
                   message.find("too large") != std::string::npos));
        }
    }
}

TEST_CASE("TIFF survives damaged copies of valid files", "[tiff]") {
    const auto directory = starbench::test::fresh_directory("tiff_damaged");

    // An engine-written file with an ICC profile, and a tiled LZW file written with libtiff.
    Image image = test_image(9, 7, 3);
    image.metadata().icc_profile.assign(64, std::byte{0x42});
    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, directory / "engine.tif", options);
    StoredImage tiled;
    tiled.width = 20;
    tiled.height = 19;
    tiled.samples = 3;
    tiled.photometric = PHOTOMETRIC_RGB;
    tiled.bits = 16;
    tiled.tile_width = 16;
    tiled.tile_height = 16;
    tiled.compression = COMPRESSION_LZW;
    tiled.predictor = PREDICTOR_HORIZONTAL;
    write_stored(directory / "tiled.tif", tiled);

    const auto path = directory / "damaged.tif";
    const auto load_or_error = [&] {
        try {
            static_cast<void>(starbench::inspect_image(path));
            static_cast<void>(starbench::load_image(path));
        } catch (const ImageIoError&) {
            // Expected for most damaged files; any other exception fails the test.
        }
    };

    std::mt19937 generator(1234);
    for (const char* name : {"engine.tif", "tiled.tif"}) {
        CAPTURE(name);
        const ClassicTiff valid = read_classic(directory / name);
        // Every truncation length.
        for (std::size_t size = 0; size < valid.bytes.size(); ++size) {
            starbench::test::write_file(path, std::string_view(valid.bytes).substr(0, size));
            CAPTURE(size);
            CHECK_NOTHROW(load_or_error());
        }
        // Random changes in the header and from the directory to the end of the file, where
        // libtiff writes the directory and the tag values that do not fit into it.
        const std::size_t directory_offset = valid.directory_offset();
        REQUIRE(directory_offset < valid.bytes.size());
        std::uniform_int_distribution<std::size_t> header_position(0, 7);
        std::uniform_int_distribution<std::size_t> directory_position(directory_offset,
                                                                      valid.bytes.size() - 1);
        std::uniform_int_distribution<std::size_t> any_position(0, valid.bytes.size() - 1);
        std::uniform_int_distribution<int> random_byte(0, 255);
        std::uniform_int_distribution<int> region(0, 9);
        for (int round = 0; round < 400; ++round) {
            std::string damaged = valid.bytes;
            for (int change = 0; change < 3; ++change) {
                const int where = region(generator);
                const std::size_t position = where == 0  ? header_position(generator)
                                             : where < 8 ? directory_position(generator)
                                                         : any_position(generator);
                damaged[position] = static_cast<char>(random_byte(generator));
            }
            starbench::test::write_file(path, damaged);
            CAPTURE(round);
            CHECK_NOTHROW(load_or_error());
        }
    }
}
