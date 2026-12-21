// SPDX-License-Identifier: GPL-3.0-or-later

// FITS reading and writing. Files read here are either written by the engine (round trips) or
// built by hand, record by record and byte by byte, from the FITS Standard 4.0 (FitsBuilder).

#include "test_support.h"

#include <starbench/image.h>
#include <starbench/image_io.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <limits>
#include <random>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using starbench::FileFormat;
using starbench::HeaderKeyword;
using starbench::HeaderValue;
using starbench::Image;
using starbench::ImageIoError;
using starbench::LoadOptions;
using starbench::RowOrder;
using starbench::SampleFormat;
using starbench::SaveOptions;
using starbench::test::FitsBuilder;

namespace {

const HeaderKeyword* find_keyword(const Image& image, const std::string& name) {
    for (const auto& keyword : image.metadata().keywords) {
        if (keyword.name == name) {
            return &keyword;
        }
    }
    return nullptr;
}

Image test_image(std::size_t width, std::size_t height, std::size_t channels) {
    Image image(width, height, channels);
    std::mt19937 generator(12345);
    std::uniform_real_distribution<float> distribution(0.0F, 1.0F);
    for (float& sample : image.samples()) {
        sample = distribution(generator);
    }
    // Exact end points and a few values near them.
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

// A primary header for a simple image, as in Table 9 of the Standard.
FitsBuilder& primary_header(FitsBuilder& fits, int bitpix, std::vector<int> axes) {
    fits.record("SIMPLE  =                    T / file does conform to FITS standard");
    std::string bitpix_text = std::to_string(bitpix);
    fits.record("BITPIX  = " + std::string(20 - bitpix_text.size(), ' ') + bitpix_text);
    fits.record("NAXIS   =                    " + std::to_string(axes.size()));
    for (std::size_t i = 0; i < axes.size(); ++i) {
        std::string name = "NAXIS" + std::to_string(i + 1);
        name.resize(8, ' ');
        const std::string value = std::to_string(axes[i]);
        fits.record(name + "= " + std::string(20 - value.size(), ' ') + value);
    }
    return fits;
}

std::filesystem::path write_hand_built(const std::filesystem::path& directory,
                                       const FitsBuilder& fits) {
    const auto path = directory / "hand_built.fits";
    fits.write(path);
    return path;
}

// The time in UTC as the FITS writer writes DATE (Standard 4.4.2.1): YYYY-MM-DDThh:mm:ss. Such
// texts sort as their times do.
std::string utc_text(std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
#ifdef _WIN32
    gmtime_s(&parts, &seconds);
#else
    gmtime_r(&seconds, &parts);
#endif
    std::array<char, 32> text{};
    const std::size_t length = std::strftime(text.data(), text.size(), "%Y-%m-%dT%H:%M:%S", &parts);
    return std::string(text.data(), length);
}

// The value of the DATE record of a file's first header block; empty without one.
std::string written_date(const std::filesystem::path& path) {
    const std::string bytes = starbench::test::read_file(path);
    for (std::size_t start = 0; start + 80 <= std::min<std::size_t>(bytes.size(), 2880);
         start += 80) {
        const std::string record = bytes.substr(start, 80);
        if (record.starts_with("DATE    = '")) {
            return record.substr(11, record.find('\'', 11) - 11);
        }
    }
    return {};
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

} // namespace

// --- Round trips ------------------------------------------------------------------------------

TEST_CASE("FITS round trip for every sample format", "[fits]") {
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
        "fits_round_trip_" + std::string(starbench::sample_format_name(format)) + "_" +
        std::to_string(channels));
    const auto path = directory / "image.fits";

    const Image original = test_image(37, 23, channels);
    SaveOptions options;
    options.sample_format = format;
    starbench::save_image(original, path, options);

    // Whole 2880-byte blocks (Standard 3.1).
    CHECK(std::filesystem::file_size(path) % 2880 == 0);

    const auto info = starbench::inspect_image(path);
    CHECK(info.format == FileFormat::fits);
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
    // The end points are exact in every format.
    CHECK(loaded.samples()[0] == 0.0F);
    CHECK(loaded.samples()[1] == 1.0F);
    CHECK(find_keyword(loaded, "ROWORDER") == nullptr);
}

TEST_CASE("FITS images larger than one chunk of reading load as they were saved", "[fits]") {
    // A whole image is read by several threads, a chunk of samples each: the image here has
    // several chunks, with a last one that is shorter.
    const auto directory = starbench::test::fresh_directory("fits_chunks");
    const Image original = starbench::test::varied_image(1031, 1307, 3, 5);
    const auto bits = [](float value) { return std::bit_cast<std::uint32_t>(value); };
    const auto path = directory / "image.fits";

    SaveOptions options;
    options.sample_format = SampleFormat::float32;
    starbench::save_image(original, path, options);
    const Image loaded = starbench::load_image(path);
    REQUIRE(loaded.samples().size() == original.samples().size());
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < original.samples().size(); ++i) {
        mismatches += bits(loaded.samples()[i]) != bits(original.samples()[i]) ? 1U : 0U;
    }
    CHECK(mismatches == 0);

    // Integers pass through the conversion of each chunk.
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(original, path, options);
    const Image integers = starbench::load_image(path);
    REQUIRE(integers.samples().size() == original.samples().size());
    double worst = 0.0;
    for (std::size_t i = 0; i < original.samples().size(); ++i) {
        const double wanted = std::clamp(static_cast<double>(original.samples()[i]), 0.0, 1.0);
        worst = std::max(worst, std::abs(static_cast<double>(integers.samples()[i]) - wanted));
    }
    CHECK(worst <= tolerance_for(SampleFormat::uint16));
}

TEST_CASE("FITS integer formats clamp and round, float keeps everything", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_clamp");
    Image image(4, 1, 1);
    image.at(0, 0) = -0.25F;
    image.at(1, 0) = 1.5F;
    image.at(2, 0) = std::numeric_limits<float>::quiet_NaN();
    image.at(3, 0) = 0.5F;

    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, directory / "u16.fits", options);
    const Image u16 = starbench::load_image(directory / "u16.fits");
    CHECK(u16.at(0, 0) == 0.0F);
    CHECK(u16.at(1, 0) == 1.0F);
    CHECK(u16.at(2, 0) == 0.0F);
    // 0.5 * 65535 = 32767.5 rounds to 32768.
    CHECK(u16.at(3, 0) == static_cast<float>(32768.0 / 65535.0));

    starbench::save_image(image, directory / "f32.fits");
    const Image f32 = starbench::load_image(directory / "f32.fits");
    CHECK(f32.at(0, 0) == -0.25F);
    CHECK(f32.at(1, 0) == 1.5F);
    CHECK(std::isnan(f32.at(2, 0)));
}

TEST_CASE("FITS metadata round trip", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_metadata");
    const auto path = directory / "image.fits";

    std::string long_text;
    for (int i = 0; i < 12; ++i) {
        long_text += "part " + std::to_string(i) + " with 'quotes' & ampersands; ";
    }
    long_text += "end";
    std::string long_comment;
    for (int i = 0; i < 20; ++i) {
        long_comment += "comment word " + std::to_string(i) + " ";
    }
    long_comment += "last";

    const std::vector<HeaderKeyword> keywords{
        {"OBJECT", std::string("M 42"), "target name"},
        {"COMMENT", {}, "first comment"},
        {"EXPTIME", 300.0, "[s] exposure time"},
        {"HISTORY", {}, "first history entry"},
        {"GAIN", std::int64_t{-120}, ""},
        {"BIGINT", std::numeric_limits<std::int64_t>::max(), "largest integer"},
        {"SMALLINT", std::numeric_limits<std::int64_t>::min(), ""},
        {"COMMENT", {}, "second comment, after a history entry"},
        {"FLIPPED", false, "logical"},
        {"COOLED", true, ""},
        {"PIXSIZE", 3.76, ""},
        {"TINY", 1.0e-300, ""},
        {"HUGE", -2.5e20, ""},
        {"THIRD", 1.0 / 3.0, "needs 17 digits"},
        {"WHOLE", 3.0, "a real number without fraction"},
        {"UNDEF", {}, "undefined value"},
        {"QUOTE", std::string("O'HARA"), ""},
        {"EMPTY", std::string(""), ""},
        {"LONGSTR", long_text, "comment of a long string"},
        {"", {}, "text under a blank keyword name"},
        {"HISTORY", {}, "second history entry"},
        {"AMPEND", std::string("ends with &"), ""},
        {"AFTER", std::int64_t{1}, "keyword after a string ending with &"},
        {"NOTE", std::string("short value"), long_comment},
        {"NOVALUE", std::string(""), long_comment},
        {"LONGER", long_text + "&", long_comment},
        {"EXACT", std::string(67, 'x'), ""},
        {"EXACT2", std::string(68, 'y'), ""},
    };
    Image image(3, 2, 1);
    image.metadata().keywords = keywords;
    starbench::save_image(image, path);

    const Image loaded = starbench::load_image(path);
    const auto& result = loaded.metadata().keywords;
    REQUIRE(result.size() == keywords.size());
    for (std::size_t i = 0; i < keywords.size(); ++i) {
        CAPTURE(i, keywords[i].name);
        CHECK(result[i] == keywords[i]);
    }

    const auto info = starbench::inspect_image(path);
    CHECK(info.metadata.keywords == keywords);
}

TEST_CASE("FITS writer sanitises keywords", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_sanitise");
    const auto path = directory / "image.fits";
    Image image(2, 2, 1);
    image.metadata().keywords = {
        {"exptime", 60.0, ""},                                  // upper-cased
        {"BAD KEY", std::int64_t{1}, ""},                       // space: skipped
        {"TOOLONGNAME", std::int64_t{2}, ""},                   // more than 8 characters: skipped
        {"BAD.KEY", std::int64_t{3}, ""},                       // invalid character: skipped
        {"BITPIX", std::int64_t{64}, ""},                       // structural: skipped
        {"NAXIS1", std::int64_t{99}, ""},                       // structural: skipped
        {"BZERO", 5.0, ""},                                     // structural: skipped
        {"END", {}, ""},                                        // structural: skipped
        {"DATE", std::string("2001-02-03T04:05:06"), ""},       // the writer's own: skipped
        {"TEXT", std::string("caf\xc3\xa9\ttab"), "\x01"},      // non-ASCII text replaced
        {"NAN", std::numeric_limits<double>::quiet_NaN(), "x"}, // NaN: undefined value
        {"COMMENT", {}, std::string(100, 'c')},                 // split into two records
        {"OBJECT", std::string(100, 'o'), "reserved"},          // not continued: truncated
    };
    starbench::save_image(image, path);

    const Image loaded = starbench::load_image(path);
    const std::vector<HeaderKeyword> expected{
        {"EXPTIME", 60.0, ""},
        {"TEXT", std::string("caf???tab"), "?"},
        {"NAN", {}, "x"},
        {"COMMENT", {}, std::string(72, 'c')},
        {"COMMENT", {}, std::string(28, 'c')},
        {"OBJECT", std::string(68, 'o'), ""},
    };
    CHECK(loaded.metadata().keywords == expected);
    const auto bytes = starbench::test::read_file(path);
    CHECK(bytes.find("BITPIX  =                  -32") == 80);
}

TEST_CASE("FITS writer produces the records of the Standard", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_records");
    const auto path = directory / "image.fits";
    Image image(5, 4, 3);
    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, path, options);
    const std::string bytes = starbench::test::read_file(path);
    REQUIRE(bytes.size() == 2880 * 2);
    const auto record = [&](std::size_t index) { return bytes.substr(index * 80, 80); };
    CHECK(record(0).starts_with("SIMPLE  =                    T"));
    CHECK(record(1).starts_with("BITPIX  =                   16"));
    CHECK(record(2).starts_with("NAXIS   =                    3"));
    CHECK(record(3).starts_with("NAXIS1  =                    5"));
    CHECK(record(4).starts_with("NAXIS2  =                    4"));
    CHECK(record(5).starts_with("NAXIS3  =                    3"));
    CHECK(record(6).starts_with("BZERO   =                32768"));
    CHECK(record(7).starts_with("BSCALE  =                    1"));
    CHECK(record(8).starts_with("ROWORDER= 'TOP-DOWN'"));
    CHECK(record(9).starts_with("DATE    = '"));
    CHECK(record(9).substr(30) == "' / UTC time this file was written" + std::string(16, ' '));
    CHECK(record(10) == "END" + std::string(77, ' '));
    // Data: 5 * 4 * 3 zero samples stored as -32768, then zero fill.
    CHECK(bytes.substr(2880, 2) == std::string("\x80\x00", 2));
    CHECK(bytes.substr(2880 + 120) == std::string(2880 - 120, '\0'));
}

// DATE (Standard 4.4.2.1) is the time the file was written, so the writer sets it with every
// save and no reader keeps it; DATE-OBS and the other times of the exposure are the image's.
TEST_CASE("FITS files say when they were written, and the image keeps its own times", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_date");
    const auto path = directory / "image.fits";
    const std::vector<HeaderKeyword> keywords{
        {"DATE-OBS", std::string("2026-11-07T21:14:03.250"), "start of the exposure"},
        {"DATE-END", std::string("2026-11-07T21:19:03.250"), ""},
        {"EXPTIME", 300.0, ""},
    };

    SECTION("the writer sets DATE to the time of the save, in UTC") {
        Image image(3, 2, 1);
        image.metadata().keywords = keywords;
        // A DATE the image holds, as a header put together by hand could: not written.
        image.metadata().keywords.push_back({"DATE", std::string("2001-02-03T04:05:06"), ""});
        const std::string before = utc_text(std::chrono::system_clock::now());
        starbench::save_image(image, path);
        const std::string after = utc_text(std::chrono::system_clock::now());

        const std::string date = written_date(path);
        REQUIRE(date.size() == 19);
        CHECK(date[10] == 'T');
        CHECK(before <= date);
        CHECK(date <= after);
        const std::string bytes = starbench::test::read_file(path);
        CHECK(bytes.find("2001-02-03") == std::string::npos);
        // Once, and where the keywords of the image start.
        CHECK(bytes.find("DATE    =") == bytes.rfind("DATE    ="));
        CHECK(bytes.find("DATE    =") < bytes.find("DATE-OBS="));

        const Image loaded = starbench::load_image(path);
        CHECK(loaded.metadata().keywords == keywords);
        CHECK(starbench::inspect_image(path).metadata.keywords == keywords);
        // The description of the file gives the time, with and without its pixels.
        CHECK(starbench::inspect_image(path).written == date);
        CHECK(starbench::inspect_image_header(path).written == date);
    }

    SECTION("the DATE of a file that is read does not travel into the files made from it") {
        FitsBuilder fits;
        primary_header(fits, -32, {2, 2})
            .record("DATE    = '2019-08-17T02:30:00' / file creation of the camera program")
            .record("DATE-OBS= '2019-08-17T02:25:00' / start of the exposure")
            .end_header();
        for (int i = 0; i < 4; ++i) {
            fits.f32(0.25F);
        }
        fits.end_data();
        const auto source = write_hand_built(directory, fits);
        const std::vector<HeaderKeyword> kept{
            {"DATE-OBS", std::string("2019-08-17T02:25:00"), "start of the exposure"}};
        const Image loaded = starbench::load_image(source);
        CHECK(loaded.metadata().keywords == kept);
        CHECK(starbench::inspect_image(source).metadata.keywords == kept);
        CHECK(starbench::inspect_image(source).written == "2019-08-17T02:30:00");

        const std::string before = utc_text(std::chrono::system_clock::now());
        starbench::save_image(loaded, path);
        CHECK(written_date(path) >= before);
        const std::string bytes = starbench::test::read_file(path);
        CHECK(bytes.find("2019-08-17T02:30:00") == std::string::npos);
        CHECK(bytes.find("DATE-OBS= '2019-08-17T02:25:00'") != std::string::npos);
        CHECK(starbench::inspect_image(path).written == written_date(path));
    }

    SECTION("a file that does not say when it was written, or says it as no text") {
        for (const char* record : {"OBJECT  = 'M 42'", "DATE    =                 2019"}) {
            CAPTURE(record);
            FitsBuilder fits;
            primary_header(fits, -32, {2, 2}).record(record).end_header();
            for (int i = 0; i < 4; ++i) {
                fits.f32(0.25F);
            }
            fits.end_data();
            const auto source = write_hand_built(directory, fits);
            CHECK(starbench::inspect_image(source).written.empty());
            CHECK(find_keyword(starbench::load_image(source), "DATE") == nullptr);
        }
    }
}

// --- Hand-built files -------------------------------------------------------------------------

TEST_CASE("FITS reads 16-bit unsigned data stored with BZERO = 32768", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_u16");
    FitsBuilder fits;
    primary_header(fits, 16, {3, 2})
        .record("BZERO   =                32768 / offset for unsigned integers")
        .record("BSCALE  =                  1.0")
        .end_header();
    const std::vector<int> values{0, 1, 32768, 65535, 1000, 40000};
    for (const int value : values) {
        fits.i16(static_cast<std::int16_t>(value - 32768));
    }
    fits.end_data();
    const auto path = write_hand_built(directory, fits);

    CHECK(starbench::inspect_image(path).sample_format == SampleFormat::uint16);
    const Image image = starbench::load_image(path);
    REQUIRE(image.width() == 3);
    REQUIRE(image.height() == 2);
    REQUIRE(image.channels() == 1);
    for (std::size_t i = 0; i < values.size(); ++i) {
        CHECK_THAT(image.samples()[i], WithinAbs(values[i] / 65535.0, 1e-7));
    }
    CHECK(image.metadata().keywords.empty());
}

TEST_CASE("FITS reads 64-bit floating-point RGB data as it is", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_f64");
    FitsBuilder fits;
    primary_header(fits, -64, {2, 1, 3}).end_header();
    const std::vector<double> values{0.25, -1.5, 2.0, 1e-3, 123456.0, 0.0};
    for (const double value : values) {
        fits.f64(value);
    }
    fits.f64(std::numeric_limits<double>::quiet_NaN());
    fits.end_data();
    // One value too many on purpose: data beyond the declared size are ignored.
    const auto path = write_hand_built(directory, fits);

    CHECK(starbench::inspect_image(path).sample_format == SampleFormat::float64);
    const Image image = starbench::load_image(path);
    REQUIRE(image.channels() == 3);
    for (std::size_t i = 0; i < values.size(); ++i) {
        CHECK(image.samples()[i] == static_cast<float>(values[i]));
    }
    CHECK(image.at(1, 0, 0) == -1.5F);
    CHECK(image.at(0, 0, 2) == 123456.0F);
}

TEST_CASE("FITS honours ROWORDER and the default row order", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_row_order");
    const auto build = [&](const std::string& row_order_record) {
        FitsBuilder fits;
        primary_header(fits, 8, {2, 3});
        if (!row_order_record.empty()) {
            fits.record(row_order_record);
        }
        fits.end_header();
        // Rows as stored: first row 10 11, second 20 21, third 30 31.
        for (const int value : {10, 11, 20, 21, 30, 31}) {
            fits.u8(static_cast<std::uint8_t>(value));
        }
        fits.end_data();
        return write_hand_built(directory, fits);
    };
    const auto top_row = [](const Image& image) {
        return std::pair{std::lround(image.at(0, 0) * 255.0F),
                         std::lround(image.at(1, 0) * 255.0F)};
    };
    LoadOptions bottom_up;
    bottom_up.default_row_order = RowOrder::bottom_up;

    SECTION("BOTTOM-UP") {
        const auto path = build("ROWORDER= 'BOTTOM-UP'          / last row stored first");
        CHECK(top_row(starbench::load_image(path)) == std::pair{30L, 31L});
        CHECK(top_row(starbench::load_image(path, bottom_up)) == std::pair{30L, 31L});
        const Image image = starbench::load_image(path);
        CHECK(std::lround(image.at(0, 2) * 255.0F) == 10L);
        CHECK(find_keyword(image, "ROWORDER") == nullptr);
    }
    SECTION("TOP-DOWN") {
        const auto path = build("ROWORDER= 'TOP-DOWN'");
        CHECK(top_row(starbench::load_image(path)) == std::pair{10L, 11L});
        CHECK(top_row(starbench::load_image(path, bottom_up)) == std::pair{10L, 11L});
    }
    SECTION("absent") {
        const auto path = build("");
        CHECK(top_row(starbench::load_image(path)) == std::pair{10L, 11L});
        CHECK(top_row(starbench::load_image(path, bottom_up)) == std::pair{30L, 31L});
    }
}

TEST_CASE("FITS skips extensions to the first IMAGE extension", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_extension");
    FitsBuilder fits;
    // Primary HDU without data.
    fits.record("SIMPLE  =                    T")
        .record("BITPIX  =                    8")
        .record("NAXIS   =                    0")
        .record("EXTEND  =                    T")
        .record("TELESCOP= 'primary'")
        .end_header();
    // A binary table with a heap (Eq. 2: 8 * 1 * (5 + 10 * 3) bits), skipped by its size.
    fits.record("XTENSION= 'BINTABLE'           / binary table extension")
        .record("BITPIX  =                    8")
        .record("NAXIS   =                    2")
        .record("NAXIS1  =                   10")
        .record("NAXIS2  =                    3")
        .record("PCOUNT  =                    5")
        .record("GCOUNT  =                    1")
        .record("TFIELDS =                    1")
        .record("TFORM1  = '10A     '")
        .end_header();
    for (int i = 0; i < 35; ++i) {
        fits.u8(static_cast<std::uint8_t>('A' + i % 26));
    }
    fits.end_data();
    // An empty IMAGE extension, then the image.
    fits.record("XTENSION= 'IMAGE   '")
        .record("BITPIX  =                   16")
        .record("NAXIS   =                    0")
        .record("PCOUNT  =                    0")
        .record("GCOUNT  =                    1")
        .end_header();
    fits.record("XTENSION= 'IMAGE   '           / image extension")
        .record("BITPIX  =                   32")
        .record("NAXIS   =                    2")
        .record("NAXIS1  =                    2")
        .record("NAXIS2  =                    2")
        .record("PCOUNT  =                    0")
        .record("GCOUNT  =                    1")
        .record("BZERO   =           2147483648")
        .record("EXTNAME = 'SCI     '")
        .end_header();
    for (const std::int64_t value : {0LL, 4294967295LL, 2147483648LL, 1LL}) {
        fits.i32(static_cast<std::int32_t>(value - 2147483648LL));
    }
    fits.end_data();
    const auto path = write_hand_built(directory, fits);

    const auto info = starbench::inspect_image(path);
    CHECK(info.width == 2);
    CHECK(info.height == 2);
    CHECK(info.sample_format == SampleFormat::uint32);

    const Image image = starbench::load_image(path);
    CHECK(image.at(0, 0) == 0.0F);
    CHECK(image.at(1, 0) == 1.0F);
    CHECK_THAT(image.at(0, 1), WithinAbs(0.5, 1e-7));
    CHECK_THAT(image.at(1, 1), WithinAbs(1.0 / 4294967295.0, 1e-12));
    // The keywords of the image extension, without the structural ones.
    const std::vector<HeaderKeyword> expected{{"EXTNAME", std::string("SCI"), ""}};
    CHECK(image.metadata().keywords == expected);
}

TEST_CASE("FITS applies BSCALE, BZERO and BLANK", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_scaling");
    FitsBuilder fits;
    primary_header(fits, 16, {4, 1})
        .record("BSCALE  =                  2.0")
        .record("BZERO   =                100.0")
        .record("BLANK   =                -32768")
        .end_header()
        .i16(0)
        .i16(-50)
        .i16(1000)
        .i16(-32768)
        .end_data();
    const auto path = write_hand_built(directory, fits);

    CHECK(starbench::inspect_image(path).sample_format == SampleFormat::int16);
    const Image image = starbench::load_image(path);
    // Physical value (Eq. 3) divided by the range of a 16-bit integer.
    CHECK_THAT(image.at(0, 0), WithinAbs(100.0 / 65535.0, 1e-9));
    CHECK_THAT(image.at(1, 0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(image.at(2, 0), WithinAbs(2100.0 / 65535.0, 1e-9));
    CHECK(std::isnan(image.at(3, 0)));

    FitsBuilder bytes;
    primary_header(bytes, 8, {2, 1})
        .record("BSCALE  =                  0.5")
        .end_header()
        .u8(255)
        .u8(10)
        .end_data();
    const auto byte_path = directory / "bytes.fits";
    bytes.write(byte_path);
    const Image scaled = starbench::load_image(byte_path);
    CHECK_THAT(scaled.at(0, 0), WithinAbs(127.5 / 255.0, 1e-7));
    CHECK_THAT(scaled.at(1, 0), WithinAbs(5.0 / 255.0, 1e-7));
}

TEST_CASE("FITS reads 64-bit integers and degenerate axes", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_axes");
    FitsBuilder fits;
    primary_header(fits, 64, {2, 1, 1, 1}).end_header().i64(0).i64(-1).end_data();
    const auto path = write_hand_built(directory, fits);
    const Image image = starbench::load_image(path);
    CHECK(image.width() == 2);
    CHECK(image.height() == 1);
    CHECK(image.channels() == 1);
    CHECK(image.at(0, 0) == 0.0F);
    CHECK(image.at(1, 0) < 0.0F);
    CHECK(starbench::inspect_image(path).sample_format == SampleFormat::int64);
}

TEST_CASE("FITS header parsing is tolerant", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_hand_header");
    FitsBuilder fits;
    primary_header(fits, -32, {1, 1})
        .record("OBSERVER= 'O''HARA'           / doubled quote")
        .record("FREEINT =  42/no space before the slash")
        .record("FREESTR =        'free format'   / string after column 11")
        .record("DEXP    =              1.5D+03 / D exponent")
        .record("LOWEXP  =               2.5e-2")
        .record("NOFRAC  =                   7. / decimal point only")
        .record("HUGEINT = 123456789012345678901234567890")
        .record("CPLX    =          (1.5, -2.0) / complex value")
        .record("UNDEF   =                      / undefined")
        .record("BADVAL  = notavalue")
        .record("UNCLOSED= 'missing quote")
        .record("SEVERAL = 'Partly cloudy during the evening f&'")
        .record("CONTINUE  'ollowed by cloudy skies overnight.&' / first part")
        .record("CONTINUE  ' Low 21C.'                         / second part")
        .record("LITERAL = 'ends with &'")
        .record("ORPHAN  = 1")
        .record("CONTINUE  'orphaned continuation'")
        .record("HIERARCH ESO DET CHIP = 'x' / a record of another convention")
        .record("        just text under a blank name")
        .record("") // blank fill record
        .record("HISTORY   indented history text")
        .record("COMMENT = 'value indicator ignored for commentary'")
        .record("CHECKSUM= 'hcHjjc9ghcEghc9g'")
        .record("DATASUM = '0       '")
        .record("NOEQUALS  text without value indicator")
        .end_header()
        .f32(0.75F)
        .end_data();
    const auto path = write_hand_built(directory, fits);

    const Image image = starbench::load_image(path);
    CHECK(image.at(0, 0) == 0.75F);
    const std::vector<HeaderKeyword> expected{
        {"OBSERVER", std::string("O'HARA"), "doubled quote"},
        {"FREEINT", std::int64_t{42}, "no space before the slash"},
        {"FREESTR", std::string("free format"), "string after column 11"},
        {"DEXP", 1500.0, "D exponent"},
        {"LOWEXP", 0.025, ""},
        {"NOFRAC", 7.0, "decimal point only"},
        {"HUGEINT", 123456789012345678901234567890.0, ""},
        {"CPLX", std::string("(1.5, -2.0)"), "complex value"},
        {"UNDEF", {}, "undefined"},
        {"BADVAL", std::string("notavalue"), ""},
        {"UNCLOSED", std::string("missing quote"), ""},
        {"SEVERAL",
         std::string("Partly cloudy during the evening followed by cloudy skies overnight.") +
             " Low 21C.",
         "first part second part"},
        {"LITERAL", std::string("ends with &"), ""},
        {"ORPHAN", std::int64_t{1}, ""},
        {"HIERARCH", {}, " ESO DET CHIP = 'x' / a record of another convention"},
        {"", {}, "just text under a blank name"},
        {"HISTORY", {}, "  indented history text"},
        {"COMMENT", {}, "= 'value indicator ignored for commentary'"},
        {"NOEQUALS", {}, "  text without value indicator"},
    };
    const auto& keywords = image.metadata().keywords;
    REQUIRE(keywords.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i, expected[i].name);
        CHECK(keywords[i] == expected[i]);
    }

    // Written back, the keywords read the same again (HIERARCH records unchanged).
    starbench::save_image(image, directory / "rewritten.fits");
    const Image rewritten = starbench::load_image(directory / "rewritten.fits");
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CAPTURE(i, expected[i].name);
        if (expected[i].name == "NOEQUALS") {
            // Written as an undefined value with the text as comment.
            CHECK(rewritten.metadata().keywords[i] ==
                  HeaderKeyword{"NOEQUALS", {}, "text without value indicator"});
        } else {
            CHECK(rewritten.metadata().keywords[i] == expected[i]);
        }
    }
    const std::string bytes = starbench::test::read_file(directory / "rewritten.fits");
    CHECK(bytes.find("HIERARCH ESO DET CHIP = 'x' / a record of another convention") !=
          std::string::npos);
}

// --- Unsupported and malformed files ----------------------------------------------------------

TEST_CASE("FITS reports unsupported content", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_unsupported");

    SECTION("tile-compressed image") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    0")
            .end_header()
            .record("XTENSION= 'BINTABLE'")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                    8")
            .record("NAXIS2  =                    1")
            .record("PCOUNT  =                    0")
            .record("GCOUNT  =                    1")
            .record("TFIELDS =                    1")
            .record("ZIMAGE  =                    T")
            .record("ZCMPTYPE= 'RICE_1  '")
            .end_header()
            .raw(std::string(8, '\0'))
            .end_data();
        require_load_error(write_hand_built(directory, fits), "tile-compressed");
    }
    SECTION("random groups") {
        FitsBuilder fits;
        primary_header(fits, 16, {0, 2})
            .record("GROUPS  =                    T")
            .record("PCOUNT  =                    1")
            .record("GCOUNT  =                    1")
            .end_header()
            .raw(std::string(6, '\0'))
            .end_data();
        require_load_error(write_hand_built(directory, fits), "random-groups");
    }
    SECTION("one axis") {
        FitsBuilder fits;
        primary_header(fits, 8, {4}).end_header().raw(std::string(4, '\0')).end_data();
        require_load_error(write_hand_built(directory, fits), "one-dimensional");
    }
    SECTION("four axes") {
        FitsBuilder fits;
        primary_header(fits, 8, {1, 1, 1, 2}).end_header().raw(std::string(2, '\0')).end_data();
        require_load_error(write_hand_built(directory, fits), "4 axes");
    }
    SECTION("no image at all") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    0")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "no image data");
    }
    SECTION("SIMPLE = F") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    F")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    0")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "does not conform");
    }
}

TEST_CASE("FITS rejects malformed files with ImageIoError", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_malformed");

    SECTION("truncated data") {
        FitsBuilder fits;
        primary_header(fits, 16, {100, 100}).end_header().raw(std::string(2880, '\0'));
        require_load_error(write_hand_built(directory, fits), "truncated");
    }
    SECTION("missing END") {
        FitsBuilder fits;
        primary_header(fits, 8, {2, 2});
        for (int i = 0; i < 40; ++i) {
            fits.record("COMMENT   no end in sight");
        }
        fits.raw(std::string(2880 * 2 - fits.bytes().size(), ' '));
        require_load_error(write_hand_built(directory, fits), "no END");
    }
    SECTION("header cut short") {
        FitsBuilder fits;
        primary_header(fits, 8, {2, 2});
        require_load_error(write_hand_built(directory, fits), "no END");
    }
    SECTION("NAXIS too large") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                 1000")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "invalid NAXIS value 1000");
    }
    SECTION("negative NAXIS") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                   -2")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "invalid NAXIS value -2");
    }
    SECTION("negative axis length") {
        FitsBuilder fits;
        primary_header(fits, 8, {-5, 2}).end_header();
        require_load_error(write_hand_built(directory, fits), "NAXIS1");
    }
    SECTION("non-integer axis length") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                 10.5")
            .record("NAXIS2  =                   10")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "NAXIS1 does not hold an integer");
    }
    SECTION("missing axis length") {
        FitsBuilder fits;
        fits.record("SIMPLE  =                    T")
            .record("BITPIX  =                    8")
            .record("NAXIS   =                    2")
            .record("NAXIS1  =                   10")
            .end_header();
        require_load_error(write_hand_built(directory, fits), "NAXIS2 is missing");
    }
    SECTION("absurd axis lengths") {
        FitsBuilder fits;
        primary_header(fits, -64, {2000000000, 2000000000, 2000000000}).end_header();
        require_load_error(write_hand_built(directory, fits), "too large");
    }
    SECTION("huge but representable size") {
        FitsBuilder fits;
        primary_header(fits, -32, {100000, 100000, 3}).end_header();
        require_load_error(write_hand_built(directory, fits), "truncated");
    }
    SECTION("invalid BITPIX") {
        FitsBuilder fits;
        primary_header(fits, 12, {2, 2}).end_header();
        require_load_error(write_hand_built(directory, fits), "invalid BITPIX value 12");
    }
    SECTION("not a FITS file") {
        const auto path = directory / "text.fits";
        starbench::test::write_file(path, "This is not an image.\n");
        require_load_error(path, "unknown file format");
    }
    SECTION("empty file") {
        const auto path = directory / "empty.fits";
        starbench::test::write_file(path, "");
        require_load_error(path, "unknown file format");
    }
}

TEST_CASE("FITS survives damaged copies of a valid file", "[fits]") {
    const auto directory = starbench::test::fresh_directory("fits_damaged");
    Image image(9, 7, 3);
    image.metadata().keywords = {{"OBJECT", std::string(150, 'x'), "long"},
                                 {"COMMENT", {}, "text"}};
    SaveOptions options;
    options.sample_format = SampleFormat::uint16;
    starbench::save_image(image, directory / "valid.fits", options);
    const std::string valid = starbench::test::read_file(directory / "valid.fits");
    const auto path = directory / "damaged.fits";

    const auto load_or_error = [&] {
        try {
            static_cast<void>(starbench::load_image(path));
            static_cast<void>(starbench::inspect_image(path));
        } catch (const ImageIoError&) {
            // Expected for most damaged files; any other exception fails the test.
        }
    };

    // Every truncation length within the header and around the data.
    for (std::size_t size = 0; size < valid.size(); size += 37) {
        starbench::test::write_file(path, std::string_view(valid).substr(0, size));
        CAPTURE(size);
        CHECK_NOTHROW(load_or_error());
    }
    // Random byte changes in the header.
    std::mt19937 generator(2024);
    std::uniform_int_distribution<std::size_t> position(0, 2879);
    std::uniform_int_distribution<int> random_byte(0, 255);
    for (int round = 0; round < 300; ++round) {
        std::string damaged = valid;
        for (int change = 0; change < 3; ++change) {
            damaged[position(generator)] = static_cast<char>(random_byte(generator));
        }
        starbench::test::write_file(path, damaged);
        CAPTURE(round);
        CHECK_NOTHROW(load_or_error());
    }
}
