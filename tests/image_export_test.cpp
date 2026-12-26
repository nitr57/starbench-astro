// SPDX-License-Identifier: GPL-3.0-or-later

// Export as PNG and JPEG (starbench/image_export.h). The files are read back here with libpng and
// libjpeg directly, not through the engine, and the embedded ICC profile is taken apart byte by
// byte after ICC.1:2001-04 (sections 6.1, 6.2 and 6.5).

#include "colour_profile_support.h"
#include "export_reading.h"
#include "test_support.h"

#include "io/icc_profile.h"

#include <starbench/colour_profile.h>
#include <starbench/data_numbers.h>
#include <starbench/display.h>
#include <starbench/image.h>
#include <starbench/image_export.h>
#include <starbench/image_io.h>
#include <starbench/process.h>
#include <starbench/statistics.h>
#include <starbench/version.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <jpeglib.h>
#include <png.h>

using Catch::Matchers::ContainsSubstring;
using starbench::DisplayTransfer;
using starbench::ExportFormat;
using starbench::ExportOptions;
using starbench::Image;
using starbench::ImageIoError;
using starbench::test::JpegFile;
using starbench::test::PngFile;
using starbench::test::read_jpeg;
using starbench::test::read_png;

namespace {

constexpr float no_number = std::numeric_limits<float>::quiet_NaN();

// --- Images -----------------------------------------------------------------------------------

// The integer of a sample as the header says: v * max + 0.5 truncated, 0 for NaN and below 0, max
// above 1.
std::uint32_t expected(float sample, std::uint32_t max) {
    if (!(sample > 0.0F)) {
        return 0;
    }
    if (sample >= 1.0F) {
        return max;
    }
    return static_cast<std::uint32_t>(static_cast<double>(sample) * max + 0.5);
}

// An image with every kind of sample: the steps of the integers, values between them, below 0,
// above 1, NaN and infinities.
Image varied(std::size_t channels) {
    Image image(37, 23, channels);
    std::size_t i = 0;
    for (std::size_t c = 0; c < channels; ++c) {
        for (float& sample : image.plane(c)) {
            const double t = static_cast<double>((i * 7919U) % 2003U) / 2002.0;
            sample = static_cast<float>(t * 1.2 - 0.1);
            ++i;
        }
        image.plane(c)[5] = no_number;
        image.plane(c)[6] = std::numeric_limits<float>::infinity();
        image.plane(c)[7] = -std::numeric_limits<float>::infinity();
        image.plane(c)[8] = 0.6F / 65535.0F;
        image.plane(c)[9] = 1.6F / 65535.0F;
        image.plane(c)[10] = 0.6F / 255.0F;
    }
    // Words a header may hold that must not reach an exported file.
    image.metadata().keywords.push_back({"OBSERVER", std::string("Ada Quietwater"), ""});
    image.metadata().keywords.push_back({"SITENAME", std::string("Hollow Marsh Ridge"), ""});
    image.metadata().keywords.push_back({"OBJECT", std::string("Gossamer Nebula"), ""});
    return image;
}

// A smooth colour image: gentle gradients that JPEG keeps closely.
Image smooth(std::size_t width, std::size_t height) {
    Image image(width, height, 3);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            const double u = static_cast<double>(x) / static_cast<double>(width - 1);
            const double v = static_cast<double>(y) / static_cast<double>(height - 1);
            image.plane(0)[y * width + x] = static_cast<float>(0.2 + 0.6 * u);
            image.plane(1)[y * width + x] = static_cast<float>(0.3 + 0.4 * v);
            image.plane(2)[y * width + x] = static_cast<float>(0.5 + 0.3 * std::sin(u + v));
        }
    }
    return image;
}

std::string file_text(const std::filesystem::path& path) {
    return starbench::test::read_file(path);
}

// --- ICC profiles -----------------------------------------------------------------------------

std::uint32_t u32(std::span<const std::byte> bytes, std::size_t at) {
    REQUIRE(at + 4 <= bytes.size());
    return (std::to_integer<std::uint32_t>(bytes[at]) << 24U) |
           (std::to_integer<std::uint32_t>(bytes[at + 1]) << 16U) |
           (std::to_integer<std::uint32_t>(bytes[at + 2]) << 8U) |
           std::to_integer<std::uint32_t>(bytes[at + 3]);
}

std::uint16_t u16(std::span<const std::byte> bytes, std::size_t at) {
    REQUIRE(at + 2 <= bytes.size());
    return static_cast<std::uint16_t>((std::to_integer<unsigned>(bytes[at]) << 8U) |
                                      std::to_integer<unsigned>(bytes[at + 1]));
}

std::string text4(std::span<const std::byte> bytes, std::size_t at) {
    std::string text;
    for (std::size_t i = 0; i < 4; ++i) {
        text.push_back(static_cast<char>(std::to_integer<unsigned char>(bytes[at + i])));
    }
    return text;
}

// Some libpng versions infer chromaticities from sRGB even without a cHRM chunk.
bool has_chromaticities(const std::string& file) {
    const auto bytes = std::as_bytes(std::span(file));
    REQUIRE(bytes.size() >= 8);
    std::size_t at = 8; // PNG signature
    while (at < bytes.size()) {
        REQUIRE(bytes.size() - at >= 12);
        const std::size_t length = u32(bytes, at);
        REQUIRE(length <= bytes.size() - at - 12);
        if (text4(bytes, at + 4) == "cHRM") {
            return true;
        }
        at += 12 + length;
    }
    return false;
}

double s15_fixed16(std::span<const std::byte> bytes, std::size_t at) {
    return static_cast<double>(static_cast<std::int32_t>(u32(bytes, at))) / 65536.0;
}

struct TagEntry {
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

// Checks the header and the tag table and gives the tags by signature.
std::vector<std::pair<std::string, TagEntry>> parse_profile(std::span<const std::byte> profile,
                                                            std::string_view colour_space) {
    REQUIRE(profile.size() >= 132);
    CHECK(u32(profile, 0) == profile.size());
    CHECK(profile.size() % 4 == 0);
    CHECK(u32(profile, 8) == 0x02400000U);
    CHECK(text4(profile, 12) == "mntr");
    CHECK(text4(profile, 16) == colour_space);
    CHECK(text4(profile, 20) == "XYZ ");
    CHECK(text4(profile, 36) == "acsp");
    CHECK(u32(profile, 64) == 0);
    CHECK(s15_fixed16(profile, 68) == std::round(0.9642 * 65536.0) / 65536.0);
    CHECK(s15_fixed16(profile, 72) == 1.0);
    CHECK(s15_fixed16(profile, 76) == std::round(0.8249 * 65536.0) / 65536.0);
    const std::uint32_t count = u32(profile, 128);
    REQUIRE(132 + 12 * static_cast<std::size_t>(count) <= profile.size());
    std::vector<std::pair<std::string, TagEntry>> tags;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t at = 132 + 12 * static_cast<std::size_t>(i);
        const TagEntry entry{u32(profile, at + 4), u32(profile, at + 8)};
        CHECK(entry.offset % 4 == 0);
        CHECK(entry.offset >= 132 + 12 * static_cast<std::size_t>(count));
        CHECK(static_cast<std::size_t>(entry.offset) + entry.size <= profile.size());
        tags.emplace_back(text4(profile, at), entry);
    }
    return tags;
}

TagEntry tag(const std::vector<std::pair<std::string, TagEntry>>& tags, std::string_view name) {
    const auto found = std::find_if(tags.begin(), tags.end(),
                                    [&](const auto& entry) { return entry.first == name; });
    REQUIRE(found != tags.end());
    return found->second;
}

std::array<double, 3> xyz_tag(std::span<const std::byte> profile, TagEntry entry) {
    REQUIRE(entry.size == 20);
    CHECK(text4(profile, entry.offset) == "XYZ ");
    return {s15_fixed16(profile, entry.offset + 8), s15_fixed16(profile, entry.offset + 12),
            s15_fixed16(profile, entry.offset + 16)};
}

void check_curve(std::span<const std::byte> profile, TagEntry entry) {
    CHECK(text4(profile, entry.offset) == "curv");
    const std::uint32_t points = u32(profile, entry.offset + 8);
    REQUIRE(points == starbench::detail::icc_curve_points);
    REQUIRE(entry.size == 12 + 2 * points);
    std::uint16_t previous = 0;
    for (std::uint32_t i = 0; i < points; ++i) {
        const std::uint16_t value = u16(profile, entry.offset + 12 + 2 * i);
        CHECK(value >= previous);
        previous = value;
        // The sRGB tone curve of IEC 61966-2-1, written out here.
        const double v = static_cast<double>(i) / (points - 1);
        const double linear = v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
        CHECK(std::abs(value - linear * 65535.0) <= 0.5);
    }
    CHECK(u16(profile, entry.offset + 12) == 0);
    CHECK(u16(profile, entry.offset + 12 + 2 * (points - 1)) == 65535);
}

std::string description(std::span<const std::byte> profile, TagEntry entry) {
    CHECK(text4(profile, entry.offset) == "desc");
    const std::uint32_t count = u32(profile, entry.offset + 8);
    // ASCII with its NUL, Unicode language code and count, ScriptCode code, count and 67 bytes.
    CHECK(entry.size == 12 + count + 8 + 3 + 67);
    std::string text;
    for (std::uint32_t i = 0; i + 1 < count; ++i) {
        text.push_back(
            static_cast<char>(std::to_integer<unsigned char>(profile[entry.offset + 12 + i])));
    }
    CHECK(std::to_integer<int>(profile[entry.offset + 12 + count - 1]) == 0);
    return text;
}

void check_profile(std::span<const std::byte> profile, bool grey) {
    const auto tags = parse_profile(profile, grey ? "GRAY" : "RGB ");
    CHECK(tags.size() == (grey ? 4U : 9U));
    CHECK_THAT(description(profile, tag(tags, "desc")), ContainsSubstring("IEC 61966-2-1"));
    const TagEntry copyright = tag(tags, "cprt");
    CHECK(text4(profile, copyright.offset) == "text");
    CHECK(std::to_integer<int>(profile[copyright.offset + copyright.size - 1]) == 0);
    const auto white = xyz_tag(profile, tag(tags, "wtpt"));
    CHECK(white[0] == std::round(0.9642 * 65536.0) / 65536.0);
    CHECK(white[1] == 1.0);
    CHECK(white[2] == std::round(0.8249 * 65536.0) / 65536.0);
    if (grey) {
        check_curve(profile, tag(tags, "kTRC"));
        return;
    }
    const auto red = xyz_tag(profile, tag(tags, "rXYZ"));
    const auto green = xyz_tag(profile, tag(tags, "gXYZ"));
    const auto blue = xyz_tag(profile, tag(tags, "bXYZ"));
    // The colorants of sRGB adapted to D50 (the published values to four places) add up to the
    // white of the connection space.
    const std::array<double, 3> pcs{0.9642, 1.0, 0.8249};
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(std::abs(red[i] + green[i] + blue[i] - pcs[i]) <= 2.0 / 65536.0);
    }
    CHECK(std::abs(red[0] - 0.4361) < 2e-4);
    CHECK(std::abs(red[1] - 0.2225) < 2e-4);
    CHECK(std::abs(green[1] - 0.7169) < 2e-4);
    CHECK(std::abs(blue[2] - 0.7141) < 2e-4);
    const TagEntry curve = tag(tags, "rTRC");
    check_curve(profile, curve);
    CHECK(tag(tags, "gTRC").offset == curve.offset);
    CHECK(tag(tags, "bTRC").offset == curve.offset);
}

std::vector<DisplayTransfer> stretch_of(const Image& image) {
    const auto statistics = starbench::image_statistics(image);
    std::vector<starbench::ChannelStatistics> shown(
        statistics.begin(),
        statistics.begin() + static_cast<std::ptrdiff_t>(starbench::display_channel_count(image)));
    return starbench::suggest_display_transfers(shown);
}

} // namespace

TEST_CASE("PNG export holds the rounded samples bit for bit", "[export]") {
    const auto channels = GENERATE(std::size_t{1}, std::size_t{3});
    const int bits = GENERATE(8, 16);
    const auto directory = starbench::test::fresh_directory("export_png_samples");
    const Image image = varied(channels);
    ExportOptions options;
    options.png_bits = bits;
    const auto path = directory / "image.png";
    const auto result = starbench::export_image(image, path, options);
    CHECK(result.format == ExportFormat::png);
    CHECK(result.bits == bits);
    CHECK(result.channels == channels);
    CHECK_FALSE(result.data_numbers.scaled());

    const PngFile file = read_png(path);
    REQUIRE(file.width == image.width());
    REQUIRE(file.height == image.height());
    CHECK(file.bits == bits);
    CHECK(file.colour_type == (channels == 3 ? PNG_COLOR_TYPE_RGB : PNG_COLOR_TYPE_GRAY));
    const std::uint32_t max = bits == 16 ? 65535U : 255U;
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < image.width() * image.height(); ++i) {
        for (std::size_t c = 0; c < channels; ++c) {
            if (file.samples[i * channels + c] != expected(image.plane(c)[i], max)) {
                ++mismatches;
            }
        }
    }
    CHECK(mismatches == 0);
    // Clipping, NaN and rounding to the nearest integer rather than down.
    CHECK(file.samples[5 * channels] == 0);
    CHECK(file.samples[6 * channels] == max);
    CHECK(file.samples[7 * channels] == 0);
    if (bits == 16) {
        CHECK(file.samples[8 * channels] == 1);
        CHECK(file.samples[9 * channels] == 2);
    } else {
        CHECK(file.samples[10 * channels] == 1);
    }
}

TEST_CASE("PNG export is tagged as sRGB and carries nothing of the header", "[export]") {
    const auto channels = GENERATE(std::size_t{1}, std::size_t{3});
    const auto directory = starbench::test::fresh_directory("export_png_tags");
    const auto path = directory / "image.PNG";
    static_cast<void>(starbench::export_image(varied(channels), path));
    const PngFile file = read_png(path);
    CHECK(file.srgb);
    CHECK(file.srgb_intent == PNG_sRGB_INTENT_PERCEPTUAL);
    CHECK(file.gamma == 45455);
    CHECK_FALSE(file.icc);
    const std::string bytes = file_text(path);
    CHECK(has_chromaticities(bytes) == (channels == 3));
    if (channels == 3) {
        REQUIRE(file.chromaticities);
        CHECK(file.chrm == std::array<png_fixed_point, 8>{31270, 32900, 64000, 33000, 30000, 60000,
                                                          15000, 6000});
    }
    REQUIRE(file.texts.size() == 1);
    CHECK(file.texts[0].first == "Software");
    CHECK(file.texts[0].second == "Starbench " + std::string(starbench::version()));
    for (const char* word : {"Ada Quietwater", "Hollow Marsh", "Gossamer", "OBSERVER"}) {
        CHECK(bytes.find(word) == std::string::npos);
    }
}

TEST_CASE("JPEG export of a smooth image lies within its quality", "[export]") {
    const auto directory = starbench::test::fresh_directory("export_jpeg_quality");
    const Image image = smooth(96, 64);
    struct Case {
        int quality;
        int largest_error;
        bool full_chroma;
    };
    const Case check = GENERATE(Case{100, 4, true}, Case{92, 4, true}, Case{90, 4, true},
                                Case{89, 6, false}, Case{60, 10, false});
    CAPTURE(check.quality);
    ExportOptions options;
    options.jpeg_quality = check.quality;
    const auto path = directory / "image.jpg";
    const auto result = starbench::export_image(image, path, options);
    CHECK(result.format == ExportFormat::jpeg);
    CHECK(result.bits == 8);
    CHECK(result.full_chroma == check.full_chroma);
    const JpegFile file = read_jpeg(path);
    REQUIRE(file.width == 96);
    REQUIRE(file.height == 64);
    REQUIRE(file.components == 3);
    CHECK(file.jfif);
    const int luma = check.full_chroma ? 1 : 2;
    CHECK(file.sampling == std::vector<std::array<int, 2>>{{luma, luma}, {1, 1}, {1, 1}});
    int largest = 0;
    double total = 0.0;
    for (std::size_t i = 0; i < 96 * 64; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            const int error = std::abs(static_cast<int>(file.samples[i * 3 + c]) -
                                       static_cast<int>(expected(image.plane(c)[i], 255)));
            largest = std::max(largest, error);
            total += error;
        }
    }
    CHECK(largest <= check.largest_error);
    CHECK(total / (96.0 * 64.0 * 3.0) < 1.5);
}

TEST_CASE("JPEG export carries an sRGB or grey ICC profile and no header", "[export]") {
    const bool grey = GENERATE(false, true);
    const auto directory = starbench::test::fresh_directory("export_jpeg_profile");
    const auto path = directory / "image.jpeg";
    const Image image = varied(grey ? 1 : 3);
    static_cast<void>(starbench::export_image(image, path));
    const JpegFile file = read_jpeg(path);
    CHECK(file.components == (grey ? 1 : 3));
    CHECK(file.icc_markers == 1);
    check_profile(file.icc, grey);
    CHECK(file.icc == starbench::export_icc_profile(grey));
    REQUIRE(file.comments.size() == 1);
    CHECK(file.comments[0] == "Starbench " + std::string(starbench::version()));
    const std::string bytes = file_text(path);
    for (const char* word : {"Ada Quietwater", "Hollow Marsh", "Gossamer", "OBSERVER"}) {
        CHECK(bytes.find(word) == std::string::npos);
    }
}

TEST_CASE("The generated ICC profiles parse and stay the same", "[export]") {
    const bool grey = GENERATE(false, true);
    const auto profile = starbench::export_icc_profile(grey);
    check_profile(profile, grey);
    CHECK(profile == starbench::export_icc_profile(grey));
    // Small: the header, the tags and one table of the tone curve.
    CHECK(profile.size() < 2600);
}

TEST_CASE("Export shows grey from one or two channels and colour from the first three",
          "[export]") {
    const auto directory = starbench::test::fresh_directory("export_channels");
    Image two = varied(2);
    static_cast<void>(starbench::export_image(two, directory / "two.png"));
    const PngFile grey = read_png(directory / "two.png");
    CHECK(grey.colour_type == PNG_COLOR_TYPE_GRAY);
    CHECK(grey.samples[0] == expected(two.plane(0)[0], 255));

    Image four = varied(4);
    static_cast<void>(starbench::export_image(four, directory / "four.png"));
    const PngFile colour = read_png(directory / "four.png");
    CHECK(colour.colour_type == PNG_COLOR_TYPE_RGB);
    CHECK(colour.samples.size() == four.width() * four.height() * 3);
}

TEST_CASE("Export as shown equals the display's own transformation", "[export]") {
    const auto channels = GENERATE(std::size_t{1}, std::size_t{3});
    const auto directory = starbench::test::fresh_directory("export_as_shown");
    // A linear image: a dark background with noise and a few bright points.
    Image image = starbench::test::varied_image(64, 48, channels, 7);
    for (float& sample : image.samples()) {
        sample = std::isfinite(sample) ? 0.02F + 0.01F * std::clamp(sample, 0.0F, 1.0F) : sample;
    }
    image.plane(0)[100] = 0.9F;
    ExportOptions options;
    options.transfers = stretch_of(image);
    REQUIRE(options.transfers.size() == channels);

    SECTION("8 bits are the screen's pixels") {
        static_cast<void>(starbench::export_image(image, directory / "shown.png", options));
        const PngFile file = read_png(directory / "shown.png");
        std::vector<std::uint32_t> screen(image.width() * image.height());
        starbench::render_display(
            image, starbench::DisplayView{}, options.transfers,
            starbench::DisplayBuffer{screen, image.width(), image.height(), image.width()});
        std::size_t mismatches = 0;
        for (std::size_t i = 0; i < screen.size(); ++i) {
            // A pixel without a value is magenta on the screen and black in the file.
            if (std::isnan(image.plane(0)[i]) ||
                (channels == 3 &&
                 (std::isnan(image.plane(1)[i]) || std::isnan(image.plane(2)[i])))) {
                continue;
            }
            const std::uint32_t pixel = screen[i];
            const std::array<std::uint32_t, 3> rgb{(pixel >> 16U) & 0xFFU, (pixel >> 8U) & 0xFFU,
                                                   pixel & 0xFFU};
            for (std::size_t c = 0; c < channels; ++c) {
                if (file.samples[i * channels + c] != rgb[c]) {
                    ++mismatches;
                }
            }
        }
        CHECK(mismatches == 0);
    }
    SECTION("16 bits are the display's values") {
        options.png_bits = 16;
        static_cast<void>(starbench::export_image(image, directory / "shown16.png", options));
        const PngFile file = read_png(directory / "shown16.png");
        std::size_t mismatches = 0;
        for (std::size_t c = 0; c < channels; ++c) {
            std::vector<float> values(image.width() * image.height());
            starbench::display_values(options.transfers[c], image.plane(c), values);
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (file.samples[i * channels + c] != expected(values[i], 65535)) {
                    ++mismatches;
                }
            }
        }
        CHECK(mismatches == 0);
    }
}

TEST_CASE("Export resamples to the longest side", "[export]") {
    const auto directory = starbench::test::fresh_directory("export_longest_side");
    const bool landscape = GENERATE(true, false);
    const Image image = landscape ? smooth(120, 80) : smooth(80, 120);
    ExportOptions options;
    options.longest_side = 60;
    options.png_bits = 16;
    const auto result = starbench::export_image(image, directory / "small.png", options);
    CHECK(result.width == (landscape ? 60U : 40U));
    CHECK(result.height == (landscape ? 40U : 60U));
    const PngFile file = read_png(directory / "small.png");
    CHECK(file.width == result.width);
    CHECK(file.height == result.height);

    // The engine's resample with automatic interpolation, as the process gives it.
    Image reference = image;
    const starbench::Process& resample = *starbench::find_process("resample");
    starbench::ParameterSet parameters = resample.default_parameters();
    parameters.set("size_by", std::string(landscape ? "width" : "height"));
    parameters.set(landscape ? "width" : "height", std::int64_t{60});
    resample.apply(reference, parameters);
    std::size_t mismatches = 0;
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < result.width * result.height; ++i) {
            if (file.samples[i * 3 + c] != expected(reference.plane(c)[i], 65535)) {
                ++mismatches;
            }
        }
    }
    CHECK(mismatches == 0);

    // The image's own longest side keeps every pixel.
    options.longest_side = 120;
    const auto same = starbench::export_image(image, directory / "same.png", options);
    CHECK(same.width == image.width());
    CHECK(same.height == image.height());
}

TEST_CASE("Export divides data numbers by 65535 unless shown with a stretch", "[export]") {
    const auto directory = starbench::test::fresh_directory("export_data_numbers");
    Image image(20, 10, 1);
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        image.samples()[i] = static_cast<float>(1000 + 37 * i);
    }
    ExportOptions options;
    options.png_bits = 16;
    const auto result = starbench::export_image(image, directory / "counts.png", options);
    CHECK(result.data_numbers.scaled());
    const PngFile file = read_png(directory / "counts.png");
    for (std::size_t i = 0; i < image.samples().size(); ++i) {
        CHECK(file.samples[i] == 1000 + 37 * i);
    }
    options.transfers = stretch_of(image);
    const auto shown = starbench::export_image(image, directory / "shown.png", options);
    CHECK_FALSE(shown.data_numbers.scaled());
}

TEST_CASE("Export refuses what it cannot write and keeps an existing file", "[export]") {
    const auto directory = starbench::test::fresh_directory("export_refusals");
    const Image image = varied(3);
    CHECK_THROWS_WITH(starbench::export_image(image, directory / "image.fits"),
                      ContainsSubstring(".png, .jpg or .jpeg"));
    ExportOptions options;
    options.png_bits = 12;
    CHECK_THROWS_AS(starbench::export_image(image, directory / "image.png", options), ImageIoError);
    options = {};
    options.jpeg_quality = 0;
    CHECK_THROWS_WITH(starbench::export_image(image, directory / "image.jpg", options),
                      ContainsSubstring("from 1 to 100"));
    options = {};
    options.longest_side = 0;
    CHECK_THROWS_AS(starbench::export_image(image, directory / "image.png", options), ImageIoError);
    options = {};
    options.transfers = {DisplayTransfer{}};
    CHECK_THROWS_WITH(starbench::export_image(image, directory / "image.png", options),
                      ContainsSubstring("3 channel(s)"));
    CHECK_THROWS_AS(starbench::export_image(Image{}, directory / "image.png"), ImageIoError);
    CHECK(starbench::test::directory_entries(directory).empty());

    starbench::test::write_file(directory / "kept.png", "earlier");
    CHECK_THROWS_AS(starbench::export_image(image, directory / "missing" / "image.png"),
                    ImageIoError);
    options = {};
    options.png_bits = 12;
    CHECK_THROWS_AS(starbench::export_image(image, directory / "kept.png", options), ImageIoError);
    CHECK(starbench::test::read_file(directory / "kept.png") == "earlier");
    CHECK(starbench::test::directory_entries(directory) == std::vector<std::string>{"kept.png"});
}

TEST_CASE("Export names a colour profile that is not sRGB and writes the same file", "[export]") {
    namespace profiles = starbench::test;
    const auto directory = starbench::test::fresh_directory("export_profiles");
    const std::string name = GENERATE("a.png", "a.jpg");
    const auto written = [&](std::size_t channels, const std::vector<std::byte>& profile) {
        Image image = varied(channels);
        image.metadata().icc_profile = profile;
        const auto result = starbench::export_image(image, directory / name);
        return std::pair(result.foreign_profile, starbench::test::read_file(directory / name));
    };
    const auto adobe = profiles::profile_bytes(profiles::adobe_rgb());
    profiles::ProfileParts cmyk_parts = profiles::adobe_rgb();
    cmyk_parts.colour_space = "CMYK";
    const auto cmyk = profiles::profile_bytes(cmyk_parts);
    const auto srgb = starbench::detail::icc_profile(starbench::detail::IccProfileKind::srgb);

    // No profile, an sRGB one, and any on a grey picture: nothing to say.
    const auto [none, plain] = written(3, {});
    CHECK_FALSE(none);
    CHECK_FALSE(written(3, srgb).first);
    CHECK_FALSE(written(1, adobe).first);
    CHECK_FALSE(written(2, cmyk).first);
    // Otherwise the profile, and the file as it is without one.
    for (const auto& [bytes, words] :
         {std::pair{adobe,
                    "Once the image is stretched, apply Convert to sRGB (convert_to_srgb) and"},
          std::pair{cmyk, "Convert to sRGB cannot convert it: The profile describes CMYK"}}) {
        const auto [foreign, file] = written(3, bytes);
        REQUIRE(foreign);
        CHECK(*foreign == starbench::read_colour_profile(bytes));
        CHECK(file == plain);
        const std::string warning = starbench::export_profile_warning(*foreign);
        CHECK_THAT(warning, ContainsSubstring("\"Adobe RGB (1998)\"") && ContainsSubstring(words));
    }
    CHECK(starbench::export_profile_warning(starbench::read_colour_profile(srgb)).empty());
}

TEST_CASE("Export of an image converted to sRGB shows its colours, also from a reopened file",
          "[export]") {
    // Magenta in Adobe RGB. With its colours kept, two of its three samples would lie above 1,
    // and the export would take the picture for data numbers and write it black. The values were
    // computed apart from the engine (tests/convert_to_srgb_test.cpp): 1, 0.4164574, 0.8975731.
    const auto directory = starbench::test::fresh_directory("export_converted");
    Image image(4, 3, 3);
    std::ranges::fill(image.plane(0), 1.0F);
    std::ranges::fill(image.plane(2), 1.0F);
    image.metadata().icc_profile = starbench::test::profile_bytes(starbench::test::adobe_rgb());
    const starbench::Process* convert = starbench::find_process("convert_to_srgb");
    REQUIRE(convert != nullptr);
    convert->apply(image, convert->default_parameters());

    const auto check_export = [&](const Image& picture, const std::string& name) {
        CAPTURE(name);
        const auto result = starbench::export_image(picture, directory / name);
        CHECK_FALSE(result.foreign_profile);
        CHECK_FALSE(result.data_numbers.scaled());
        CHECK(result.limited.below + result.limited.above == 0);
        const auto png = starbench::test::read_png(directory / name);
        REQUIRE(png.samples.size() == 36);
        for (std::size_t i = 0; i < png.samples.size(); i += 3) {
            CHECK(png.samples[i] == 255);
            CHECK(png.samples[i + 1] == 106);
            CHECK(png.samples[i + 2] == 229);
        }
    };
    check_export(image, "converted.png");
    // Saved with floating-point samples and opened as the program and the command line do.
    for (const auto& [format, extension] : {std::pair{starbench::FileFormat::fits, "fits"},
                                            std::pair{starbench::FileFormat::xisf, "xisf"},
                                            std::pair{starbench::FileFormat::tiff, "tif"}}) {
        if (!starbench::format_available(format)) {
            continue;
        }
        const auto path = directory / (std::string("converted.") + extension);
        starbench::save_image(image, path);
        Image reopened = starbench::load_image(path);
        CHECK_FALSE(starbench::scale_data_numbers(reopened).scaled());
        check_export(reopened, std::string(extension) + ".png");
    }
}

TEST_CASE("Export formats are told by the extension", "[export]") {
    CHECK(starbench::export_format_from_extension("a.png") == ExportFormat::png);
    CHECK(starbench::export_format_from_extension("a.JPG") == ExportFormat::jpeg);
    CHECK(starbench::export_format_from_extension("a.Jpeg") == ExportFormat::jpeg);
    CHECK_FALSE(starbench::export_format_from_extension("a.tif").has_value());
    CHECK_FALSE(starbench::export_format_from_extension("png").has_value());
    CHECK(starbench::jpeg_full_chroma(90));
    CHECK_FALSE(starbench::jpeg_full_chroma(89));
}
