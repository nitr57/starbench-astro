// SPDX-License-Identifier: GPL-3.0-or-later

// Reading exported PNG and JPEG files with libpng and libjpeg directly, not through the engine,
// for the tests of the export (image_export_test.cpp) and the check of the command line's
// (check_cli_export.cpp).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

// jpeglib.h needs size_t and FILE declared before it.
#include <jpeglib.h>
#include <png.h>

namespace starbench::test {

/// A PNG file as libpng reads it without transformations.
struct PngFile {
    std::size_t width = 0;
    std::size_t height = 0;
    int bits = 0;
    int colour_type = 0;
    std::vector<std::uint16_t> samples;
    bool srgb = false;
    int srgb_intent = -1;
    png_fixed_point gamma = 0;
    bool chromaticities = false;
    std::array<png_fixed_point, 8> chrm{};
    bool icc = false;
    std::vector<std::pair<std::string, std::string>> texts;
};

/// Reads a PNG file; throws std::runtime_error if libpng cannot.
[[nodiscard]] PngFile read_png(const std::filesystem::path& path);

/// A JPEG file as libjpeg decodes it, with its markers.
struct JpegFile {
    std::size_t width = 0;
    std::size_t height = 0;
    int components = 0;
    std::vector<std::array<int, 2>> sampling;
    std::vector<std::uint8_t> samples;
    std::vector<std::byte> icc;
    std::size_t icc_markers = 0;
    std::vector<std::string> comments;
    bool jfif = false;
};

/// Reads a JPEG file; throws std::runtime_error if libjpeg cannot.
[[nodiscard]] JpegFile read_jpeg(const std::filesystem::path& path);

} // namespace starbench::test
